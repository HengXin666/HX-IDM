#include "plugin/jsbridge.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QNetworkReply>
#include <QTimer>
#include <QUrl>

namespace hxidm::plugin {

namespace {

constexpr qint64 kMaxBodyBytes = 16 * 1024 * 1024;

QString toJson(const QJsonObject &o)
{
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void callBack(const QJSValue &done, const QJsonObject &payload)
{
    QJSValue fn = done;
    fn.call({QJSValue(toJson(payload))});
}

QJsonObject replyToJson(QNetworkReply *reply)
{
    const QVariant status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
    if (!status.isValid())
        return {{QStringLiteral("error"), reply->errorString()}};
    QJsonObject headers;
    for (const auto &[name, value] : reply->rawHeaderPairs()) {
        const QString key = QString::fromLatin1(name).toLower();
        const QString prev = headers.value(key).toString();
        const QString v = QString::fromUtf8(value);
        headers.insert(key, prev.isEmpty() ? v : prev + QStringLiteral(", ") + v);
    }
    // Set-Cookie as name -> value, so a script can carry a session by hand (credentials: 'omit')
    QJsonObject cookies;
    for (const QNetworkCookie &c : reply->header(QNetworkRequest::SetCookieHeader).value<QList<QNetworkCookie>>())
        cookies.insert(QString::fromUtf8(c.name()), QString::fromUtf8(c.value()));
    return {
        {QStringLiteral("status"), status.toInt()},
        {QStringLiteral("cookies"), cookies},
        {QStringLiteral("url"), reply->url().toString()},
        {QStringLiteral("headers"), headers},
        {QStringLiteral("text"), QString::fromUtf8(reply->read(kMaxBodyBytes))},
    };
}

} // namespace

JsBridge::JsBridge(CallTable &calls, LogFn log, int fetchTimeoutMs, QObject *parent)
    : QObject(parent)
    , m_calls(calls)
    , m_log(std::move(log))
    , m_fetchTimeoutMs(fetchTimeoutMs)
    , m_nam(new QNetworkAccessManager(this))
{
}

void JsBridge::log(const QString &message)
{
    if (m_log)
        m_log(message);
}

void JsBridge::fetch(const QString &url, const QString &optionsJson, const QJSValue &done)
{
    const QUrl target(url);
    const QString scheme = target.scheme().toLower();
    if (!target.isValid() || (scheme != QLatin1String("http") && scheme != QLatin1String("https"))) {
        callBack(done, {{QStringLiteral("error"), QStringLiteral("fetch: only http(s) urls are allowed")}});
        return;
    }
    const QJsonObject options = QJsonDocument::fromJson(optionsJson.toUtf8()).object();
    QNetworkRequest request(target);
    request.setTransferTimeout(m_fetchTimeoutMs);
    const QJsonObject headers = options.value(QLatin1String("headers")).toObject();
    for (auto it = headers.begin(); it != headers.end(); ++it)
        request.setRawHeader(it.key().toUtf8(), it.value().toString().toUtf8());
    // redirect: 'manual' returns the 3xx itself (read headers.location); default follows like a browser
    if (options.value(QLatin1String("redirect")).toString() == QLatin1String("manual"))
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    // credentials: 'omit' keeps the plugin's shared cookie jar out: only the Cookie header given is sent,
    // and Set-Cookie is not stored
    if (options.value(QLatin1String("credentials")).toString() == QLatin1String("omit")) {
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    }
    const QByteArray method = options.value(QLatin1String("method")).toString(QStringLiteral("GET")).toUpper().toUtf8();
    const QByteArray body = options.value(QLatin1String("body")).toString().toUtf8();

    QNetworkReply *reply = m_nam->sendCustomRequest(request, method, body);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        callBack(done, replyToJson(reply));
    });
}

void JsBridge::sleep(int ms, const QJSValue &done)
{
    QTimer::singleShot(std::max(0, ms), this, [done] {
        QJSValue fn = done;
        fn.call();
    });
}

void JsBridge::complete(int callId, bool ok, const QString &json)
{
    if (!ok) {
        m_calls.finish(callId, {false, {}, json});
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(QStringLiteral("[%1]").arg(json).toUtf8());
    m_calls.finish(callId, {true, doc.array().at(0), {}});
}

QString JsBridge::resolveUrl(const QString &base, const QString &relative) const
{
    return QUrl(base).resolved(QUrl(relative)).toString();
}

} // namespace hxidm::plugin
