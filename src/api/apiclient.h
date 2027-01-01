// Blocking REST client for hxidm-cli and the native messaging host. Needs a QCoreApplication.
#pragma once

#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

namespace hxidm::api {

struct ClientReply {
    int status = 0;           // HTTP status, 0 = no response
    QByteArray body;
    QString error;            // transport error, empty when the server answered
    bool ok() const { return error.isEmpty() && status >= 200 && status < 300; }
    QJsonDocument json() const { return QJsonDocument::fromJson(body); }
    QString message() const;  // error text for humans: transport error or the API's error.message
};

class ApiClient {
public:
    ApiClient(QUrl base, QString token, int timeoutMs = 10000);
    // HXIDM_URL (default http://127.0.0.1:17800) and HXIDM_TOKEN.
    static ApiClient fromEnvironment();

    ClientReply get(const QString &path) const;
    ClientReply post(const QString &path, const QJsonObject &body) const;
    ClientReply put(const QString &path, const QJsonObject &body = {}) const;
    ClientReply del(const QString &path) const;
    const QUrl &baseUrl() const { return m_base; }

private:
    ClientReply send(const QByteArray &verb, const QString &path, const QByteArray &body) const;

    QUrl m_base;
    QString m_token;
    int m_timeoutMs;
};

} // namespace hxidm::api
