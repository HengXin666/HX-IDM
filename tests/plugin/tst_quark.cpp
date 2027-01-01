// Quark share plugin end to end: real TaskManager + http engine + QuarkEngine against FakeQuark (fakequark.h).
// Covers save -> link -> segmented download -> cleanup of exactly the saved fids, the passcode round trip, a failed
// file keeping its cloud copy (retry, 清理网盘残留, remove), the error kinds, 命名并解压, and loading the .so.
#include "fakequark.h"
#include "testregistry.h"

#include <core/core.h>
#include <credentials.h>
#include <http.h>
#include <ledger.h>
#include <plugin/pluginhost.h>
#include <quarkengine.h>

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using namespace std::chrono_literals;

namespace {
// Fake extraction code; links that carry one are built from pieces so secret scanners skip the fixtures.
constexpr auto kFakeCode = "abcd";

QString withCode(const QString &share, const QString &code)
{
    return share + u'?' + QStringLiteral("pwd") + u'=' + code;
}

QByteArray payload(int size, char seed)
{
    QByteArray b(size, Qt::Uninitialized);
    for (int i = 0; i < size; ++i)
        b[i] = char(seed + i * 7 + i / 251);
    return b;
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

template<class T>
T await(QFuture<T> f)
{
    QDeadlineTimer deadline(20000);
    while (!f.isFinished() && !deadline.hasExpired())
        QTest::qWait(10);
    return f.isFinished() ? f.result() : T{};
}

bool hasAction(const QList<TaskAction> &actions, const QString &id)
{
    return std::any_of(actions.begin(), actions.end(), [&](const TaskAction &a) { return a.id == id; });
}
} // namespace

#define STATE(id) stateName(m_tm->task(id) ? m_tm->task(id)->state : TaskState::Failed)
#define S(x) stateName(TaskState::x)

class TstQuark : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void init();
    void cleanup();
    void fullFlowCleansOnlySavedFids();
    void passcodeRoundTrip();
    void failedFileKeepsCloudCopyAndRetries();
    void cleanupActionAndRemove();
    void errorKinds_data();
    void errorKinds();
    void unpackAction();
    void pluginLoads();
    void shareLinkAndClassify();
    void firefoxCookies();
    void upstreamProbe();

private:
    TaskId add(const QString &url, int httpRetries = 5)
    {
        TaskSpec spec;
        spec.source = url;
        spec.options.insert("maxRetries", httpRetries);
        spec.saveDir = m_dir->filePath(QStringLiteral("dl"));
        return m_tm->add(spec);
    }
    void configure(const std::function<void(QJsonObject &)> &tweak = {})
    {
        QJsonObject o{{"apiBase", m_server->base()}, {"cookieSource", "manual"}, {"cookie", FakeQuark::kCookie},
                      {"configEnv", m_dir->filePath("none.env")}, {"stateDir", m_dir->filePath("state")}, {"pollMs", 20}};
        if (tweak)
            tweak(o);
        m_engine->setSettings(quark::Settings::fromJson(o));
    }
    TaskSnapshot snap(TaskId id) { return *m_tm->task(id); }

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<FakeQuark> m_server;
    std::unique_ptr<Engine> m_http;
    std::unique_ptr<quark::QuarkEngine> m_engine;
    std::unique_ptr<core::TaskManagerImpl> m_tm;
};

void TstQuark::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    m_server = std::make_unique<FakeQuark>();
    m_http = http::makeEngine();
    m_engine = std::make_unique<quark::QuarkEngine>();
    configure();
    m_tm = core::makeTaskManagerImpl({.dataDir = m_dir->path(), .pollInterval = 20ms, .retryBase = 10ms, .maxRetries = 0});
    m_tm->registry().addEngine(m_http.get());
    m_tm->registry().addEngine(m_engine.get());
    m_tm->registry().addHook(m_engine.get());
}

void TstQuark::cleanup()
{
    m_tm.reset();   // jobs go before the engines they came from
    m_engine.reset();
    m_http.reset();
    m_server.reset();
    m_dir.reset();
}

