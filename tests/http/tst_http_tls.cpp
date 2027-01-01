// The http engine against an HTTPS server that offers HTTP/2, behind a proxy that throttles each TCP connection
// (a CDN that limits per connection, #24). Every running segment must be its own TCP connection, so N segments
// download about N times as fast as one.
#include "H2Server.h"
#include "http.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;

namespace {

constexpr qint64 kMiB = 1024 * 1024;

QByteArray randomBytes(qint64 n, quint32 seed)
{
    QByteArray b(n, Qt::Uninitialized);
    QRandomGenerator gen(seed);
    gen.fillRange(reinterpret_cast<quint32 *>(b.data()), n / 4);
    return b;
}

QByteArray fileHash(const QString &path)
{
    QFile f(path);
    QCryptographicHash h(QCryptographicHash::Sha256);
    return f.open(QIODevice::ReadOnly) && h.addData(&f) ? h.result() : QByteArray();
}

struct Result {
    bool ok = false;
    QString error;
    double mibPerSecond = 0;
    int peakConnections = 0;
    int accepted = 0;
};

// raiseTo > 0: start with `connections`, raise to raiseTo once the first connection moves bytes. Segments added to a
// running download (a split, a slow-segment rescue, a file given more of the task's budget) start while a
// connection to the host is already open: that is where HTTP/2 multiplexing put them on the busy connection.
Result fetch(qint64 size, int connections, qint64 ratePerConnection, quint32 seed, int raiseTo = 0)
{
    static auto engine = http::makeEngine();
    H2Server server(randomBytes(size, seed), ratePerConnection);
    if (!server.ok())
        return {false, QStringLiteral("TLS server did not start")};
    QTemporaryDir dir;
    TaskSpec spec{.source = server.url(), .saveDir = dir.path()};
    spec.options = {{QStringLiteral("maxConnections"), connections}, {QStringLiteral("caFile"), H2Server::caFile()}};
    auto job = engine->createJob(JobContext{TaskId{1}, spec, {}, nullptr, {}});
    bool done = false;
    QString error;
    QObject::connect(job.get(), &Job::finished, [&] { done = true; });
    QObject::connect(job.get(), &Job::failed, [&](const TaskError &e) { error = e.message; });
    QElapsedTimer clock;
    clock.start();
    job->start();
    if (raiseTo > 0) {
        (void)QTest::qWaitFor([&] { return job->progress().done > 256 * 1024 || done || !error.isEmpty(); }, 20000);
        job->setMaxConnections(raiseTo);
    }
    (void)QTest::qWaitFor([&] { return done || !error.isEmpty(); }, 60000);
    const double secs = clock.elapsed() / 1000.0;
    Result r;
    r.peakConnections = server.proxy->peakOpen;
    r.accepted = server.proxy->accepted;
    r.mibPerSecond = double(size) / kMiB / secs;
    r.ok = done && fileHash(dir.filePath(QStringLiteral("file.bin")))
                       == QCryptographicHash::hash(server.body, QCryptographicHash::Sha256);
    r.error = done ? (r.ok ? QString() : QStringLiteral("bytes differ")) : (error.isEmpty() ? QStringLiteral("timeout") : error);
    qInfo("%lld MiB, %d connections, %lld KiB/s per TCP connection: %.2f MiB/s, peak %d TCP connections open, %d opened",
          size / kMiB, connections, ratePerConnection / 1024, r.mibPerSecond, r.peakConnections, r.accepted);
    return r;
}

} // namespace

class TstHttpTls : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        qputenv("NO_PROXY", "127.0.0.1,localhost");   // the server is local even where https_proxy is set
        qputenv("no_proxy", "127.0.0.1,localhost");
    }

    void eachSegmentHasItsOwnTcpConnection()
    {
        const Result r = fetch(8 * kMiB, 8, 1 * kMiB, 1);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY2(r.peakConnections >= 8, qPrintable(QStringLiteral("peak %1 TCP connections for 8 segments")
                                                          .arg(r.peakConnections)));
        // the probe plus one per segment: no reconnect or re-probe per segment
        QVERIFY2(r.accepted <= 10, qPrintable(QStringLiteral("%1 TCP connections opened").arg(r.accepted)));
    }

    void segmentsAddedLaterGetTheirOwnTcpConnection()
    {
        const Result r = fetch(12 * kMiB, 1, 1 * kMiB, 4, 8);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY2(r.peakConnections >= 8, qPrintable(QStringLiteral("peak %1 TCP connections after raising to 8")
                                                          .arg(r.peakConnections)));
        QVERIFY2(r.mibPerSecond >= 3.0, qPrintable(QString::number(r.mibPerSecond)));   // one connection: 1 MiB/s
    }

    void throughputScalesWithSegments()
    {
        const Result one = fetch(2 * kMiB, 1, 1 * kMiB, 2);
        QVERIFY2(one.ok, qPrintable(one.error));
        const Result eight = fetch(12 * kMiB, 8, 1 * kMiB, 3);
        QVERIFY2(eight.ok, qPrintable(eight.error));
        // ideal 8x; a loaded 2-core CI box still gets well past 4x when segments do not share one connection
        QVERIFY2(eight.mibPerSecond >= 4 * one.mibPerSecond,
                 qPrintable(QStringLiteral("1 conn %1 MiB/s, 8 conns %2 MiB/s")
                                .arg(one.mibPerSecond, 0, 'f', 2).arg(eight.mibPerSecond, 0, 'f', 2)));
    }
};

QTEST_GUILESS_MAIN(TstHttpTls)
#include "tst_http_tls.moc"
