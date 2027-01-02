// A multi-file share over HTTPS through TaskManager + MultiJob + the http engine (#30):
// - the CA bundle is read once per process, not once per file (each file's probe and transfer multi used to load
//   the whole bundle again), counted with inotify on the bundle itself;
// - the TCP connections open at once stay within the task budget while the next file starts in a file's tail.
#include "../http/H2Server.h"
#include "TestEngine.h"
#include "http.h"

#include <core/core.h>

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QSocketNotifier>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <set>
#include <string>
#include <thread>
#include <sys/inotify.h>
#include <unistd.h>

using namespace hxidm;
using namespace hxidm::core;
using namespace hxidm::test;
using namespace std::chrono_literals;

namespace {

constexpr qint64 kMiB = 1024 * 1024;

QByteArray randomBytes(qint64 n, quint32 seed)
{
    QByteArray b(n, Qt::Uninitialized);
    QRandomGenerator gen(seed);
    gen.fillRange(reinterpret_cast<quint32 *>(b.data()), n / 4);
    return b;
}

double cpuSeconds()
{
    timespec ts{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) / 1e9;
}

qint64 rssKiB(const char *key)
{
    QFile f(QStringLiteral("/proc/self/status"));
    if (!f.open(QIODevice::ReadOnly))
        return -1;
    for (const QByteArray &line : f.readAll().split('\n'))
        if (line.startsWith(key))
            return line.mid(qstrlen(key)).trimmed().split(' ').value(0).toLongLong();
    return -1;
}

// Opens of one file by anyone, from construction on. inotify folds an event into an identical unread one, so the
// queue is drained as it fills and opens alternate with closes: a lower bound when opens overlap, exact otherwise.
class OpenCounter {
public:
    explicit OpenCounter(const QString &path)
    {
        fd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        if (fd_ < 0 || inotify_add_watch(fd_, QFile::encodeName(path).constData(), IN_OPEN | IN_CLOSE_NOWRITE) < 0)
            return;
        notifier_ = std::make_unique<QSocketNotifier>(fd_, QSocketNotifier::Read);
        QObject::connect(notifier_.get(), &QSocketNotifier::activated, notifier_.get(), [this] { drain(); });
    }
    ~OpenCounter()
    {
        notifier_.reset();
        if (fd_ >= 0)
            ::close(fd_);
    }
    int count()
    {
        drain();
        return opens_;
    }
    bool ok() const { return notifier_ != nullptr; }

private:
    void drain()
    {
        alignas(inotify_event) char buf[4096];
        for (ssize_t n; (n = ::read(fd_, buf, sizeof buf)) > 0;)
            for (char *p = buf; p < buf + n; p += sizeof(inotify_event) + reinterpret_cast<inotify_event *>(p)->len)
                opens_ += (reinterpret_cast<inotify_event *>(p)->mask & IN_OPEN) ? 1 : 0;
    }
    int fd_ = -1;
    int opens_ = 0;
    std::unique_ptr<QSocketNotifier> notifier_;
};

// Peak of client TCP connections to a port in ESTABLISHED state, read from the kernel every 2 ms on its own thread:
// the wire count, without the test server's event loop lag in noticing a close.
class WireCounter {
public:
    explicit WireCounter(quint16 port) : port_(port), thread_([this] { run(); }) {}
    ~WireCounter() { stop(); }
    int stop()
    {
        if (thread_.joinable()) {
            done_ = true;
            thread_.join();
        }
        return peak_;
    }

private:
    void run()
    {
        char want[8];
        std::snprintf(want, sizeof want, ":%04X", unsigned(port_));
        while (!done_) {
            std::set<std::string> open;   // by local address: a read racing the kernel's table can list a socket twice
            if (FILE *f = std::fopen("/proc/net/tcp", "r")) {
                char line[512];
                while (std::fgets(line, sizeof line, f)) {
                    char local[64], remote[64];
                    unsigned state = 0;
                    if (std::sscanf(line, "%*d: %63s %63s %x", local, remote, &state) == 3 && state == 1
                        && std::strstr(remote, want) && std::strlen(std::strstr(remote, want)) == 5)
                        open.insert(local);
                }
                std::fclose(f);
            }
            peak_ = std::max(peak_.load(), int(open.size()));
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    quint16 port_;
    std::atomic<bool> done_{false};
    std::atomic<int> peak_{0};
    std::thread thread_;
};

struct Run {
    TaskState state = TaskState::Failed;
    double secs = 0;
    int peakReported = 0;   // the task's progress.connections, sampled every 10 ms
};

Run runShare(const H2Server &server, int files, const QVariantMap &options, const QString &saveDir, int timeoutMs)
{
    QTemporaryDir data;
    PageResolver resolver;
    for (int i = 0; i < files; ++i)
        resolver.items.append(ResolvedItem{QStringLiteral("share/f%1.bin").arg(i), server.url() + QStringLiteral("?f=%1").arg(i),
                                           server.body.size()});
    TaskManagerOptions o;
    o.dataDir = data.path();
    o.pollInterval = 20ms;
    auto m = makeTaskManagerImpl(std::move(o));
    auto engine = http::makeEngine();
    m->registry().addEngine(engine.get());
    m->registry().addResolver(&resolver);
    TaskSpec s;
    s.source = QStringLiteral("test://page.test/share");
    s.saveDir = saveDir;
    s.options = options;
    QElapsedTimer wall;
    wall.start();
    const TaskId id = m->add(s);
    Run r;
    (void)QTest::qWaitFor([&] {
        const auto t = m->task(id);
        r.peakReported = std::max(r.peakReported, t ? t->progress.connections : 0);
        return t && (t->state == TaskState::Completed || t->state == TaskState::Failed);
    }, timeoutMs);
    r.state = m->task(id) ? m->task(id)->state : TaskState::Failed;
    r.secs = wall.elapsed() / 1000.0;
    return r;
}

} // namespace

class TstMultiTls : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        qputenv("NO_PROXY", "127.0.0.1,localhost");
        qputenv("no_proxy", "127.0.0.1,localhost");
    }

