#include "TokenBucketBandwidth.h"

#include <algorithm>
#include <cmath>

namespace hxidm::core {

namespace {
constexpr qint64 kRetryChunk = 4096;   // retryAfter waits until this much (or a full second) is available
}

void TokenBucketBandwidth::Bucket::setRate(qint64 r, TimePoint now)
{
    rate = std::max<qint64>(r, 0);
    tokens = double(rate);
    last = now;
}

void TokenBucketBandwidth::Bucket::refill(TimePoint now)
{
    if (rate <= 0)
        return;
    const double secs = std::chrono::duration<double>(now - last).count();
    if (secs > 0)
        tokens = std::min(double(rate), tokens + secs * double(rate));
    last = now;
}

std::chrono::milliseconds TokenBucketBandwidth::Bucket::waitFor(qint64 bytes) const
{
    const double target = double(std::min(bytes, rate));
    if (rate <= 0 || tokens >= target)
        return std::chrono::milliseconds(0);
    return std::chrono::milliseconds(qint64(std::ceil((target - tokens) * 1000.0 / double(rate))));
}

TokenBucketBandwidth::TokenBucketBandwidth(Clock clock)
    : m_clock(clock ? std::move(clock) : Clock([] { return std::chrono::steady_clock::now(); }))
{
}

void TokenBucketBandwidth::setGlobalLimit(qint64 down, qint64 up)
{
    QMutexLocker lock(&m_mutex);
    const auto now = m_clock();
    m_down.setRate(down, now);
    m_up.setRate(up, now);
}

void TokenBucketBandwidth::setTaskLimit(TaskId id, qint64 down)
{
    QMutexLocker lock(&m_mutex);
    if (down <= 0)
        m_tasks.remove(id.value);
    else
        m_tasks[id.value].setRate(down, m_clock());
}

std::pair<qint64, qint64> TokenBucketBandwidth::globalLimit() const
{
    QMutexLocker lock(&m_mutex);
    return {m_down.rate, m_up.rate};
}

qint64 TokenBucketBandwidth::taskLimit(TaskId id) const
{
    QMutexLocker lock(&m_mutex);
    const auto it = m_tasks.constFind(id.value);
    return it == m_tasks.cend() ? 0 : it->rate;
}

void TokenBucketBandwidth::setQueueLimit(const QString &queue, qint64 down)
{
    QMutexLocker lock(&m_mutex);
    if (down <= 0)
        m_queues.remove(queue);
    else if (m_queues.value(queue).rate != down)
        m_queues[queue].setRate(down, m_clock());
}

void TokenBucketBandwidth::setTaskQueue(TaskId id, const QString &queue)
{
    QMutexLocker lock(&m_mutex);
    m_taskQueue.insert(id.value, queue);
}

void TokenBucketBandwidth::removeTask(TaskId id)
{
    QMutexLocker lock(&m_mutex);
    m_tasks.remove(id.value);
    m_taskQueue.remove(id.value);
}

QList<TokenBucketBandwidth::Bucket *> TokenBucketBandwidth::limitedFor(TaskId id) const
{
    QList<Bucket *> out;
    if (m_down.rate > 0)
        out.append(&m_down);
    if (auto it = m_tasks.find(id.value); it != m_tasks.end())
        out.append(&*it);
    if (auto q = m_taskQueue.constFind(id.value); q != m_taskQueue.constEnd()) {
        if (auto it = m_queues.find(*q); it != m_queues.end())
            out.append(&*it);
    }
    return out;
}

qint64 TokenBucketBandwidth::grantFrom(const QList<Bucket *> &buckets, qint64 want, TimePoint now)
{
    qint64 grant = std::max<qint64>(want, 0);
    for (Bucket *b : buckets) {
        b->refill(now);
        grant = std::min(grant, qint64(std::floor(std::max(b->tokens, 0.0))));
    }
    for (Bucket *b : buckets)
        b->tokens -= double(grant);
    return grant;
}

std::chrono::milliseconds TokenBucketBandwidth::waitOf(const QList<Bucket *> &buckets, TimePoint now)
{
    std::chrono::milliseconds wait(0);
    for (Bucket *b : buckets) {
        b->refill(now);
        wait = std::max(wait, b->waitFor(kRetryChunk));
    }
    return wait;
}

qint64 TokenBucketBandwidth::acquire(TaskId id, qint64 want)
{
    QMutexLocker lock(&m_mutex);
    return grantFrom(limitedFor(id), want, m_clock());
}

std::chrono::milliseconds TokenBucketBandwidth::retryAfter(TaskId id) const
{
    QMutexLocker lock(&m_mutex);
    return waitOf(limitedFor(id), m_clock());
}

qint64 TokenBucketBandwidth::acquireUpload(qint64 want)
{
    QMutexLocker lock(&m_mutex);
    if (m_up.rate <= 0)
        return std::max<qint64>(want, 0);
    return grantFrom({&m_up}, want, m_clock());
}

std::chrono::milliseconds TokenBucketBandwidth::retryAfterUpload() const
{
    QMutexLocker lock(&m_mutex);
    if (m_up.rate <= 0)
        return std::chrono::milliseconds(0);
    return waitOf({&m_up}, m_clock());
}

qint64 TokenBucketBandwidth::globalDownLimit() const
{
    QMutexLocker lock(&m_mutex);
    return m_down.rate;
}

qint64 TokenBucketBandwidth::globalUpLimit() const
{
    QMutexLocker lock(&m_mutex);
    return m_up.rate;
}

} // namespace hxidm::core