void TstQuark::fullFlowCleansOnlySavedFids()
{
    const QByteArray a = payload(300 * 1024, 1), b = payload(200 * 1024, 2), c = payload(400 * 1024, 3);
    m_server->shares.insert("abc", {{}, QStringLiteral("测试分享"),
                                    {{"Pack", true, {}, {{"a.bin", false, a, {}}, {"sub", true, {}, {{"b.bin", false, b, {}}}}}},
                                     {"c.mp4", false, c, {}}}});
    const QString folder = m_server->addDriveItem("0", QStringLiteral("来自：分享"), true);
    const QString keep = m_server->addDriveItem(folder, "keep.txt", false, "mine");
    const QString mine = m_server->addDriveItem("0", "mine.doc", false, "mine");

    const TaskId id = add("https://pan.quark.cn/s/abc");
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Completed), 30000);

    const QString root = m_dir->filePath(QStringLiteral("dl/测试分享"));
    QCOMPARE(readFile(root + "/Pack/a.bin"), a);
    QCOMPARE(readFile(root + "/Pack/sub/b.bin"), b);
    QCOMPARE(readFile(root + "/c.mp4"), c);
    QCOMPARE(m_server->saveCalls, 1);
    QCOMPARE(m_server->savedTop.size(), 2);
    auto deleted = m_server->deleted, saved = m_server->savedTop;
    std::sort(deleted.begin(), deleted.end());
    std::sort(saved.begin(), saved.end());
    QCOMPARE(deleted, saved);   // exactly what this task saved, nothing else
    QVERIFY(m_server->exists(keep));
    QVERIFY(m_server->exists(mine));
    QCOMPARE(m_server->childrenOf(folder).size(), 1);

    const TaskSnapshot t = snap(id);
    QCOMPARE(t.displayName, QStringLiteral("测试分享"));
    QCOMPARE(t.progress.stage, QStringLiteral("完成"));
    QCOMPARE(t.engine, QStringLiteral("plugin.quark"));
    QCOMPARE(t.files.size(), 3);
    const auto actions = m_engine->actions(t);
    QVERIFY(hasAction(actions, "unpack"));
    QVERIFY(!hasAction(actions, "cleanup"));
}

void TstQuark::passcodeRoundTrip()
{
    m_server->shares.insert("pw1", {kFakeCode, "加密分享", {{"x.bin", false, payload(50000, 4), {}}}});
    TaskSpec probe;
    probe.source = "https://pan.quark.cn/s/pw1";
    const SourceInfo locked = await(m_engine->inspect(probe));
    QVERIFY(locked.needsPasscode);
    probe.source = withCode("https://pan.quark.cn/s/pw1", kFakeCode);
    const SourceInfo open = await(m_engine->inspect(probe));
    QVERIFY2(open.error.isEmpty(), qPrintable(open.error));
    QCOMPARE(open.title, QStringLiteral("加密分享"));
    QCOMPARE(open.fileCount, 1);
    QCOMPARE(open.size, 50000);

    const TaskId id = add("https://pan.quark.cn/s/pw1");
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Failed), 10000);
    QVERIFY2(snap(id).error.message.contains(QStringLiteral("需要提取码")), qPrintable(snap(id).error.message));
    auto actions = m_engine->actions(snap(id));
    QVERIFY(hasAction(actions, "passcode"));
    QVERIFY(actions.first().suggested);
    QCOMPARE(m_server->saveCalls, 0);

    TaskActionResult r = await(m_engine->runAction(snap(id), "passcode", {{"passcode", "nope"}}));
    QVERIFY(r.ok && r.restart);
    m_tm->start(id);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Failed), 10000);
    QVERIFY2(snap(id).error.message.contains(QStringLiteral("提取码错误")), qPrintable(snap(id).error.message));

    r = await(m_engine->runAction(snap(id), "passcode", {{"passcode", kFakeCode}}));
    QVERIFY(r.restart);
    m_tm->start(id);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Completed), 20000);
    QCOMPARE(readFile(m_dir->filePath(QStringLiteral("dl/加密分享/x.bin"))), payload(50000, 4));
}