    void caBundleReadOncePerProcess()
    {
        // A bundle the size of the system one (the test CA appended), as the app verifies real hosts with
        QTemporaryDir dir, save;
        const QString bundle = dir.filePath(QStringLiteral("ca.pem"));
        QFile out(bundle);
        QVERIFY(out.open(QIODevice::WriteOnly));
        QFile system(QStringLiteral("/etc/ssl/certs/ca-certificates.crt"));
        if (system.open(QIODevice::ReadOnly))
            out.write(system.readAll());
        QFile test(H2Server::caFile());
        QVERIFY(test.open(QIODevice::ReadOnly));
        out.write(test.readAll());
        out.close();

        H2Server server(randomBytes(1 * kMiB, 30), 0);
        QVERIFY(server.ok());
        OpenCounter opens(bundle);
        QVERIFY(opens.ok());
        constexpr int kFiles = 20;
        const qint64 rss0 = rssKiB("VmRSS:");
        const double cpu0 = cpuSeconds();
        const Run r = runShare(server, kFiles, {{QStringLiteral("maxConnections"), 4}, {QStringLiteral("caFile"), bundle}},
                               save.path(), 60000);
        const double cpu = cpuSeconds() - cpu0;
        QCOMPARE(r.state, TaskState::Completed);
        const int n = opens.count();
        qInfo("%d files over HTTPS in %.2f s: CA bundle (%lld KiB) opened %d times, cpu %.2f s, RSS %lld -> %lld KiB "
              "(peak %lld), %d TCP connections",
              kFiles, r.secs, QFileInfo(bundle).size() / 1024, n, cpu, rss0, rssKiB("VmRSS:"), rssKiB("VmHWM:"),
              server.proxy->accepted);
        QVERIFY2(n <= 1, qPrintable(QStringLiteral("CA bundle opened %1 times for %2 files").arg(n).arg(kFiles)));
    }

    // maxConnections x parallelFiles is the task's budget on the wire: the file that starts in another file's tail
    // takes its connections from that budget instead of a full share on top (#30: 96 open for a budget of 48 with
    // files under 40 MiB). Throughput stays at the budget's rate across the file boundaries.
    void connectionPeakStaysInBudget_data()
    {
        QTest::addColumn<int>("files");
        QTest::addColumn<qint64>("size");
        QTest::newRow("small files, all tail") << 9 << 3 * kMiB;
        QTest::newRow("tails of larger files") << 4 << 12 * kMiB;
    }
    void connectionPeakStaysInBudget()
    {
        QFETCH(int, files);
        QFETCH(qint64, size);
        constexpr int kPerFile = 4, kParallel = 3, kBudget = kPerFile * kParallel;
        constexpr qint64 kRate = 256 * 1024;   // per TCP connection
        QTemporaryDir save;
        H2Server server(randomBytes(size, 31), kRate);
        QVERIFY(server.ok());
        WireCounter wire(server.proxy->port());
        const Run r = runShare(server, files,
                               {{QStringLiteral("maxConnections"), kPerFile}, {QStringLiteral("caFile"), H2Server::caFile()}},
                               save.path(), 90000);
        const int wirePeak = wire.stop();
        QCOMPARE(r.state, TaskState::Completed);
        const double mibs = double(files * size) / kMiB / r.secs;
        // What the budget moves with no file boundary: one 12 MiB file over all of its connections
        QTemporaryDir refSave;
        H2Server one(randomBytes(12 * kMiB, 32), kRate);
        QVERIFY(one.ok());
        const Run ref = runShare(one, 1, {{QStringLiteral("maxConnections"), kBudget}, {QStringLiteral("caFile"), H2Server::caFile()}},
                                 refSave.path(), 60000);
        QCOMPARE(ref.state, TaskState::Completed);
        const double budgetMibs = 12.0 / ref.secs;
        qInfo("%d x %lld MiB, budget %d: %.2f s, %.2f MiB/s (one file on the whole budget: %.2f, nominal %.2f), "
              "peak %d TCP established to the server (%d as its event loop saw them), peak %d reported, %d opened",
              files, size / kMiB, kBudget, r.secs, mibs, budgetMibs, double(kBudget * kRate) / kMiB, wirePeak,
              server.proxy->peakOpen, r.peakReported, server.proxy->accepted);
        QVERIFY2(wirePeak <= kBudget, qPrintable(QStringLiteral("peak %1 TCP connections open").arg(wirePeak)));
        QVERIFY2(r.peakReported <= kBudget, qPrintable(QString::number(r.peakReported)));
        QVERIFY2(mibs >= 0.8 * budgetMibs, qPrintable(QStringLiteral("%1 MiB/s").arg(mibs, 0, 'f', 2)));
    }
};

QTEST_GUILESS_MAIN(TstMultiTls)
#include "tst_multitls.moc"
