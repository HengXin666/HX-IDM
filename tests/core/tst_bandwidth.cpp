#include <core/TokenBucketBandwidth.h>

#include <QTest>
#include <QThread>
#include <atomic>

using namespace hxidm;
using namespace hxidm::core;
using namespace std::chrono_literals;

class TstBandwidth : public QObject {
    Q_OBJECT
private slots:
    void unlimitedGrantsAll();
    void globalRateOverTime();
    void taskAndQueueLimitsCombine();
    void retryAfter();
    void uploadSeparate();
    void threadSafe();
};

namespace {
struct FakeClock {
    std::chrono::steady_clock::time_point t{};
    TokenBucketBandwidth::Clock fn() { return [this] { return t; }; }
};
// Drains `id` in 1 KiB requests for `secs` simulated seconds at 10 ms steps.
qint64 drain(TokenBucketBandwidth &bw, FakeClock &clock, TaskId id, int secs)
{
    qint64 total = 0;
    for (int step = 0; step < secs * 100; ++step) {
        clock.t += 10ms;
        while (qint64 g = bw.acquire(id, 1024))
            total += g;
    }
    return total;
}
} // namespace

void TstBandwidth::unlimitedGrantsAll()
{
    TokenBucketBandwidth bw;
    QCOMPARE(bw.acquire(TaskId{1}, 1 << 30), qint64(1 << 30));
    QCOMPARE(bw.acquire(TaskId{1}, -5), 0);
    QCOMPARE(bw.retryAfter(TaskId{1}), 0ms);
}

void TstBandwidth::globalRateOverTime()
{
    FakeClock clock;
    TokenBucketBandwidth bw(clock.fn());
    bw.setGlobalLimit(100'000, 0);
    QCOMPARE(bw.acquire(TaskId{1}, 1'000'000), 100'000);   // starts with one second of burst
    QCOMPARE(bw.acquire(TaskId{1}, 1), 0);
    const qint64 got = drain(bw, clock, TaskId{1}, 5);
    QVERIFY2(qAbs(got - 500'000) <= 2'000, qPrintable(QString::number(got)));
}

void TstBandwidth::taskAndQueueLimitsCombine()
{
    FakeClock clock;
    TokenBucketBandwidth bw(clock.fn());
    bw.setGlobalLimit(1'000'000, 0);
    bw.setTaskLimit(TaskId{1}, 50'000);
    bw.setQueueLimit("slow", 20'000);
    bw.setTaskQueue(TaskId{2}, "slow");
    bw.setTaskQueue(TaskId{3}, "slow");
    QCOMPARE(bw.acquire(TaskId{1}, 1'000'000), 50'000);
    QCOMPARE(bw.acquire(TaskId{2}, 15'000), 15'000);
    QCOMPARE(bw.acquire(TaskId{3}, 15'000), 5'000);        // queue bucket shared by 2 and 3
    QCOMPARE(bw.acquire(TaskId{4}, 1'000'000), 1'000'000 - 70'000);   // global also paid for the others
    const qint64 t1 = drain(bw, clock, TaskId{1}, 2);
    QVERIFY2(qAbs(t1 - 100'000) <= 2'000, qPrintable(QString::number(t1)));
    bw.removeTask(TaskId{1});
    clock.t += 10ms;
    QVERIFY(bw.acquire(TaskId{1}, 1'000'000) > 50'000);   // only the global bucket remains
}

void TstBandwidth::retryAfter()
{
    FakeClock clock;
    TokenBucketBandwidth bw(clock.fn());
    bw.setTaskLimit(TaskId{1}, 8192);
    QCOMPARE(bw.retryAfter(TaskId{1}), 0ms);
    QCOMPARE(bw.acquire(TaskId{1}, 8192), 8192);
    QCOMPARE(bw.retryAfter(TaskId{1}), 500ms);             // 4096 bytes at 8192 B/s
    clock.t += 500ms;
    QCOMPARE(bw.retryAfter(TaskId{1}), 0ms);
    QCOMPARE(bw.acquire(TaskId{1}, 10'000), 4096);
    bw.setTaskLimit(TaskId{1}, 0);
    QCOMPARE(bw.acquire(TaskId{1}, 10'000), 10'000);
}

void TstBandwidth::uploadSeparate()
{
    FakeClock clock;
    TokenBucketBandwidth bw(clock.fn());
    bw.setGlobalLimit(0, 1000);
    QCOMPARE(bw.acquire(TaskId{1}, 5000), 5000);
    QCOMPARE(bw.acquireUpload(5000), 1000);
    QCOMPARE(bw.acquireUpload(1), 0);
    QVERIFY(bw.retryAfterUpload() > 0ms);
}

void TstBandwidth::threadSafe()
{
    FakeClock clock;   // frozen: total grants must equal the initial burst exactly
    TokenBucketBandwidth bw(clock.fn());
    bw.setGlobalLimit(1'000'000, 0);
    std::atomic<qint64> total{0};
    QList<QThread *> threads;
    for (int i = 0; i < 4; ++i) {
        threads.append(QThread::create([&, i] {
            for (int k = 0; k < 20'000; ++k)
                total += bw.acquire(TaskId{quint64(i + 1)}, 100);
        }));
        threads.last()->start();
    }
    for (QThread *t : threads) {
        t->wait();
        delete t;
    }
    QCOMPARE(total.load(), 1'000'000);
}

QTEST_GUILESS_MAIN(TstBandwidth)
#include "tst_bandwidth.moc"