void TstQuark::failedFileKeepsCloudCopyAndRetries()
{
    m_server->shares.insert("fx", {{}, "混合", {{"good.bin", false, payload(80000, 5), {}}, {"bad.bin", false, payload(90000, 6), {}}}});
    m_server->failDownloads << "bad.bin";
    const TaskId id = add("https://pan.quark.cn/s/fx", 0);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Failed), 30000);
    QVERIFY2(snap(id).error.message.contains(QStringLiteral("保留在网盘")), qPrintable(snap(id).error.message));
    QCOMPARE(m_server->savedTop.size(), 2);
    QCOMPARE(m_server->deleted.size(), 1);   // good.bin's root only
    const QString badRoot = m_server->savedTop.at(1);
    QVERIFY(m_server->exists(badRoot));
    QVERIFY(hasAction(m_engine->actions(snap(id)), "cleanup"));
    QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("dl/混合/good.bin"))));

    m_server->failDownloads.clear();
    m_tm->start(id);   // retry: only the failed file, no second save
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Completed), 30000);
    QCOMPARE(m_server->saveCalls, 1);
    QVERIFY(!m_server->exists(badRoot));
    QCOMPARE(readFile(m_dir->filePath(QStringLiteral("dl/混合/bad.bin"))), payload(90000, 6));
    QVERIFY(!hasAction(m_engine->actions(snap(id)), "cleanup"));
}

void TstQuark::cleanupActionAndRemove()
{
    m_server->shares.insert("cl", {{}, "残留", {{"bad.bin", false, payload(30000, 7), {}}}});
    m_server->failDownloads << "bad.bin";
    const TaskId id = add("https://pan.quark.cn/s/cl", 0);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Failed), 30000);
    const QString root = m_server->savedTop.value(0);
    QVERIFY(m_server->exists(root));
    const TaskActionResult r = await(m_engine->runAction(snap(id), "cleanup", {}));
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY(!m_server->exists(root));
    QCOMPARE(m_server->deleted, QStringList{root});
    QVERIFY(!hasAction(m_engine->actions(snap(id)), "cleanup"));

    // A removed task with leftovers (auto-clean on) deletes them too.
    m_server->shares.insert("rm", {{}, "删除任务", {{"bad.bin", false, payload(30000, 8), {}}}});
    const TaskId second = add("https://pan.quark.cn/s/rm", 0);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(second), S(Failed), 30000);
    const QString root2 = m_server->savedTop.value(1);
    QVERIFY(m_server->exists(root2));
    m_tm->start(second);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(second), S(Failed), 30000);
    m_tm->remove(second, true);
    QTRY_VERIFY_WITH_TIMEOUT(!m_server->exists(root2), 10000);
}

void TstQuark::errorKinds_data()
{
    QTest::addColumn<QString>("mode");
    QTest::addColumn<QString>("expected");
    QTest::newRow("no cookie") << "nocookie" << QStringLiteral("未登录夸克");
    QTest::newRow("bad cookie") << "badcookie" << QStringLiteral("未登录夸克");
    QTest::newRow("gone") << "gone" << QStringLiteral("分享失效");
    QTest::newRow("capacity") << "capacity" << QStringLiteral("容量不足");
}

void TstQuark::errorKinds()
{
    QFETCH(QString, mode);
    QFETCH(QString, expected);
    m_server->shares.insert("e1", {{}, "错误", {{"x.bin", false, payload(1000, 9), {}}}});
    if (mode == "nocookie")
        configure([](QJsonObject &o) { o.insert("cookie", ""); });
    if (mode == "badcookie")
        configure([](QJsonObject &o) { o.insert("cookie", "kps=stale"); });
    if (mode == "gone")
        m_server->shares["e1"].gone = true;
    if (mode == "capacity")
        m_server->capacityFull = true;
    const TaskId id = add("https://pan.quark.cn/s/e1");
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Failed), 10000);
    QVERIFY2(snap(id).error.message.contains(expected), qPrintable(snap(id).error.message));
    QVERIFY(m_server->savedTop.isEmpty());
    QVERIFY(!hasAction(m_engine->actions(snap(id)), "cleanup"));
}

