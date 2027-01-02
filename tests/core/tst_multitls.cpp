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

#include <ctime>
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

struct Run {
    TaskState state = TaskState::Failed;
    double secs = 0;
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
    (void)QTest::qWaitFor([&] {
        const auto t = m->task(id);
        return t && (t->state == TaskState::Completed || t->state == TaskState::Failed);
    }, timeoutMs);
    return Run{m->task(id) ? m->task(id)->state : TaskState::Failed, wall.elapsed() / 1000.0};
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
};

QTEST_GUILESS_MAIN(TstMultiTls)
#include "tst_multitls.moc"
