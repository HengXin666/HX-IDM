// QtHttpServer front end: routes /ping, /api/v1, /jsonrpc (HTTP + WebSocket) and /mcp with auth.
#pragma once

#include "apiserver.h"
#include "aria2rpc.h"
#include "mcpserver.h"
#include "restapi.h"

#include <QAbstractHttpServer>
#include <QList>
#include <QPointer>
#include <QWebSocket>

namespace hxidm::api {

class HttpFrontend : public QAbstractHttpServer {
    Q_OBJECT
public:
    HttpFrontend(ApiService &service, const ApiServerConfig &config, QObject *parent = nullptr);

    void broadcast(const QJsonObject &notification);

protected:
    bool handleRequest(const QHttpServerRequest &request, QHttpServerResponder &responder) override;
    void missingHandler(const QHttpServerRequest &request, QHttpServerResponder &responder) override;

private:
    HttpReply route(const QHttpServerRequest &request);
    bool authorized(const QByteArray &authorization, const QByteArray &headerToken, const QHostAddress &peer) const;
    void acceptWebSockets();

    const ApiServerConfig &m_config;
    RestApi m_rest;
    Aria2Rpc m_rpc;
    McpServer m_mcp;
    QList<QPointer<QWebSocket>> m_sockets;
};

} // namespace hxidm::api