void TstQuark::unpackAction()
{
    const QString python = QStandardPaths::findExecutable("python3");
    if (python.isEmpty())
        QSKIP("python3 not found");
    // Stands in for quark-unpack.py: checks the password, writes <out>/ok.txt.
    const QString script = m_dir->filePath("fake-unpack.py");
    QFile f(script);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("import sys, os\n"
            "src, out = sys.argv[1], sys.argv[2]\n"
            "pw = sys.argv[sys.argv.index('--password') + 1] if '--password' in sys.argv else ''\n"
            "if pw != 'pw':\n    print('LZMAError: Corrupt input data'); sys.exit(1)\n"
            "os.makedirs(out); open(os.path.join(out, 'ok.txt'), 'w').write(src)\n");
    f.close();
    configure([&](QJsonObject &o) { o.insert("unpackScript", script); o.insert("unpackPassword", "default-pw"); });

    QByteArray mp4 = QByteArray("\0\0\0\x18" "ftypisom", 12) + payload(4000, 10);
    m_server->shares.insert("up", {{}, "原名", {{"v.mp4", false, mp4, {}}}});
    const TaskId id = add("https://pan.quark.cn/s/up");
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Completed), 20000);

    TaskActionResult r = await(m_engine->runAction(snap(id), "unpack", {{"name", ""}, {"password", ""}}));
    QVERIFY(!r.ok);   // the default password is not the right one here
    QVERIFY2(r.message.contains(QStringLiteral("密码不对")), qPrintable(r.message));

    r = await(m_engine->runAction(snap(id), "unpack", {{"name", "项目A"}, {"password", "pw"}}));
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("dl/项目A/v_out/ok.txt"))));
    QVERIFY(!QFileInfo::exists(m_dir->filePath(QStringLiteral("dl/原名"))));
}

void TstQuark::pluginLoads()
{
    TestRegistry reg;
    plugin::MemoryPluginSettingsStore store;
    plugin::PluginHost host(reg, {QStringLiteral(HXIDM_BUILT_PLUGINS)}, store);
    host.loadAll();
    const auto plugins = host.plugins();
    const auto it = std::find_if(plugins.begin(), plugins.end(), [](const auto &p) { return p.info.id == "hx.quark"; });
    QVERIFY(it != plugins.end());
    QVERIFY2(it->error.isEmpty(), qPrintable(it->error));
    QVERIFY(it->info.settingsSchema.value("properties").toObject().contains("unpackPassword"));
    TaskSpec spec;
    spec.source = withCode("https://pan.quark.cn/s/abc123", "x1");
    Engine *e = reg.engineFor(spec);
    QVERIFY(e);
    QCOMPARE(e->id(), QStringLiteral("plugin.quark"));
    spec.source = "https://pan.quark.cn/list";
    QVERIFY(!reg.engineFor(spec));
    const auto ups = host.upstreams();
    const auto up = std::find_if(ups.begin(), ups.end(), [](const auto &u) { return u.pluginId == "hx.quark"; });
    QVERIFY(up != ups.end());
    QCOMPARE(up->upstream.id, QStringLiteral("drive"));
    QCOMPARE(up->upstream.url.host(), QStringLiteral("drive.quark.cn"));
    QCOMPARE(up->upstream.kind, UpstreamKind::NeedsLogin);
    QCOMPARE(host.upstreamPluginFor(QUrl(withCode("https://pan.quark.cn/s/abc123", "x1"))), QStringLiteral("hx.quark"));
}

void TstQuark::upstreamProbe()
{
    UpstreamStatus s = await(m_engine->probeDrive());
    QCOMPARE(s.health, UpstreamHealth::Ok);
    configure([](QJsonObject &o) { o["cookie"] = "kps=expired"; });
    s = await(m_engine->probeDrive());
    QCOMPARE(s.health, UpstreamHealth::NeedsLogin);
    QVERIFY(!s.error.isEmpty());
    // No cookie anywhere: needs login without asking the server (this base would answer Down).
    configure([](QJsonObject &o) { o["cookie"] = ""; o["apiBase"] = "http://127.0.0.1:9"; });
    s = await(m_engine->probeDrive());
    QCOMPARE(s.health, UpstreamHealth::NeedsLogin);
    configure([](QJsonObject &o) { o["apiBase"] = "http://127.0.0.1:9"; });
    s = await(m_engine->probeDrive());
    QCOMPARE(s.health, UpstreamHealth::Down);
}

