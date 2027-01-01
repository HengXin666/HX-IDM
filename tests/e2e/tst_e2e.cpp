// End to end: the real core TaskManager with real engines against local servers and a local swarm, and the app's
// AppRuntime (wiring) for the plugin resolver and REST paths. No fakes of our own types.
#include "../bt/Swarm.h"
#include "../http/RangeServer.h"
#include "../plugin/testhttpserver.h"

#include <AppSettings.h>
#include <apiclient.h>
#include <bt.h>
#include <core/core.h>
#include <http.h>
#include <wiring.h>

#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;

namespace {

QByteArray randomBytes(qsizetype n)
{
    QByteArray b(n, Qt::Uninitialized);
    QRandomGenerator gen(42);
    for (qsizetype i = 0; i < n; i += 4) {
        const quint32 v = gen.generate();
        memcpy(b.data() + i, &v, qMin<qsizetype>(4, n - i));
    }
    return b;
}

QByteArray sha256(const QByteArray &b) { return QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex(); }

QByteArray fileSha256(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(&f);
    return h.result().toHex();
}

std::unique_ptr<core::TaskManagerImpl> makeCore(const QString &dataDir)
{
    return core::makeTaskManagerImpl({.dataDir = dataDir, .pollInterval = std::chrono::milliseconds(50)});
}

TaskState stateOf(const TaskManager &tm, TaskId id) { return tm.task(id) ? tm.task(id)->state : TaskState::Failed; }
QString errorOf(const TaskManager &tm, TaskId id) { return tm.task(id) ? tm.task(id)->error.message : QStringLiteral("gone"); }

// An AppSettings file for AppRuntime: downloads into dir, bt off the network, API as asked.
std::unique_ptr<app::AppSettings> appSettings(const QTemporaryDir &dir, quint16 apiPort = 0)
{
    auto s = std::make_unique<app::AppSettings>(dir.filePath(QStringLiteral("settings.ini")), nullptr);
    s->setValue(QStringLiteral("download/dir"), dir.filePath(QStringLiteral("dl")));
    s->setValue(QStringLiteral("bt/port"), 0);
    s->setValue(QStringLiteral("bt/dht"), false);
    s->setValue(QStringLiteral("api/enabled"), apiPort != 0);
    s->setValue(QStringLiteral("api/port"), apiPort);
    s->setValue(QStringLiteral("api/token"), QStringLiteral("e2e-token"));
    return s;
}

quint16 freePort()
{
    QTcpServer probe;
    probe.listen(QHostAddress::LocalHost, 0);
    return probe.serverPort();
}

} // namespace

class TestE2e : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void httpSegmentsPauseRestartResume();
    void btMagnetUntickWhileDownloadingThenSeeding();
    void jsResolverPluginToHttp();
    void restAddDownloadsThroughCore();
    void duplicatePluginKeepsEnabledFlag();
};

void TestE2e::httpSegmentsPauseRestartResume()
{
    QTemporaryDir dir;
    const QByteArray body = randomBytes(6 * 1024 * 1024 + 321);
    RangeServer server(body);
    server.rateFor = [](qint64) { return qint64(600 * 1024); };   // per connection: slow enough to pause mid-way
    const QString dataDir = dir.filePath(QStringLiteral("data"));
    const QString saveDir = dir.filePath(QStringLiteral("dl"));

    TaskId id;
    {
        auto tm = makeCore(dataDir);
        auto engine = http::makeEngine();
        tm->registry().addEngine(engine.get());
        TaskSpec spec;
        spec.source = server.url();
        spec.saveDir = saveDir;
        spec.fileName = QStringLiteral("big.bin");
        spec.options = {{QStringLiteral("maxConnections"), 4}};
        id = tm->add(spec);
        QTRY_VERIFY_WITH_TIMEOUT(tm->task(id)->progress.segments.size() >= 4, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(tm->task(id)->progress.done > body.size() / 5, 8000);
        tm->pause(id);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(*tm, id), TaskState::Paused, 3000);
    }   // app exit: core saves the resume blob; engine outlives the jobs
    const qint64 sentBeforeRestart = server.bodyBytesSent();
    const qsizetype requestsBeforeRestart = server.requests.size();
    QVERIFY(sentBeforeRestart < body.size());

    server.rateFor = {};
    auto tm = makeCore(dataDir);
    auto engine = http::makeEngine();
    tm->registry().addEngine(engine.get());
    QVERIFY(tm->task(id));
    QCOMPARE(stateOf(*tm, id), TaskState::Paused);
    tm->start(id);
    QTRY_VERIFY_WITH_TIMEOUT(stateOf(*tm, id) == TaskState::Completed || stateOf(*tm, id) == TaskState::Failed, 15000);
    QVERIFY2(stateOf(*tm, id) == TaskState::Completed, qPrintable(errorOf(*tm, id)));
    QCOMPARE(fileSha256(QDir(saveDir).filePath(QStringLiteral("big.bin"))), sha256(body));
    bool resumedMidFile = false;
    for (qsizetype i = requestsBeforeRestart; i < server.requests.size(); ++i)
        resumedMidFile |= server.requests[i].begin > 0;
    QVERIFY(resumedMidFile);
    QVERIFY2(server.bodyBytesSent() - sentBeforeRestart < body.size(), "resume re-downloaded the whole file");
}

