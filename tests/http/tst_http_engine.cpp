// The http engine against a real local HTTP server: segmentation, resume, rescue, fallback, ETag, bandwidth.
#include "RangeServer.h"
#include "http.h"

#include <hxidm/services.h>

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <mutex>

using namespace hxidm;

namespace {

QByteArray randomBytes(qint64 n, quint32 seed)
{
    QByteArray b(n, Qt::Uninitialized);
    QRandomGenerator gen(seed);
    gen.fillRange(reinterpret_cast<quint32 *>(b.data()), n / 4);
    return b;
}

QByteArray sha256(const QByteArray &b) { return QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex(); }

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// Token bucket standing in for core's Bandwidth (owned by W3): limit bytes/s, burst of a quarter second.
class TestBucket final : public Bandwidth {
public:
    explicit TestBucket(qint64 rate) : rate_(rate) { last_.start(); }
    void setGlobalLimit(qint64 down, qint64) override { rate_ = down; }
    void setTaskLimit(TaskId, qint64) override {}
    qint64 acquire(TaskId, qint64 want) override
    {
        std::lock_guard lock(m_);
        refill();
        const qint64 grant = std::min<qint64>(want, qint64(tokens_));
        tokens_ -= double(grant);
        return grant;
    }
    std::chrono::milliseconds retryAfter(TaskId) const override { return std::chrono::milliseconds(20); }
    std::pair<qint64, qint64> globalLimit() const override { return {rate_, 0}; }
    qint64 taskLimit(TaskId) const override { return 0; }

private:
    void refill()
    {
        tokens_ = std::min(double(rate_) / 4, tokens_ + double(last_.restart()) * double(rate_) / 1000.0);
    }
    std::mutex m_;
    qint64 rate_;
    double tokens_ = 0;
    QElapsedTimer last_;
};

struct Run {
    std::unique_ptr<Job> job;
    QList<TaskState> states;
    std::optional<TaskError> error;
    bool done = false;
};

std::unique_ptr<Run> launch(const TaskSpec &spec, QByteArray resume = {}, Bandwidth *bw = nullptr)
{
    static auto engine = http::makeEngine();
    auto run = std::make_unique<Run>();
    run->job = engine->createJob(JobContext{TaskId{1}, spec, std::move(resume), bw, {}});
    Run *r = run.get();
    QObject::connect(r->job.get(), &Job::stateChanged, [r](TaskState s) { r->states << s; });
    QObject::connect(r->job.get(), &Job::failed, [r](TaskError e) { r->error = e; });
    QObject::connect(r->job.get(), &Job::finished, [r] { r->done = true; });
    r->job->start();
    return run;
}

// Resident memory of this process (the server and its body included), MiB
double rssMiB()
{
    QFile f(QStringLiteral("/proc/self/status"));
    if (!f.open(QIODevice::ReadOnly))
        return -1;
    for (const QByteArray &line : f.readAll().split('\n')) {
        if (line.startsWith("VmRSS:"))
            return line.mid(6).trimmed().split(' ').value(0).toDouble() / 1024;
    }
    return -1;
}

bool waitEnd(Run &r, int ms = 20000)
{
    return QTest::qWaitFor([&] { return r.done || r.error.has_value(); }, ms) && r.done;
}

} // namespace

class TstHttpEngine : public QObject {
    Q_OBJECT
private slots:
    void engineIdentity()
    {
        auto e = http::makeEngine();
        QCOMPARE(e->id(), QStringLiteral("http"));
        QVERIFY(e->schemes().contains(QStringLiteral("ftp")));
        QVERIFY(e->score(TaskSpec{.source = QStringLiteral("https://a/b")}) > 0);
        QCOMPARE(e->score(TaskSpec{.source = QStringLiteral("magnet:?xt=1")}), 0);
    }

