#include "httpfrontend.h"

#include "auth.h"

#include <QHttpHeaders>
#include <QHttpServerRequest>
#include <QHttpServerResponder>
#include <QNetworkRequest>

namespace hxidm::api {

namespace {
QByteArray methodName(QHttpServerRequest::Method m)
{
    using M = QHttpServerRequest::Method;
    switch (m) {
    case M::Get: return "GET";
    case M::Put: return "PUT";
    case M::Delete: return "DELETE";
    case M::Post: return "POST";
    case M::Head: return "HEAD";
    case M::Options: return "OPTIONS";
    case M::Patch: return "PATCH";
    default: return "OTHER";
    }
}

HttpReply unauthorized() { return HttpReply::error(401, "unauthorized", "missing or invalid token"); }
} // namespace

HttpFrontend::HttpFrontend(ApiService &service, const ApiServerConfig &config, QObject *parent)
    : QAbstractHttpServer(parent), m_config(config), m_rest(service), m_rpc(service, config.token), m_mcp(service)
{
    addWebSocketUpgradeVerifier(this, [this](const QHttpServerRequest &request) {
        if (m_config.enableRpc && request.url().path() == QLatin1String("/jsonrpc"))
            return QHttpServerWebSocketUpgradeResponse::accept();
        return QHttpServerWebSocketUpgradeResponse::deny();
    });
    connect(this, &QAbstractHttpServer::newWebSocketConnection, this, &HttpFrontend::acceptWebSockets);
}

bool HttpFrontend::authorized(const QByteArray &authorization, const QByteArray &headerToken,
                              const QHostAddress &peer) const
{
    if (m_config.token.isEmpty())
        return peer.isLoopback();
    return tokenMatches(authorization, headerToken, m_config.token);
}

void HttpFrontend::acceptWebSockets()
{
    while (hasPendingWebSocketConnections()) {
        QWebSocket *ws = nextPendingWebSocketConnection().release();
        ws->setParent(this);
        const auto req = ws->request();
        const bool preAuthorized = authorized(req.rawHeader("Authorization"), req.rawHeader("X-HXIDM-Token"),
                                              ws->peerAddress());
        connect(ws, &QWebSocket::textMessageReceived, ws, [this, ws, preAuthorized](const QString &msg) {
            ws->sendTextMessage(QString::fromUtf8(m_rpc.handle(msg.toUtf8(), preAuthorized)));
        });
        connect(ws, &QWebSocket::disconnected, ws, &QObject::deleteLater);
        m_sockets.append(ws);
    }
}

void HttpFrontend::broadcast(const QJsonObject &notification)
{
    m_sockets.removeIf([](const QPointer<QWebSocket> &s) { return s.isNull(); });
    const QString text = QString::fromUtf8(QJsonDocument(notification).toJson(QJsonDocument::Compact));
    for (const auto &s : std::as_const(m_sockets))
        s->sendTextMessage(text);
}

HttpReply HttpFrontend::route(const QHttpServerRequest &request)
{
    const HttpRequest req{methodName(request.method()), request.url().path(QUrl::FullyDecoded), request.query(),
                          request.body()};
    const bool authed = authorized(request.value("Authorization"), request.value("X-HXIDM-Token"),
                                   request.remoteAddress());
    if (req.path == QLatin1String("/jsonrpc")) {
        if (!m_config.enableRpc)
            return HttpReply::error(404, "not_found", "JSON-RPC is disabled");
        if (req.method != "POST")
            return HttpReply::error(405, "method_not_allowed", "POST only");
        return HttpReply{200, m_rpc.handle(req.body, authed), "application/json"};
    }
    if (req.path == QLatin1String("/mcp")) {
        if (!m_config.enableMcp)
            return HttpReply::error(404, "not_found", "MCP is disabled");
        if (!authed)
            return unauthorized();
        if (req.method != "POST")
            return HttpReply::error(405, "method_not_allowed", "stateless MCP: POST only");
        const auto out = m_mcp.handle(req.body);
        return out ? HttpReply{200, *out, "application/json"} : HttpReply::empty(202);
    }
    if (req.path == QLatin1String("/ping") || req.path.startsWith(QLatin1String("/api/v1/"))) {
        if (!m_config.enableRest)
            return HttpReply::error(404, "not_found", "REST API is disabled");
        if (req.path != QLatin1String("/ping") && !authed)
            return unauthorized();
        return m_rest.handle(req);
    }
    return HttpReply::error(404, "not_found", "no such endpoint");
}

bool HttpFrontend::handleRequest(const QHttpServerRequest &request, QHttpServerResponder &responder)
{
    QHttpHeaders headers;
    if (m_config.allowCors) {
        headers.append(QHttpHeaders::WellKnownHeader::AccessControlAllowOrigin, "*");
        headers.append(QHttpHeaders::WellKnownHeader::AccessControlAllowHeaders,
                       "Authorization, Content-Type, X-HXIDM-Token, Mcp-Session-Id, Mcp-Protocol-Version");
        headers.append(QHttpHeaders::WellKnownHeader::AccessControlAllowMethods, "GET, POST, PUT, DELETE, OPTIONS");
    }
    if (request.method() == QHttpServerRequest::Method::Options) {
        responder.write(headers, QHttpServerResponder::StatusCode::NoContent);
        return true;
    }
    const HttpReply reply = route(request);
    if (reply.status == 401)
        headers.append(QHttpHeaders::WellKnownHeader::WWWAuthenticate, "Bearer realm=\"hx-idm\"");
    if (!reply.contentType.isEmpty())
        headers.append(QHttpHeaders::WellKnownHeader::ContentType, reply.contentType);
    responder.write(reply.body, headers, static_cast<QHttpServerResponder::StatusCode>(reply.status));
    return true;
}

void HttpFrontend::missingHandler(const QHttpServerRequest &, QHttpServerResponder &responder)
{
    responder.write(QHttpServerResponder::StatusCode::NotFound);
}

} // namespace hxidm::api
