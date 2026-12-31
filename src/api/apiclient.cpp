#include "apiclient.h"

#include <QBuffer>
#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>

namespace hxidm::api {

QString ClientReply::message() const
{
    if (!error.isEmpty())
        return error;
    const auto msg = json().object().value("error").toObject().value("message").toString();
    return msg.isEmpty() ? QStringLiteral("HTTP %1").arg(status) : msg;
}

ApiClient::ApiClient(QUrl base, QString token, int timeoutMs)
    : m_base(std::move(base)), m_token(std::move(token)), m_timeoutMs(timeoutMs)
{
}

ApiClient ApiClient::fromEnvironment()
{
    const QString url = qEnvironmentVariable("HXIDM_URL", QStringLiteral("http://127.0.0.1:17800"));
    return ApiClient(QUrl(url), qEnvironmentVariable("HXIDM_TOKEN"));
}

ClientReply ApiClient::get(const QString &path) const { return send("GET", path, {}); }
ClientReply ApiClient::post(const QString &path, const QJsonObject &body) const
{
    return send("POST", path, QJsonDocument(body).toJson(QJsonDocument::Compact));
}
ClientReply ApiClient::put(const QString &path, const QJsonObject &body) const
{
    return send("PUT", path, QJsonDocument(body).toJson(QJsonDocument::Compact));
}
ClientReply ApiClient::del(const QString &path) const { return send("DELETE", path, {}); }

ClientReply ApiClient::send(const QByteArray &verb, const QString &path, const QByteArray &body) const
{
    QNetworkAccessManager nam;
    QUrl url = m_base;
    const auto q = path.indexOf(u'?');
    QString basePath = url.path();
    if (basePath.endsWith(u'/'))
        basePath.chop(1);
    url.setPath(basePath + (q < 0 ? path : path.left(q)));
    if (q >= 0)
        url.setQuery(path.mid(q + 1));
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));
    if (!m_token.isEmpty())
        req.setRawHeader("Authorization", "Bearer " + m_token.toUtf8());
    req.setTransferTimeout(m_timeoutMs);
    QBuffer payload;
    payload.setData(body);
    payload.open(QIODevice::ReadOnly);
    QNetworkReply *reply = nam.sendCustomRequest(req, verb, &payload);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    ClientReply out;
    out.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    out.body = reply->readAll();
    if (out.status == 0)
        out.error = reply->errorString();
    reply->deleteLater();
    return out;
}

} // namespace hxidm::api
