#include "plugin/jsbridge.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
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
    return {
        {QStringLiteral("status"), status.toInt()},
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
