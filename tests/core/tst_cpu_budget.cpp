// CPU budget of the download core without UI (#26): a 10-file share through TaskManager + MultiJob + the http
// engine at ~30 MiB/s over 48 connections (3 files x 16), the shape of the real link that cost 1.5 cores.
// The server runs in a child process (this binary with --serve), so the CPU measured is the core's alone:
// TaskManager's 4 Hz poll, MultiJob's progress / saveState, the Store's resume saves and the curl workers.
#include "../http/RangeServer.h"
#include "TestEngine.h"
#include "http.h"

#include <core/core.h>

#include <QProcess>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

#include <ctime>

using namespace hxidm;
using namespace hxidm::core;
using namespace hxidm::test;

namespace {

constexpr qint64 kMiB = 1024 * 1024;
constexpr int kFiles = 10;
constexpr qint64 kFileSize = 40 * kMiB;
constexpr qint64 kRatePerConnection = 640 * 1024;   // 48 connections: ~30 MiB/s

double processCpuSeconds()
{
    timespec ts{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) / 1e9;
}

int serve()
{
    QByteArray body(kFileSize, Qt::Uninitialized);
    QRandomGenerator gen(26);
    gen.fillRange(reinterpret_cast<quint32 *>(body.data()), body.size() / 4);
    RangeServer server(body);
    server.rateFor = [](qint64) { return kRatePerConnection; };
    printf("%s\n", qPrintable(server.url(QStringLiteral("/"))));
    fflush(stdout);
    return QCoreApplication::exec();
}

} // namespace

class TstCpuBudget : public QObject {
    Q_OBJECT
private slots:
    void shareAt30MiBsStaysUnderBudget()
    {
        QProcess server;
        server.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--serve")});
        QVERIFY(server.waitForReadyRead(10000));
        const QString base = QString::fromUtf8(server.readLine()).trimmed();
        QVERIFY(base.startsWith(QStringLiteral("http://")));

        QTemporaryDir data, save;
        PageResolver resolver;
        for (int i = 0; i < kFiles; ++i)
            resolver.items.append(ResolvedItem{QStringLiteral("share/f%1.bin").arg(i), base + QStringLiteral("f%1.bin").arg(i), kFileSize});
        TaskManagerOptions o;
        o.dataDir = data.path();   // the app's poll (250 ms) and resume saves (2 s)
        auto m = makeTaskManagerImpl(std::move(o));
        auto engine = http::makeEngine();
        m->registry().addEngine(engine.get());
        m->registry().addResolver(&resolver);
        int changes = 0;
        connect(m.get(), &TaskManager::taskChanged, this, [&changes] { ++changes; });
        TaskSpec s;
        s.source = QStringLiteral("test://page.test/share");
        s.saveDir = save.path();
        s.options.insert(QStringLiteral("maxConnections"), 16);   // as the app sets it: a budget of 16 x 3

        const double cpu0 = processCpuSeconds();
        QElapsedTimer wall;
        wall.start();
        const TaskId id = m->add(s);
        int peakConnections = 0;
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const auto t = m->task(id);
                peakConnections = std::max(peakConnections, t ? t->progress.connections : 0);
                return t && (t->state == TaskState::Completed || t->state == TaskState::Failed);
            }(),
            120000);
        const double cpu = processCpuSeconds() - cpu0;
        const double secs = wall.elapsed() / 1000.0;
        QCOMPARE(m->task(id)->state, TaskState::Completed);
        server.kill();
        server.waitForFinished();

        const double gib = double(kFiles * kFileSize) / double(1 << 30);
        const double mibs = double(kFiles * kFileSize) / kMiB / secs;
        qInfo("%d x %lld MiB in %.1f s = %.1f MiB/s, peak %d connections, %d taskChanged: cpu %.2f s = %.1f %% of a core, "
              "%.2f s/GiB",
              kFiles, kFileSize / kMiB, secs, mibs, peakConnections, changes, cpu, 100.0 * cpu / secs, cpu / gib);
        QVERIFY2(peakConnections >= 40, qPrintable(QString::number(peakConnections)));
        QVERIFY2(peakConnections <= 48, qPrintable(QString::number(peakConnections)));   // the overlap is in the budget (#30)
        // libcurl alone needs ~0.3-0.5 s/GiB for plain http with file writes (work/bench/REPORT.md); the core's own
        // per-tick work must not multiply that. Measured on the 2-core CI box: see work/curlwrap-REPORT.md.
        QVERIFY2(cpu / gib < 4.0, qPrintable(QStringLiteral("%1 s/GiB").arg(cpu / gib, 0, 'f', 2)));
        QVERIFY2(100.0 * cpu / secs < 12.0, qPrintable(QStringLiteral("%1 % of a core").arg(100.0 * cpu / secs, 0, 'f', 1)));
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc > 1 && qstrcmp(argv[1], "--serve") == 0)
        return serve();
    TstCpuBudget t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_cpu_budget.moc"
