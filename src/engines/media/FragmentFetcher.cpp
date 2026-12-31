#include "FragmentFetcher.h"
#include "Aes128.h"

#include <hxidm/services.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>

namespace hxidm::media {

FragmentFetcher::FragmentFetcher(QNetworkAccessManager *nam, Options options, QObject *parent)
    : QObject(parent), m_nam(nam), m_opt(std::move(options))
{
}

FragmentFetcher::~FragmentFetcher()
{
    stop();
}

void FragmentFetcher::run(QList<FragmentWork> work)
{
    m_stopped = false;
    m_queue = std::move(work);
    if (m_queue.isEmpty()) {
        QTimer::singleShot(0, this, [this, gen = m_generation] { if (gen == m_generation) emit allDone(); });
        return;
    }
    pump();
}

void FragmentFetcher::stop()
{
    m_stopped = true;
    ++m_generation;
    m_queue.clear();
    m_pendingRetries = 0;
    const auto active = std::exchange(m_active, {});
    for (Active *a : active) {
        if (a->reply) {
            a->reply->disconnect(this);
            a->reply->abort();
            a->reply->deleteLater();
        }
        delete a;
    }
}

void FragmentFetcher::setMaxConnections(int n)
{
    m_opt.maxConnections = std::max(1, n);
    if (!m_stopped)
        pump();
}

qint64 FragmentFetcher::inFlightBytes() const
{
    qint64 n = 0;
    for (const Active *a : m_active)
        n += a->body.size();
    return n;
}

void FragmentFetcher::pump()
{
    while (!m_stopped && !m_queue.isEmpty() && m_active.size() + m_pendingRetries < m_opt.maxConnections)
        launch(m_queue.takeFirst(), 1);
    if (!m_stopped && m_queue.isEmpty() && m_active.isEmpty() && m_pendingRetries == 0)
        emit allDone();
}

void FragmentFetcher::launch(FragmentWork work, int attempt)
{
    QNetworkRequest req(work.fragment.url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    for (auto it = m_opt.headers.cbegin(); it != m_opt.headers.cend(); ++it)
        req.setRawHeader(it.key().toUtf8(), it.value().toUtf8());
    if (work.fragment.range)
        req.setRawHeader("Range", work.fragment.range->header());

    auto *a = new Active{std::move(work), nullptr, {}, attempt, false};
    a->reply = m_nam->get(req);
    if (m_opt.bandwidth)
        a->reply->setReadBufferSize(256 * 1024);
    m_active.append(a);
    connect(a->reply, &QNetworkReply::readyRead, this, [this, a] { drain(a); });
    connect(a->reply, &QNetworkReply::finished, this, [this, a] { drain(a); });
}

void FragmentFetcher::drain(Active *a)
{
    if (!a->reply || a->draining)
        return;
    QNetworkReply *reply = a->reply;
    const qint64 avail = reply->bytesAvailable();
    if (avail > 0) {
        qint64 grant = avail;
        if (m_opt.bandwidth)
            grant = std::min(avail, m_opt.bandwidth->acquire(m_opt.task, avail));
        if (grant > 0)
            a->body += reply->read(grant);
        if (grant < avail) {
            a->draining = true;
            const auto wait = m_opt.bandwidth ? m_opt.bandwidth->retryAfter(m_opt.task) : std::chrono::milliseconds(0);
            QTimer::singleShot(std::max<qint64>(wait.count(), 10), this, [this, a, gen = m_generation] {
                if (gen != m_generation)
                    return;
                a->draining = false;
                drain(a);
            });
            return;
        }
    }
    if (reply->isFinished())
        complete(a);
}

void FragmentFetcher::complete(Active *a)
{
    QNetworkReply *reply = a->reply;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto netError = reply->error();
    const QString errorText = reply->errorString();
    reply->disconnect(this);
    reply->deleteLater();
    a->reply = nullptr;

    if (netError != QNetworkReply::NoError || status < 200 || status >= 300) {
        const bool retryable = status == 0 || status == 408 || status == 429 || status >= 500;
        retryOrFail(a, status ? QStringLiteral("HTTP %1 for %2").arg(status).arg(a->work.fragment.url.toString())
                              : errorText, retryable);
        return;
    }
    if (status == 200 && a->work.fragment.range) {
        const ByteRange r = *a->work.fragment.range;
        a->body = a->body.mid(r.offset, r.length);   // server ignored Range
    }
    if (const auto err = store(*a)) {
        m_active.removeOne(a);
        delete a;
        stop();
        emit failed({TaskError::Kind::Disk, *err, false});
        return;
    }
    const int index = a->work.index;
    const qint64 bytes = a->body.size();
    m_active.removeOne(a);
    delete a;
    emit fragmentDone(index, bytes);
    pump();
}

void FragmentFetcher::retryOrFail(Active *a, const QString &why, bool retryable)
{
    m_active.removeOne(a);
    if (!retryable || a->attempt >= m_opt.maxAttempts) {
        const QString message = QStringLiteral("fragment %1 failed after %2 attempt(s): %3")
                                    .arg(a->work.index).arg(a->attempt).arg(why);
        delete a;
        stop();
        emit failed({retryable ? TaskError::Kind::Network : TaskError::Kind::Http, message, retryable});
        return;
    }
    ++m_pendingRetries;
    const int delay = 300 * (1 << (a->attempt - 1));
    QTimer::singleShot(delay, this, [this, work = a->work, next = a->attempt + 1, gen = m_generation] {
        if (gen != m_generation)
            return;
        --m_pendingRetries;
        launch(work, next);
    });
    delete a;
}

std::optional<QString> FragmentFetcher::store(const Active &a)
{
    QByteArray payload = a.body;
    if (const auto &aes = a.work.fragment.aes) {
        const auto plain = aes128CbcDecrypt(payload, m_keys.value(aes->keyUrl), aes->iv);
        if (!plain)
            return QStringLiteral("AES-128 decryption failed for fragment %1 (wrong key or corrupt data)").arg(a.work.index);
        payload = *plain;
    }
    QDir().mkpath(QFileInfo(a.work.outPath).absolutePath());
    const QString part = a.work.outPath + QStringLiteral(".part");
    QFile f(part);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(payload) != payload.size())
        return QStringLiteral("cannot write %1: %2").arg(part, f.errorString());
    f.close();
    QFile::remove(a.work.outPath);
    if (!QFile::rename(part, a.work.outPath))
        return QStringLiteral("cannot rename %1").arg(part);
    return std::nullopt;
}

} // namespace hxidm::media