void TestE2e::btMagnetUntickWhileDownloadingThenSeeding()
{
    QTemporaryDir dir;
    const QList<PayloadFile> files = {{QStringLiteral("pack/a.bin"), 300 * 1024},
                                      {QStringLiteral("pack/sub/b.bin"), 200 * 1024 + 7},
                                      {QStringLiteral("pack/c.txt"), 5000}};
    Swarm swarm(dir.path(), QStringLiteral("pack"), files);
    swarm.seed();
    auto tm = makeCore(dir.filePath(QStringLiteral("data")));
    auto engine = bt::makeEngine(dir.filePath(QStringLiteral("bt")), localEngineSettings());
    tm->registry().addEngine(engine.get());
    int completed = 0;
    connect(tm.get(), &TaskManager::event, this,
            [&completed](const TaskEvent &e) { completed += e.kind == TaskEvent::Kind::Completed; });

    TaskSpec spec;
    spec.source = swarm.magnet();
    spec.saveDir = dir.filePath(QStringLiteral("dl"));   // default seedRatio 1.0: keeps seeding after the payload
    spec.options = {{QStringLiteral("downloadLimit"), 48 * 1024}};   // slow enough to untick a file mid-way
    const TaskId id = tm->add(spec);
    // no selection step: the file list arrives with the metadata and every file starts downloading
    QTRY_VERIFY_WITH_TIMEOUT(tm->task(id)->files.size() == 3 || stateOf(*tm, id) == TaskState::Failed, 15000);
    QVERIFY2(stateOf(*tm, id) != TaskState::Failed, qPrintable(errorOf(*tm, id)));
    QVERIFY(stateOf(*tm, id) != TaskState::Selecting);
    qint32 skipped = -1;
    for (const auto &f : tm->task(id)->files) {
        QVERIFY(f.wanted);
        if (f.path.endsWith(QLatin1String("b.bin")))
            skipped = f.index;
    }
    QVERIFY(skipped >= 0);
    tm->setFileWanted(id, skipped, false);   // the files tab's checkbox, while downloading
    const auto wantedNow = [&] {
        for (const auto &f : tm->task(id)->files)
            if (f.index == skipped)
                return f.wanted;
        return true;
    };
    QVERIFY(!wantedNow());
    QTRY_VERIFY_WITH_TIMEOUT(stateOf(*tm, id) == TaskState::Seeding || stateOf(*tm, id) == TaskState::Failed, 20000);
    QVERIFY2(stateOf(*tm, id) == TaskState::Seeding, qPrintable(errorOf(*tm, id)));
    QTest::qWait(300);
    QCOMPARE(stateOf(*tm, id), TaskState::Seeding);   // finished() then Seeding: the job stays alive
    QCOMPARE(completed, 1);
    const QDir out(spec.saveDir);
    QVERIFY(sameBytes(out.filePath(files[0].path), swarm.bytes(files[0].path)));
    QVERIFY(sameBytes(out.filePath(files[2].path), swarm.bytes(files[2].path)));
    QVERIFY(!sameBytes(out.filePath(files[1].path), swarm.bytes(files[1].path)));   // unticked: never completed
    QVERIFY(!wantedNow());
    tm.reset();
}

void TestE2e::jsResolverPluginToHttp()
{
    QTemporaryDir dir;
    const QByteArray body = randomBytes(900 * 1024);
    RangeServer files(body);
    TestHttpServer pages;
    const QString video = files.url(QStringLiteral("/media/clip.mp4"));
    pages.route("/watch", TestRoute{200, "text/html; charset=utf-8",
                                    "<html><head><title>Clip</title></head><body><video src=\"" + video.toUtf8()
                                        + "\"></video></body></html>", {}});
    auto settings = appSettings(dir);
    auto rt = app::AppRuntime::create({.dataDir = dir.filePath(QStringLiteral("data")),
                                       .pluginDirs = {QStringLiteral(HXIDM_BUILT_PLUGINS)}}, settings.get());
    TaskManager &tm = rt->tasks();
    TaskSpec spec;
    spec.source = pages.url(QStringLiteral("/watch"));   // a page, not a file: the sniffer finds the <video>
    const TaskId id = tm.add(spec);
    QTRY_VERIFY_WITH_TIMEOUT(stateOf(tm, id) == TaskState::Completed || stateOf(tm, id) == TaskState::Failed, 20000);
    QVERIFY2(stateOf(tm, id) == TaskState::Completed, qPrintable(errorOf(tm, id)));
    const auto snap = *tm.task(id);
    QCOMPARE(snap.spec.source, video);
    QCOMPARE(snap.engine, QStringLiteral("http"));
    // The resolver's title names the file, so the list shows the name on disk
    QCOMPARE(snap.displayName, QStringLiteral("Clip - clip.mp4"));
    QCOMPARE(snap.spec.fileName, snap.displayName);
    QCOMPARE(fileSha256(QDir(dir.filePath(QStringLiteral("dl"))).filePath(snap.displayName)), sha256(body));
}

