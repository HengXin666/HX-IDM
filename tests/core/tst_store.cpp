#include <core/core.h>

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using namespace hxidm::core;

class TstStore : public QObject {
    Q_OBJECT
private slots:
    void schemaAndWal();
    void taskRoundTrip();
    void resumeAndRemove();
    void queuesSettingsPlugins();
    void reopenKeepsData();
};

namespace {
TaskRecord sampleRecord()
{
    TaskRecord r;
    auto &s = r.snapshot;
    s.id = TaskId{42};
    s.spec.source = QStringLiteral("https://example.com/a b.iso");
    s.spec.saveDir = QStringLiteral("/tmp/dl");
    s.spec.queue = QStringLiteral("night");
    s.spec.headers.insert(QStringLiteral("Referer"), QStringLiteral("https://example.com/"));
    s.spec.mirrors = {QStringLiteral("https://m1.example.com/a.iso")};
    s.spec.options.insert(QStringLiteral("maxConnections"), 8);
    s.state = TaskState::Paused;
    s.displayName = QStringLiteral("a b.iso");
    s.engine = QStringLiteral("http");
    s.files = {FileEntry{0, QStringLiteral("dir/x.bin"), 100, 50, false, 2}};
    s.error = TaskError{TaskError::Kind::Network, QStringLiteral("reset"), true};
    s.createdAt = QDateTime::fromMSecsSinceEpoch(1'700'000'000'000);
    s.progress.total = 1000;
    s.progress.done = 250;
    r.resume = QByteArray("\x00\x01resume", 8);
    r.stage = PipelineStage::Ready;
    r.retries = 2;
    return r;
}
} // namespace

void TstStore::schemaAndWal()
{
    QTemporaryDir dir;
    Store store;
    QVERIFY(store.open(dir.filePath("s.sqlite")));
    QCOMPARE(store.schemaVersion(), Store::kSchemaVersion);
    QCOMPARE(store.journalMode(), QStringLiteral("wal"));
}

void TstStore::taskRoundTrip()
{
    QTemporaryDir dir;
    Store store;
    QVERIFY(store.open(dir.filePath("s.sqlite")));
    QVERIFY(store.saveTask(sampleRecord()));
    const auto all = store.loadTasks();
    QCOMPARE(all.size(), 1);
    const auto &r = all.first();
    const auto &s = r.snapshot;
    QCOMPARE(s.id.value, 42u);
    QCOMPARE(s.spec.source, QStringLiteral("https://example.com/a b.iso"));
    QCOMPARE(s.spec.queue, QStringLiteral("night"));
    QCOMPARE(s.spec.headers.value("Referer"), QStringLiteral("https://example.com/"));
    QCOMPARE(s.spec.mirrors.size(), 1);
    QCOMPARE(s.spec.options.value("maxConnections").toInt(), 8);
    QCOMPARE(hxidm::stateName(s.state), hxidm::stateName(TaskState::Paused));
    QCOMPARE(s.engine, QStringLiteral("http"));
    QCOMPARE(s.files.size(), 1);
    QCOMPARE(s.files[0].path, QStringLiteral("dir/x.bin"));
    QCOMPARE(s.files[0].wanted, false);
    QCOMPARE(s.files[0].priority, 2);
    QCOMPARE(s.error.kind, TaskError::Kind::Network);
    QVERIFY(s.error.retryable);
    QCOMPARE(s.createdAt, QDateTime::fromMSecsSinceEpoch(1'700'000'000'000));
    QVERIFY(!s.finishedAt.isValid());
    QCOMPARE(s.progress.total, 1000);
    QCOMPARE(r.resume, QByteArray("\x00\x01resume", 8));
    QCOMPARE(r.stage, PipelineStage::Ready);
    QCOMPARE(r.retries, 2);
    QCOMPARE(store.maxTaskId(), 42u);
}

void TstStore::resumeAndRemove()
{
    QTemporaryDir dir;
    Store store;
    QVERIFY(store.open(dir.filePath("s.sqlite")));
    QVERIFY(store.saveTask(sampleRecord()));
    QVERIFY(store.saveResume(TaskId{42}, "blob2", 900, 1000));
    auto r = store.loadTasks().first();
    QCOMPARE(r.resume, QByteArray("blob2"));
    QCOMPARE(r.snapshot.progress.done, 900);
    QVERIFY(store.removeTask(TaskId{42}));
    QVERIFY(store.loadTasks().isEmpty());
}

void TstStore::queuesSettingsPlugins()
{
    QTemporaryDir dir;
    Store store;
    QVERIFY(store.open(dir.filePath("s.sqlite")));
    QVERIFY(store.saveQueue({QStringLiteral("night"), 2, 1024, QStringLiteral("0 2 * * *"), QStringLiteral("0 7 * * *")}));
    const auto qs = store.loadQueues();
    QCOMPARE(qs.size(), 1);
    QCOMPARE(qs[0].maxActive, 2);
    QCOMPARE(qs[0].speedLimit, 1024);
    QCOMPARE(qs[0].stopCron, QStringLiteral("0 7 * * *"));

    Settings settings(store);
    QCOMPARE(settings.get<int>("maxConnections", 16), 16);
    QVERIFY(settings.set("maxConnections", 8));
    QVERIFY(settings.set("downloadDir", QStringLiteral("/data/下载")));
    QVERIFY(settings.set("darkMode", true));
    QVERIFY(settings.set("limit", qint64(5'000'000'000)));
    QCOMPARE(settings.get<int>("maxConnections"), 8);
    QCOMPARE(settings.get<QString>("downloadDir"), QStringLiteral("/data/下载"));
    QCOMPARE(settings.get<bool>("darkMode"), true);
    QCOMPARE(settings.get<qint64>("limit"), qint64(5'000'000'000));

    QVERIFY(store.pluginEnabled("hx.x"));
    QVERIFY(store.setPluginSettings("hx.x", {{"token", "abc"}}));
    QVERIFY(store.setPluginEnabled("hx.x", false));
    QCOMPARE(store.pluginSettings("hx.x").value("token").toString(), QStringLiteral("abc"));
    QVERIFY(!store.pluginEnabled("hx.x"));
}

void TstStore::reopenKeepsData()
{
    QTemporaryDir dir;
    {
        Store store;
        QVERIFY(store.open(dir.filePath("s.sqlite")));
        QVERIFY(store.saveTask(sampleRecord()));
    }
    Store again;
    QVERIFY(again.open(dir.filePath("s.sqlite")));
    QCOMPARE(again.schemaVersion(), Store::kSchemaVersion);
    QCOMPARE(again.loadTasks().size(), 1);
}

QTEST_GUILESS_MAIN(TstStore)
#include "tst_store.moc"
