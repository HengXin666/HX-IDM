// Token buckets: global down/up, per task, per queue. A grant must fit every limited bucket it touches.
// Capacity is one second of rate; buckets start full. Thread-safe, never blocks.
#pragma once

#include <hxidm/services.h>

#include <QHash>
#include <QMutex>
#include <functional>

namespace hxidm::core {

class TokenBucketBandwidth final : public Bandwidth {
public:
    using TimePoint = std::chrono::steady_clock::time_point;
    using Clock = std::function<TimePoint()>;

    explicit TokenBucketBandwidth(Clock clock = {});

    void setGlobalLimit(qint64 downBytesPerSec, qint64 upBytesPerSec) override;
    void setTaskLimit(TaskId id, qint64 downBytesPerSec) override;
    qint64 acquire(TaskId id, qint64 want) override;
    std::chrono::milliseconds retryAfter(TaskId id) const override;
    std::pair<qint64, qint64> globalLimit() const override;
    qint64 taskLimit(TaskId id) const override;

    void setQueueLimit(const QString &queue, qint64 downBytesPerSec);
    void setTaskQueue(TaskId id, const QString &queue);
    void removeTask(TaskId id);
    qint64 acquireUpload(qint64 want);
    std::chrono::milliseconds retryAfterUpload() const;

    qint64 globalDownLimit() const;
    qint64 globalUpLimit() const;

private:
    struct Bucket {
        qint64 rate = 0;      // bytes/s, 0 = unlimited
        double tokens = 0;
        TimePoint last{};
        void setRate(qint64 r, TimePoint now);
        void refill(TimePoint now);
        std::chrono::milliseconds waitFor(qint64 bytes) const;
    };
    QList<Bucket *> limitedFor(TaskId id) const;   // caller holds m_mutex
    static qint64 grantFrom(const QList<Bucket *> &buckets, qint64 want, TimePoint now);
    static std::chrono::milliseconds waitOf(const QList<Bucket *> &buckets, TimePoint now);

    Clock m_clock;
    mutable QMutex m_mutex;
    mutable Bucket m_down;
    mutable Bucket m_up;
    mutable QHash<quint64, Bucket> m_tasks;
    mutable QHash<QString, Bucket> m_queues;
    QHash<quint64, QString> m_taskQueue;
};

} // namespace hxidm::core