    void segmentedDownloadIsByteExact()
    {
        RangeServer server(randomBytes(8 * 1024 * 1024, 1));
        server.contentDisposition = R"(attachment; filename="x.bin"; filename*=UTF-8''%E6%96%87%E4%BB%B6.bin)";
        QTemporaryDir dir;
        TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
        spec.options = {{QStringLiteral("maxConnections"), 4}, {QStringLiteral("sha256"), sha256(server.body)}};
        auto run = launch(spec);
        QVERIFY2(waitEnd(*run), run->error ? qPrintable(run->error->message) : "timeout");
        QCOMPARE(sha256(readFile(dir.filePath(QStringLiteral("文件.bin")))), sha256(server.body));
        QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("文件.bin.hxidm"))));
        QVERIFY(run->states.contains(TaskState::Verifying));
        int ranged = 0;
        for (const auto &r : server.requests)
            ranged += r.begin > 0;
        QVERIFY2(ranged >= 3, "expected parallel range requests");
        const TaskProgress p = run->job->progress();
        QCOMPARE(p.done, server.body.size());
        QCOMPARE(p.map.cells, 100);
        QCOMPARE(quint8(p.map.levels[99]), quint8(255));
    }

    // A server that limits each connection (Connection: close, one range per socket): N segments, N times the speed.
    void throughputScalesWithConnections()
    {
        const auto rate = [](int connections, qint64 size, quint32 seed) {
            RangeServer server(randomBytes(size, seed));
            server.rateFor = [](qint64) { return 1024 * 1024; };
            QTemporaryDir dir;
            TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
            spec.options = {{QStringLiteral("maxConnections"), connections}};
            QElapsedTimer clock;
            clock.start();
            auto run = launch(spec);
            const bool ok = waitEnd(*run, 60000)
                            && sha256(readFile(dir.filePath(QStringLiteral("file.bin")))) == sha256(server.body);
            const double mib = ok ? double(size) / (1024 * 1024) / (clock.elapsed() / 1000.0) : 0;
            qInfo("%d connections at 1 MiB/s each: %.2f MiB/s", connections, mib);
            return mib;
        };
        const double one = rate(1, 2 * 1024 * 1024, 21);
        const double eight = rate(8, 12 * 1024 * 1024, 22);
        QVERIFY(one > 0 && eight > 0);
        QVERIFY2(eight >= 4 * one, qPrintable(QStringLiteral("%1 vs %2").arg(one).arg(eight)));
    }

    // A connection that delivers in bursts (1 s apart): the shown speed stays near the average, no 250 ms sample
    // that falls to a fraction between bursts (#24, the 2 MB/s <-> 200 KB/s jumps).
    void speedIsSmoothedOverAWindow()
    {
        RangeServer server(randomBytes(7 * 1024 * 1024, 23));
        server.rateFor = [](qint64) { return 1024 * 1024; };
        server.burstMs = 1000;
        QTemporaryDir dir;
        TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
        spec.options = {{QStringLiteral("maxConnections"), 1}};
        auto run = launch(spec);
        QVERIFY(QTest::qWaitFor([&] { return run->job->progress().done >= 2 * 1024 * 1024; }, 15000));
        QList<qint64> seen;
        while (!run->done && !run->error && run->job->progress().done < 6 * 1024 * 1024) {
            QTest::qWait(50);
            seen.append(run->job->progress().downSpeed);
        }
        QVERIFY2(waitEnd(*run), run->error ? qPrintable(run->error->message) : "timeout");
        QVERIFY(seen.size() > 20);
        QList<qint64> sorted = seen;
        std::sort(sorted.begin(), sorted.end());
        const qint64 median = sorted[sorted.size() / 2];
        qInfo("speed samples: min %lld, median %lld, max %lld B/s", sorted.first(), median, sorted.last());
        QVERIFY2(sorted.first() * 2 >= median, qPrintable(QStringLiteral("min %1 median %2").arg(sorted.first()).arg(median)));
        QVERIFY2(median > 600 * 1024 && median < 1600 * 1024, qPrintable(QString::number(median)));
    }

    // Uneven connections (one at half speed, not slow enough to be rescued): a connection that finishes its
    // range takes half of the largest remaining one, so every connection stays busy to the end (IDM-style).
    void finishedConnectionsStealWorkToTheEnd()
    {
        RangeServer server(randomBytes(8 * 1024 * 1024, 24));
        server.rateFor = [](qint64 begin) { return begin == 0 ? 512 * 1024 : 1024 * 1024; };
        QTemporaryDir dir;
        TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
        spec.options = {{QStringLiteral("maxConnections"), 4}};
        QElapsedTimer clock;
        clock.start();
        auto run = launch(spec);
        QVERIFY(QTest::qWaitFor([&] { return run->job->progress().connections == 4; }, 10000));
        int fewest = 4;
        while (!run->done && !run->error && run->job->progress().done < 7 * 1024 * 1024) {
            fewest = std::min(fewest, int(run->job->progress().connections));
            QTest::qWait(20);
        }
        QVERIFY2(waitEnd(*run), run->error ? qPrintable(run->error->message) : "timeout");
        const qint64 ms = clock.elapsed();
        qInfo("4 connections (one at half speed), 8 MiB: %lld ms, fewest busy connections before the last MiB: %d",
              ms, fewest);
        QCOMPARE(sha256(readFile(dir.filePath(QStringLiteral("file.bin")))), sha256(server.body));
        QVERIFY2(fewest >= 3, qPrintable(QString::number(fewest)));
        QVERIFY2(ms < 3800, qPrintable(QString::number(ms)));   // no stealing: > 4 s for the 2 MiB at 512 KiB/s
    }

    // A connection that stops sending without closing (a CDN hiccup) holds the range it had: it is dropped
    // after stallTimeout and the range retried, instead of the file waiting a minute for its last bytes.
    void stalledConnectionIsDroppedAndRetried()
    {
        RangeServer server(randomBytes(4 * 1024 * 1024, 25));
        server.rateFor = [](qint64) { return 2 * 1024 * 1024; };
        server.stallOnceAt = 2 * 1024 * 1024;   // the third of four ranges
        QTemporaryDir dir;
        TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
        spec.options = {{QStringLiteral("maxConnections"), 4}, {QStringLiteral("stallTimeout"), 3}};
        QElapsedTimer clock;
        clock.start();
        auto run = launch(spec);
        QVERIFY2(waitEnd(*run, 30000), run->error ? qPrintable(run->error->message) : "timeout");
        QCOMPARE(sha256(readFile(dir.filePath(QStringLiteral("file.bin")))), sha256(server.body));
        QVERIFY2(clock.elapsed() < 15000, qPrintable(QString::number(clock.elapsed())));
    }

    void checksumMismatchFails()
    {
        RangeServer server(randomBytes(64 * 1024, 2));
        QTemporaryDir dir;
        TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
        spec.options = {{QStringLiteral("md5"), QStringLiteral("00000000000000000000000000000000")}};
        auto run = launch(spec);
        QVERIFY(!waitEnd(*run));
        QVERIFY(run->error);
        QCOMPARE(run->error->kind, TaskError::Kind::Checksum);
    }

    void http404IsFatal()
    {
        RangeServer server(randomBytes(1024, 3));
        server.failStatus = 404;
        QTemporaryDir dir;
        auto run = launch(TaskSpec{.source = server.url(), .saveDir = dir.path()});
        QVERIFY(!waitEnd(*run));
        QVERIFY(run->error);
        QCOMPARE(run->error->kind, TaskError::Kind::Http);
        QVERIFY(!run->error->retryable);
    }

    void pauseAndResumeInNewJob()
    {
        RangeServer server(randomBytes(4 * 1024 * 1024, 4));
        server.rateFor = [](qint64) { return 300 * 1024; };
        QTemporaryDir dir;
        TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
        spec.options = {{QStringLiteral("maxConnections"), 4}};
        auto first = launch(spec);
        QVERIFY(QTest::qWaitFor([&] { return first->job->progress().done > 1024 * 1024; }, 15000));
        first->job->pause();
        QTRY_VERIFY(first->states.contains(TaskState::Paused));
        const QByteArray state = first->job->saveState();
        const qint64 savedDone = first->job->progress().done;
        first.reset();

        server.rateFor = {};
        const qint64 sentBefore = server.bodyBytesSent();
        auto second = launch(spec, state);
        QVERIFY2(waitEnd(*second), second->error ? qPrintable(second->error->message) : "timeout");
        QCOMPARE(sha256(readFile(dir.filePath(QStringLiteral("file.bin")))), sha256(server.body));
        const qint64 resent = server.bodyBytesSent() - sentBefore;
        QVERIFY2(resent <= server.body.size() - savedDone + 1, qPrintable(QString::number(resent)));
    }

    // pause() then start() in the same turn: the queued "paused" echo must not park the running download.
    void pauseThenStartKeepsRunning()
    {
        RangeServer server(randomBytes(2 * 1024 * 1024, 11));
        server.rateFor = [](qint64) { return 512 * 1024; };
        QTemporaryDir dir;
        TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
        auto run = launch(spec);
        QVERIFY(QTest::qWaitFor([&] { return run->job->progress().done > 128 * 1024; }, 15000));
        run->job->pause();
        run->job->start();   // before the event loop delivers the pause echo
        QVERIFY2(waitEnd(*run), run->error ? qPrintable(run->error->message) : "timeout");
        QVERIFY2(!run->states.contains(TaskState::Paused), "a stale Paused arrived after start()");
        QCOMPARE(sha256(readFile(dir.filePath(QStringLiteral("file.bin")))), sha256(server.body));

        // A pause that stays a pause still reports it
        RangeServer other(randomBytes(1024 * 1024, 12));
        other.rateFor = [](qint64) { return 256 * 1024; };
        QTemporaryDir dir2;
        auto paused = launch(TaskSpec{.source = other.url(), .saveDir = dir2.path()});
        QVERIFY(QTest::qWaitFor([&] { return paused->job->progress().done > 64 * 1024; }, 15000));
        paused->job->pause();
        QTRY_VERIFY(paused->states.contains(TaskState::Paused));
    }

    void slowSegmentIsRescued()
    {
        RangeServer server(randomBytes(4 * 1024 * 1024, 5));
        server.rateFor = [](qint64 begin) { return begin == 0 ? 16 * 1024 : 2 * 1024 * 1024; };
        QTemporaryDir dir;
        TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
        spec.options = {{QStringLiteral("maxConnections"), 4}};
        QElapsedTimer clock;
        clock.start();
        auto run = launch(spec);
        QVERIFY2(waitEnd(*run), run->error ? qPrintable(run->error->message) : "timeout");
        QVERIFY2(clock.elapsed() < 15000, qPrintable(QString::number(clock.elapsed())));   // unrescued: ~64 s
        QCOMPARE(sha256(readFile(dir.filePath(QStringLiteral("file.bin")))), sha256(server.body));
        qint64 slowServed = 0;
        for (const auto &r : server.requests)
            slowServed += r.begin == 0 ? r.sent : 0;
        QVERIFY2(slowServed < 512 * 1024, qPrintable(QString::number(slowServed)));   // its 1 MiB range was taken over
    }

    void serverWithoutRangesUsesOneStream()
    {
        RangeServer server(randomBytes(2 * 1024 * 1024 + 3, 6));
        server.ranges = false;
        QTemporaryDir dir;
        auto run = launch(TaskSpec{.source = server.url(), .saveDir = dir.path()});
        QVERIFY2(waitEnd(*run), run->error ? qPrintable(run->error->message) : "timeout");
        QCOMPARE(sha256(readFile(dir.filePath(QStringLiteral("file.bin")))), sha256(server.body));
        QCOMPARE(run->job->progress().segments.size(), 1);
        QCOMPARE(server.requests.size(), 2);   // probe + one stream
    }

    void etagChangeRestarts()
    {
        RangeServer server(randomBytes(2 * 1024 * 1024, 7));
        server.rateFor = [](qint64) { return 256 * 1024; };
        QTemporaryDir dir;
        TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
        auto first = launch(spec);
        QVERIFY(QTest::qWaitFor([&] { return first->job->progress().done > 256 * 1024; }, 15000));
        first->job->pause();
        const QByteArray state = first->job->saveState();
        first.reset();

        server.body = randomBytes(server.body.size(), 8);   // same size, new bytes
        server.etag = "\"v2\"";
        server.rateFor = {};
        auto second = launch(spec, state);
        QVERIFY2(waitEnd(*second), second->error ? qPrintable(second->error->message) : "timeout");
        QCOMPARE(sha256(readFile(dir.filePath(QStringLiteral("file.bin")))), sha256(server.body));
    }

    void bandwidthLimitIsRespected()
    {
        RangeServer server(randomBytes(1536 * 1024, 9));
        QTemporaryDir dir;
        TestBucket bucket(512 * 1024);
        TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
        QElapsedTimer clock;
        clock.start();
        auto run = launch(spec, {}, &bucket);
        QVERIFY2(waitEnd(*run), run->error ? qPrintable(run->error->message) : "timeout");
        const qint64 ms = clock.elapsed();
        QVERIFY2(ms > 2300 && ms < 8000, qPrintable(QString::number(ms)));   // ideal 3 s
        QCOMPARE(sha256(readFile(dir.filePath(QStringLiteral("file.bin")))), sha256(server.body));
    }

    // 16 connections under a 1 MiB/s limit (#28): memory stays flat, the limit holds within 10 %, and the job
    // runs on at full speed once the limit is lifted. Before #28 a refused chunk stayed inside libcurl, with one
    // more receive buffer for every resume that was refused again: RSS grew for as long as the limit held.
    void bandwidthLimitKeepsMemoryFlat()
    {
        if (rssMiB() < 0)
            QSKIP("no /proc/self/status");
        constexpr qint64 rate = 1024 * 1024;
        RangeServer server(randomBytes(64 * 1024 * 1024, 12));
        QTemporaryDir dir;
        TestBucket bucket(rate);
        TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
        spec.options = {{QStringLiteral("maxConnections"), 16}, {QStringLiteral("sha256"), sha256(server.body)}};
        const double rss0 = rssMiB();   // the server and its body are in already
        double peak = rss0;
        auto run = launch(spec, {}, &bucket);
        QVERIFY(QTest::qWaitFor([&] {
            peak = std::max(peak, rssMiB());
            return run->job->progress().connections >= 16;
        }, 10000));
        QTest::qWait(2000);
        peak = std::max(peak, rssMiB());
        const qint64 done0 = run->job->progress().done;   // the rate is measured once every connection runs
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 12000 && !run->done && !run->error) {
            QTest::qWait(250);
            peak = std::max(peak, rssMiB());
        }
        QVERIFY2(!run->error, run->error ? qPrintable(run->error->message) : "");
        const qint64 got = run->job->progress().done - done0;
        const double ratio = double(got) * 1000 / double(clock.elapsed()) / double(rate);
        qInfo("16 connections at 1 MiB/s, %lld ms measured: %.2f of the limit; RSS %.1f -> peak %.1f MiB (+%.1f)",
              clock.elapsed(), ratio, rss0, peak, peak - rss0);
        QVERIFY2(peak - rss0 < 32, qPrintable(QStringLiteral("RSS grew %1 MiB").arg(peak - rss0)));
        QVERIFY2(ratio > 0.9 && ratio < 1.1, qPrintable(QString::number(ratio)));

        bucket.setGlobalLimit(1024LL * 1024 * 1024, 0);   // lifted: every paused connection resumes
        QVERIFY2(waitEnd(*run, 30000), run->error ? qPrintable(run->error->message) : "timeout");
        QCOMPARE(sha256(readFile(dir.filePath(QStringLiteral("file.bin")))), sha256(server.body));
    }

    void mirrorsShareTheWorkAndBadMirrorIsDropped()
    {
        const QByteArray body = randomBytes(4 * 1024 * 1024, 10);
        RangeServer primary(body), mirror(body), wrong(randomBytes(1024, 11));
        QTemporaryDir dir;
        TaskSpec spec{.source = primary.url(), .saveDir = dir.path()};
        spec.mirrors = {mirror.url(), wrong.url()};
        spec.options = {{QStringLiteral("maxConnections"), 4}};
        auto run = launch(spec);
        QVERIFY2(waitEnd(*run), run->error ? qPrintable(run->error->message) : "timeout");
        QCOMPARE(sha256(readFile(dir.filePath(QStringLiteral("file.bin")))), sha256(body));
        QVERIFY(mirror.bodyBytesSent() > 1024 * 1024);
        QCOMPARE(wrong.requests.size(), 1);   // probe only
    }
};

QTEST_GUILESS_MAIN(TstHttpEngine)
#include "tst_http_engine.moc"