void TestE2e::restAddDownloadsThroughCore()
{
    QTemporaryDir dir;
    const QByteArray body = randomBytes(2 * 1024 * 1024 + 5);
    RangeServer server(body);
    const quint16 port = freePort();
    auto settings = appSettings(dir, port);
    auto rt = app::AppRuntime::create({.dataDir = dir.filePath(QStringLiteral("data")),
                                       .pluginDirs = {dir.filePath(QStringLiteral("no-plugins"))}}, settings.get());
    QCOMPARE(rt->apiPort(), port);
    api::ApiClient client(QUrl(QStringLiteral("http://127.0.0.1:%1").arg(port)), QStringLiteral("e2e-token"));
    QCOMPARE(api::ApiClient(client.baseUrl(), QStringLiteral("wrong")).get(QStringLiteral("/api/v1/tasks")).status, 401);
    const auto reply = client.post(QStringLiteral("/api/v1/tasks"),
                                   {{QStringLiteral("url"), server.url()}, {QStringLiteral("fileName"), QStringLiteral("rest.bin")}});
    QVERIFY2(reply.status == 201, reply.body.constData());
    QTRY_COMPARE_WITH_TIMEOUT(rt->tasks().tasks().size(), 1, 3000);
    const TaskId id = rt->tasks().tasks().first().id;
    QTRY_VERIFY_WITH_TIMEOUT(stateOf(rt->tasks(), id) == TaskState::Completed || stateOf(rt->tasks(), id) == TaskState::Failed, 15000);
    QVERIFY2(stateOf(rt->tasks(), id) == TaskState::Completed, qPrintable(errorOf(rt->tasks(), id)));
    const auto snap = *rt->tasks().task(id);
    QCOMPARE(snap.spec.saveDir, dir.filePath(QStringLiteral("dl")));   // filled from the settings page default
    QCOMPARE(snap.spec.options.value(QStringLiteral("maxConnections")).toInt(), 16);   // the settings default (#24)
    QCOMPARE(fileSha256(QDir(snap.spec.saveDir).filePath(QStringLiteral("rest.bin"))), sha256(body));
    settings->setValue(QStringLiteral("api/enabled"), false);   // the settings page turns the server off live
    QCOMPARE(rt->apiPort(), quint16(0));
}

// The AppImage bundles the plugins and a user keeps a copy of one in <AppData>/plugins: the bundled copy is a
// duplicate that never runs, and must not write enabled=false over the one that does (#28)
void TestE2e::duplicatePluginKeepsEnabledFlag()
{
    QTemporaryDir dir;
    const QString user = dir.filePath(QStringLiteral("user-plugins/qq-flash-transfer"));
    QVERIFY(QDir().mkpath(user));
    for (const char *f : {"manifest.json", "main.js"})
        QVERIFY(QFile::copy(QStringLiteral(HXIDM_BUILT_PLUGINS "/qq-flash-transfer/") + QLatin1String(f),
                            user + QLatin1Char('/') + QLatin1String(f)));
    auto settings = appSettings(dir);
    auto rt = app::AppRuntime::create({.dataDir = dir.filePath(QStringLiteral("data")),
                                       .pluginDirs = {dir.filePath(QStringLiteral("user-plugins")),
                                                      QStringLiteral(HXIDM_BUILT_PLUGINS)}}, settings.get());
    const app::AppPluginHost host = rt->pluginHost();
    int copies = 0;
    for (const auto &p : host.plugins) {
        if (p.id == QLatin1String("hx.qq-flash-transfer"))
            ++copies;
    }
    QCOMPARE(copies, 1);   // the 插件 page lists the copy that runs, with its folder and no error
    const QVariantMap qq = host.details.value(QStringLiteral("hx.qq-flash-transfer"));
    QCOMPARE(qq.value(QStringLiteral("path")).toString(), user);
    QCOMPARE(qq.value(QStringLiteral("error")).toString(), QString());
    QCOMPARE(settings->value(QStringLiteral("plugins/hx.qq-flash-transfer/enabled")).toBool(), true);
    QCOMPARE(settings->value(QStringLiteral("plugins/hx.generic-media-sniffer/enabled")).toBool(), true);
}

QTEST_MAIN(TestE2e)
#include "tst_e2e.moc"
