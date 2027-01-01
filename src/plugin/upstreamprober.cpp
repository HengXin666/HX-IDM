#include "plugin/upstreamprober.h"

#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPromise>
#include <QRegularExpression>

namespace hxidm::plugin {

namespace {

constexpr qint64 kMaxBody = 256 * 1024;

bool bodyMatches(const QString &pattern, const QString &body)
{
    return !pattern.isEmpty() && QRegularExpression(pattern).match(body).hasMatch();
}

UpstreamStatus status(UpstreamHealth health, QString error = {})
{
    UpstreamStatus s;
    s.health = health;
    s.error = std::move(error);
    return s;
}

} // namespace

UpstreamStatus classifyProbe(const UpstreamProbe &probe, int httpStatus, const QString &networkError,
                             const QByteArray &rawBody)
{
    if (httpStatus == 0)
        return status(UpstreamHealth::Down, networkError.isEmpty() ? QStringLiteral("no response") : networkError);
    const QString body = QString::fromUtf8(rawBody);
    if (httpStatus == 429 || bodyMatches(probe.rateLimitPattern, body))
        return status(UpstreamHealth::RateLimited, QStringLiteral("HTTP %1").arg(httpStatus));
    if (httpStatus >= 500)
        return status(UpstreamHealth::Down, QStringLiteral("HTTP %1").arg(httpStatus));
    if (httpStatus == 401 || httpStatus == 403 || bodyMatches(probe.loginPattern, body))
        return status(UpstreamHealth::NeedsLogin, QStringLiteral("HTTP %1").arg(httpStatus));
    if (httpStatus >= 400)
        return status(UpstreamHealth::Down, QStringLiteral("HTTP %1").arg(httpStatus));
    if (!probe.okPattern.isEmpty() && !bodyMatches(probe.okPattern, body))
        return status(UpstreamHealth::Down, QStringLiteral("unexpected response (HTTP %1)").arg(httpStatus));
    return status(UpstreamHealth::Ok);
}

UpstreamProber::UpstreamProber(QObject *parent) : QObject(parent) {}

UpstreamProber::~UpstreamProber() = default;

QFuture<UpstreamStatus> UpstreamProber::run(const UpstreamProbe &probe, const QString &cookie)
{
    auto promise = std::make_shared<QPromise<UpstreamStatus>>();
    promise->start();
    QFuture<UpstreamStatus> future = promise->future();
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);

    QNetworkRequest req(probe.url);
    req.setTransferTimeout(int(m_timeout.count()));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    for (auto it = probe.headers.begin(); it != probe.headers.end(); ++it)
        req.setRawHeader(it.key().toUtf8(), it.value().toUtf8());
    if (!cookie.isEmpty())
        req.setRawHeader("Cookie", cookie.toUtf8());

    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    QNetworkReply *reply = m_nam->sendCustomRequest(req, probe.method.toUtf8());
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > kMaxBody)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [reply, promise, clock, probe] {
        reply->deleteLater();
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString netError = reply->error() == QNetworkReply::NoError ? QString() : reply->errorString();
        UpstreamStatus s = classifyProbe(probe, http, netError, reply->read(kMaxBody));
        s.latencyMs = int(clock->elapsed());
        promise->addResult(s);
        promise->finish();
    });
    return future;
}

} // namespace hxidm::plugin