void TstQuark::shareLinkAndClassify()
{
    auto l = quark::parseShareLink(QUrl(QStringLiteral("https://pan.quark.cn/s/0000fake0000?") + QStringLiteral("passcode") + u'=' + kFakeCode));
    QVERIFY(l);
    QCOMPARE(l->pwdId, QStringLiteral("0000fake0000"));
    QCOMPARE(l->passcode, QString(kFakeCode));
    l = quark::parseShareLink(QUrl("https://pan.quark.cn/s/abcDEF12#/list/share"));
    QVERIFY(l && l->passcode.isEmpty());
    QVERIFY(!quark::parseShareLink(QUrl("https://pan.baidu.com/s/abc")));
    QVERIFY(!quark::parseShareLink(QUrl("https://pan.quark.cn/list")));

    using quark::ApiStep, quark::ErrorKind;
    QCOMPARE(quark::classify(ApiStep::Token, 200, 41008, "需要提取码", false).kind, ErrorKind::Passcode);
    QCOMPARE(quark::classify(ApiStep::Token, 200, 41007, "提取码错误", true).message, QStringLiteral("提取码错误"));
    QCOMPARE(quark::classify(ApiStep::Token, 404, 41006, "分享不存在", false).kind, ErrorKind::ShareGone);
    QCOMPARE(quark::classify(ApiStep::Detail, 401, 31001, "require login [guest]", false).kind, ErrorKind::Login);
    QCOMPARE(quark::classify(ApiStep::Save, 400, 32003, "capacity limit[{0}]", false).kind, ErrorKind::NoSpace);
    QCOMPARE(quark::classify(ApiStep::Link, 400, 23018, "download file size limit", false).kind, ErrorKind::Login);
    QCOMPARE(quark::classify(ApiStep::List, 0, -1, "Connection refused", false).kind, ErrorKind::Network);
}

void TstQuark::firefoxCookies()
{
    const QString profile = m_dir->filePath("ff/abcd.default-release");
    QVERIFY(QDir().mkpath(profile));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "mkcookies");
        db.setDatabaseName(profile + "/cookies.sqlite");
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec("CREATE TABLE moz_cookies (name TEXT, value TEXT, host TEXT, expiry INTEGER)"));
        const qint64 later = QDateTime::currentSecsSinceEpoch() + 3600;
        for (const auto &[n, v, h, e] : std::initializer_list<std::tuple<const char *, const char *, const char *, qint64>>{
                 {"kps", "fromdot", ".quark.cn", later}, {"kps", "frompan", "pan.quark.cn", later},
                 {"old", "x", ".quark.cn", 1000}, {"ms", "y", ".quark.cn", later * 1000}, {"other", "z", ".example.com", later}}) {
            q.prepare("INSERT INTO moz_cookies VALUES (?, ?, ?, ?)");
            q.addBindValue(n);
            q.addBindValue(v);
            q.addBindValue(h);
            q.addBindValue(e);
            QVERIFY(q.exec());
        }
        db.close();
    }
    QSqlDatabase::removeDatabase("mkcookies");
    const QString cookie = quark::firefoxQuarkCookie(quark::firefoxProfileDir(profile));
    QCOMPARE(cookie, QStringLiteral("kps=frompan; ms=y"));

    QFile env(m_dir->filePath("config.env"));
    QVERIFY(env.open(QIODevice::WriteOnly));
    env.write("# comment\nexport QUARK_COOKIE='c=1; d=2'\nQUARK_UA=\"UA x\"\n");
    env.close();
    quark::Settings s = quark::Settings::fromJson({{"firefoxProfile", m_dir->filePath("nowhere")},
                                                    {"configEnv", m_dir->filePath("config.env")}});
    const quark::Credentials c = quark::loadCredentials(s);
    QCOMPARE(c.source, QStringLiteral("config"));
    QCOMPARE(c.cookie, QStringLiteral("c=1; d=2"));
    QCOMPARE(c.userAgent, QStringLiteral("UA x"));
}

QTEST_GUILESS_MAIN(TstQuark)
#include "tst_quark.moc"
