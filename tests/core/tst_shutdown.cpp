// SIGTERM to a process running the core: it must exit normally and leave the latest resume data in the store, with
// no periodic save to lean on. The test re-runs itself as the child (HXIDM_SHUTDOWN_CHILD=<data dir>).
#include "TestEngine.h"

#include <core/core.h>

#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <cstdio>

using namespace hxidm;
using namespace hxidm::core;
using namespace hxidm::test;
using namespace std::chrono_literals;

namespace {
constexpr qint64 kReadyAt = 200;

int runChild(const QString &dataDir, int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    quitOnTerminationSignals();
    TestEngine engine;
    engine.stats.chunk = 1;
    TaskManagerImpl tasks(TaskManagerOptions{.dataDir = dataDir, .pollInterval = 20ms, .resumeSaveInterval = 1h});
    tasks.registry().addEngine(&engine);
    TaskSpec spec;
    spec.source = QStringLiteral("test://cdn/big");
    spec.options.insert(QStringLiteral("size"), 1'000'000);
    const TaskId id = tasks.add(spec);
    QTimer ready;
    QObject::connect(&ready, &QTimer::timeout, &app, [&] {
        const auto t = tasks.task(id);
        if (t && t->progress.done >= kReadyAt) {
            ready.stop();
            std::printf("ready\n");
            std::fflush(stdout);
        }
    });
    ready.start(10);
    return app.exec();
}
} // namespace

class TstShutdown : public QObject {
    Q_OBJECT
private slots:
    void sigtermSavesResume();
};

void TstShutdown::sigtermSavesResume()
{
    QTemporaryDir dir;
    QProcess child;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("HXIDM_SHUTDOWN_CHILD"), dir.path());
    child.setProcessEnvironment(env);
    child.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    child.start(QCoreApplication::applicationFilePath(), {});
    QVERIFY(child.waitForStarted());
    QByteArray out;
    QTRY_VERIFY_WITH_TIMEOUT((child.waitForReadyRead(50), out += child.readAll()).contains("ready"), 10000);
    child.terminate();   // SIGTERM, as systemctl stop / restart sends
    QVERIFY(child.waitForFinished(10000));
    QCOMPARE(child.exitStatus(), QProcess::NormalExit);
    QCOMPARE(child.exitCode(), 0);

    Store store;
    QVERIFY(store.open(dir.filePath(QStringLiteral("hxidm.sqlite"))));
    const auto tasks = store.loadTasks();
    QCOMPARE(tasks.size(), 1);
    QVERIFY2(tasks[0].resume.toLongLong() >= kReadyAt, tasks[0].resume.constData());
    QVERIFY(tasks[0].snapshot.progress.done >= kReadyAt);
}

int main(int argc, char **argv)
{
    if (const QString dir = qEnvironmentVariable("HXIDM_SHUTDOWN_CHILD"); !dir.isEmpty())
        return runChild(dir, argc, argv);
    QCoreApplication app(argc, argv);
    TstShutdown t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_shutdown.moc"
