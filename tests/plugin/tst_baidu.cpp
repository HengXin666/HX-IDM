// 百度网盘 share plugin end to end: real TaskManager + http engine + BaiduEngine against FakeBaidu (fakebaidu.h).
// Covers the no-save path (subfolders, 提取码, UA pan.baidu.com, several Range connections), the fallback to saving
// only what is missing, the save path (temporary folder, dlink by xpan or by the web file API, cleanup of exactly that
// folder), a failed file keeping the folder (retry without a second save, 清理网盘残留, remove), the passcode round
// trip, error kinds in Chinese, the Firefox cookie (only BDUSS / STOKEN..., pan.baidu.com's STOKEN), the upstream
// probe and loading the .so.
#include "fakebaidu.h"
#include "testregistry.h"

#include <baiduengine.h>
#include <core/core.h>
#include <http.h>
#include <ledger.h>
#include <plugin/pluginhost.h>

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using namespace std::chrono_literals;

namespace {
constexpr auto kFakeCode = "wxyz";   // fake extraction code

QString withCode(const QString &share, const QString &code)
{
    return share + u'?' + QStringLiteral("pwd") + u'=' + code;
}

QByteArray payload(int size, char seed)
{
    QByteArray b(size, Qt::Uninitialized);
    for (int i = 0; i < size; ++i)
        b[i] = char(seed + i * 13 + i / 509);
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

class TstBaidu : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void init();
    void cleanup();
    void shareLinkAndClassify();
    void directNoSave();
    void directManyConnections();
    void directFallsBackToSave();
    void saveFlowCleansOnlyItsFolder();
    void webFileApiDlink();
    void failedFileKeepsFolderAndRetries();
    void cleanupActionAndRemove();
    void passcodeRoundTrip();
    void errorKinds_data();
    void errorKinds();
    void firefoxCookies();
    void upstreamProbe();
    void pluginLoads();

private:
    TaskId add(const QString &url, int httpRetries = 5, int connections = 0)
    {
        TaskSpec spec;
        spec.source = url;
        spec.options.insert("maxRetries", httpRetries);
        if (connections > 0)
            spec.options.insert("maxConnections", connections);
        spec.saveDir = m_dir->filePath(QStringLiteral("dl"));
        return m_tm->add(spec);
    }
    void configure(const std::function<void(QJsonObject &)> &tweak = {})
    {
        QJsonObject o{{"apiBase", m_server->base()}, {"cookieSource", "manual"},
                      {"cookie", QString::fromLatin1(FakeBaidu::kCookie) + "; unrelated=1"},
                      {"stateDir", m_dir->filePath("state")}, {"pollMs", 20}};
        if (tweak)
            tweak(o);
        m_engine->setSettings(baidu::Settings::fromJson(o));
    }
    void saving(const std::function<void(QJsonObject &)> &tweak = {})
    {
        configure([&](QJsonObject &o) {
            o.insert("directLink", false);
            if (tweak)
                tweak(o);
        });
    }
    quark::Ledger ledger(TaskId id)
    {
        return quark::Ledger::load(quark::Ledger::pathFor(m_engine->settings().ledgerDir(), id.value, snap(id).spec.source));
    }
    TaskSnapshot snap(TaskId id) { return *m_tm->task(id); }
    QStringList tempFolders() const { return m_server->childrenOf(QStringLiteral("/HX-IDM 临时")); }

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<FakeBaidu> m_server;
    std::unique_ptr<Engine> m_http;
    std::unique_ptr<baidu::BaiduEngine> m_engine;
    std::unique_ptr<core::TaskManagerImpl> m_tm;
};

void TstBaidu::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    m_server = std::make_unique<FakeBaidu>();
    m_http = http::makeEngine();
    m_engine = std::make_unique<baidu::BaiduEngine>();
    configure();
    m_tm = core::makeTaskManagerImpl({.dataDir = m_dir->path(), .pollInterval = 20ms, .retryBase = 10ms, .maxRetries = 0});
    m_tm->registry().addEngine(m_http.get());
    m_tm->registry().addEngine(m_engine.get());
    m_tm->registry().addHook(m_engine.get());
}

void TstBaidu::cleanup()
{
    m_tm.reset();
    m_engine.reset();
    m_http.reset();
    m_server.reset();
    m_dir.reset();
}

void TstBaidu::shareLinkAndClassify()
{
    auto l = baidu::parseShareLink(QUrl(withCode("https://pan.baidu.com/s/1AbC-d_9", kFakeCode)));
    QVERIFY(l);
    QCOMPARE(l->surl, QStringLiteral("AbC-d_9"));
    QCOMPARE(l->shortUrl(), QStringLiteral("1AbC-d_9"));
    QCOMPARE(l->passcode, QString::fromLatin1(kFakeCode));
    l = baidu::parseShareLink(QUrl("https://pan.baidu.com/share/init?surl=AbC-d_9"));
    QVERIFY(l);
    QCOMPARE(l->surl, QStringLiteral("AbC-d_9"));
    QVERIFY(l->passcode.isEmpty());
    QVERIFY(baidu::parseShareLink(QUrl("https://yun.baidu.com/s/1xyz")));
    QVERIFY(!baidu::parseShareLink(QUrl("https://pan.baidu.com/disk/main")));
    QVERIFY(!baidu::parseShareLink(QUrl("https://pan.baidu.com/s/2xyz")));
    QVERIFY(!baidu::parseShareLink(QUrl("https://pan.baidu.com.evil.example/s/1xyz")));
    QVERIFY(!baidu::parseShareLink(QUrl("https://pan.baidu.com/share/init?surl=a%2Fb")));

    QCOMPARE(baidu::keepLoginCookies("a=1; BDUSS=x; PSTM=2; STOKEN=y; BDCLND=z"), QStringLiteral("BDUSS=x; STOKEN=y"));
    QVERIFY((baidu::Credentials{"BAIDUID=1; BDUSS=x", {}, {}}.loggedIn()));
    QVERIFY(!(baidu::Credentials{"BDUSS_BFESS=x", {}, {}}.loggedIn()));

    using baidu::ApiStep;
    const auto c = [](ApiStep step, int errnum, bool code = false) { return baidu::classify(step, 200, errnum, {}, code); };
    QCOMPARE(c(ApiStep::Account, -6).kind, quark::ErrorKind::Login);
    QVERIFY(c(ApiStep::Account, -6).message.contains(QStringLiteral("在火狐里登录百度网盘后重试")));
    QCOMPARE(c(ApiStep::List, -9).message, QStringLiteral("需要提取码"));
    QCOMPARE(c(ApiStep::Verify, -9, true).message, QStringLiteral("提取码错误"));
    QCOMPARE(c(ApiStep::Verify, -62, true).kind, quark::ErrorKind::Passcode);
    for (int gone : {-21, 105, 115, 117, 140, 145})
        QCOMPARE(c(ApiStep::List, gone).kind, quark::ErrorKind::ShareGone);
    QCOMPARE(c(ApiStep::Save, -10).kind, quark::ErrorKind::NoSpace);
    QVERIFY(c(ApiStep::Link, 9013).message.contains("9013"));
    QVERIFY(baidu::fallsBackToSave(c(ApiStep::Direct, -20)));
    QVERIFY(!baidu::fallsBackToSave(c(ApiStep::Direct, -6)));
    QVERIFY(!baidu::fallsBackToSave(c(ApiStep::Direct, -21)));
    QCOMPARE(baidu::classify(ApiStep::List, 0, 0, "refused", false).kind, quark::ErrorKind::Network);
}

void TstBaidu::directNoSave()
{
    const QByteArray a = payload(300 * 1024, 1), b = payload(200 * 1024, 2), c = payload(70 * 1024, 3);
    m_server->shares.insert("dn", {kFakeCode, QStringLiteral("资料包"),
                                   {{"Pack", true, {}, {{"a.bin", false, a, {}}, {"sub", true, {}, {{"b.bin", false, b, {}}}}}},
                                    {"c.mp4", false, c, {}}}});
    m_server->addDrive(QStringLiteral("/mine.doc"), false, "mine");
    const TaskId id = add(withCode("https://pan.baidu.com/s/1dn", kFakeCode));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Completed), 30000);
    const QString root = m_dir->filePath(QStringLiteral("dl/资料包"));
    QCOMPARE(readFile(root + "/Pack/a.bin"), a);
    QCOMPARE(readFile(root + "/Pack/sub/b.bin"), b);
    QCOMPARE(readFile(root + "/c.mp4"), c);
    QCOMPARE(m_server->directCalls, 3);
    QCOMPARE(m_server->transferCalls, 0);
    QCOMPARE(m_server->mkdirCalls, 0);
    QVERIFY(m_server->deleted.isEmpty());
    const TaskSnapshot t = snap(id);
    QCOMPARE(t.engine, QStringLiteral("plugin.baidu"));
    QCOMPARE(t.displayName, QStringLiteral("资料包"));
    QCOMPARE(t.progress.stage, QStringLiteral("完成"));
    QCOMPARE(t.progress.done, t.progress.total);
    QCOMPARE(t.progress.total, qint64(a.size() + b.size() + c.size()));
    QCOMPARE(t.files.size(), 3);
    QCOMPARE(ledger(id).mode, quark::Mode::Direct);
    QVERIFY(ledger(id).roots.isEmpty());
    QVERIFY(!hasAction(m_engine->actions(t), "cleanup"));
}

void TstBaidu::directManyConnections()
{
    const QByteArray big = payload(4 * 1024 * 1024, 4);
    m_server->shares.insert("mc", {{}, {}, {{"big.iso", false, big, {}}}});
    m_server->dlDelayMs = 150;   // slow enough that the engine opens more ranges and the stage can be read
    const TaskId id = add("https://pan.baidu.com/s/1mc", 5, 4);
    bool sawNote = false;
    qint64 last = 0;
    QDeadlineTimer deadline(40000);
    while (STATE(id) != S(Completed) && STATE(id) != S(Failed) && !deadline.hasExpired()) {
        const TaskSnapshot t = snap(id);
        sawNote = sawNote || t.progress.stage.contains(QStringLiteral("非超级会员限速"));
        QVERIFY(t.progress.total < 0 || t.progress.done <= t.progress.total);
        QVERIFY(t.progress.done >= last);   // real bytes only: never goes back, never runs ahead of the file
        last = t.progress.done;
        QTest::qWait(20);
    }
    QCOMPARE(STATE(id), S(Completed));
    QCOMPARE(readFile(m_dir->filePath("dl/big.iso/big.iso")), big);
    QVERIFY(sawNote);
    QVERIFY2(m_server->rangeStarts.size() > 1, "the file should come in several ranges");
    QVERIFY2(m_server->peakDownloads > 1, "several connections at once");
}

void TstBaidu::directFallsBackToSave()
{
    const QByteArray small = payload(40 * 1024, 5), big = payload(500 * 1024, 6), other = payload(90 * 1024, 7);
    m_server->shares.insert("fb", {{}, QStringLiteral("回退"),
                                   {{"a-small.bin", false, small, {}},
                                    {"Dir", true, {}, {{"big.bin", false, big, {}}, {"other.bin", false, other, {}}}}}});
    m_server->directLimit = 100 * 1024;
    const TaskId id = add("https://pan.baidu.com/s/1fb");
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Completed), 30000);
    const QString root = m_dir->filePath(QStringLiteral("dl/回退"));
    QCOMPARE(readFile(root + "/a-small.bin"), small);
    QCOMPARE(readFile(root + "/Dir/big.bin"), big);
    QCOMPARE(readFile(root + "/Dir/other.bin"), other);
    QCOMPARE(m_server->transferCalls, 1);
    QCOMPARE(m_server->transferred.size(), 1);   // only Dir: a-small.bin had arrived already
    QCOMPARE(m_server->made.size(), 1);
    QCOMPARE(m_server->deleted, m_server->made);
    QVERIFY(!m_server->exists(m_server->made.first()));
    QVERIFY(tempFolders().isEmpty());
    const quark::Ledger l = ledger(id);
    QCOMPARE(l.mode, quark::Mode::Save);
    QCOMPARE(l.directDone, QStringList{"a-small.bin"});
}

void TstBaidu::saveFlowCleansOnlyItsFolder()
{
    saving();
    const QByteArray a = payload(120 * 1024, 8), b = payload(60 * 1024, 9);
    m_server->shares.insert("sv", {kFakeCode, QStringLiteral("转存分享"),
                                   {{"Dir", true, {}, {{"a.bin", false, a, {}}, {"deep", true, {}, {{"b.bin", false, b, {}}}}}}}});
    m_server->addDrive(QStringLiteral("/HX-IDM 临时/keep.txt"), false, "mine");
    m_server->addDrive(QStringLiteral("/mine.doc"), false, "mine");
    const TaskId id = add(withCode("https://pan.baidu.com/s/1sv", kFakeCode));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Completed), 30000);
    const QString root = m_dir->filePath(QStringLiteral("dl/转存分享"));
    QCOMPARE(readFile(root + "/Dir/a.bin"), a);
    QCOMPARE(readFile(root + "/Dir/deep/b.bin"), b);
    QCOMPARE(m_server->transferCalls, 1);
    QCOMPARE(m_server->directCalls, 0);
    QCOMPARE(m_server->xpanCalls, 2);
    QCOMPARE(m_server->webMetaCalls, 0);
    QCOMPARE(m_server->made.size(), 1);
    QVERIFY(m_server->made.first().startsWith(QStringLiteral("/HX-IDM 临时/转存分享-")));
    QCOMPARE(m_server->deleted, m_server->made);   // exactly the folder it made
    QVERIFY(m_server->exists(QStringLiteral("/HX-IDM 临时/keep.txt")));
    QVERIFY(m_server->exists(QStringLiteral("/mine.doc")));
    QCOMPARE(tempFolders(), QStringList{QStringLiteral("/HX-IDM 临时/keep.txt")});
    QCOMPARE(snap(id).progress.stage, QStringLiteral("完成"));
    QVERIFY(ledger(id).leftoverFids().isEmpty());
}

void TstBaidu::webFileApiDlink()
{
    saving();
    m_server->xpanCookieOk = false;
    m_server->svip = true;
    const QByteArray a = payload(50 * 1024, 10);
    m_server->shares.insert("wf", {{}, {}, {{"one.bin", false, a, {}}}});
    const TaskId id = add("https://pan.baidu.com/s/1wf");
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Completed), 30000);
    QCOMPARE(readFile(m_dir->filePath("dl/one.bin/one.bin")), a);
    QCOMPARE(m_server->webMetaCalls, 1);
    QVERIFY(tempFolders().isEmpty());
}

void TstBaidu::failedFileKeepsFolderAndRetries()
{
    saving();
    m_server->shares.insert("ff", {{}, QStringLiteral("混合"),
                                   {{"good.bin", false, payload(80000, 11), {}}, {"bad.bin", false, payload(90000, 12), {}}}});
    m_server->failDownloads << "bad.bin";
    const TaskId id = add("https://pan.baidu.com/s/1ff", 0);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Failed), 30000);
    QVERIFY2(snap(id).error.message.contains(QStringLiteral("保留在网盘")), qPrintable(snap(id).error.message));
    const QString folder = m_server->made.value(0);
    QVERIFY(m_server->exists(folder));
    QVERIFY(m_server->deleted.isEmpty());
    QVERIFY(hasAction(m_engine->actions(snap(id)), "cleanup"));
    QVERIFY(QFileInfo::exists(m_dir->filePath(QStringLiteral("dl/混合/good.bin"))));

    m_server->failDownloads.clear();
    m_tm->start(id);   // retry: only the failed file, no second save
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Completed), 30000);
    QCOMPARE(m_server->transferCalls, 1);
    QCOMPARE(m_server->mkdirCalls, 1);
    QVERIFY(!m_server->exists(folder));
    QCOMPARE(readFile(m_dir->filePath(QStringLiteral("dl/混合/bad.bin"))), payload(90000, 12));
    QVERIFY(!hasAction(m_engine->actions(snap(id)), "cleanup"));
}

void TstBaidu::cleanupActionAndRemove()
{
    saving();
    m_server->shares.insert("cl", {{}, QStringLiteral("残留"), {{"bad.bin", false, payload(30000, 13), {}}}});
    m_server->failDownloads << "bad.bin";
    const TaskId id = add("https://pan.baidu.com/s/1cl", 0);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Failed), 30000);
    const QString folder = m_server->made.value(0);
    QVERIFY(m_server->exists(folder));
    const TaskActionResult r = await(m_engine->runAction(snap(id), "cleanup", {}));
    QVERIFY2(r.ok, qPrintable(r.message));
    QVERIFY(!m_server->exists(folder));
    QCOMPARE(m_server->deleted, QStringList{folder});
    QVERIFY(!hasAction(m_engine->actions(snap(id)), "cleanup"));

    m_server->shares.insert("rm", {{}, QStringLiteral("删除任务"), {{"bad.bin", false, payload(30000, 14), {}}}});
    const TaskId second = add("https://pan.baidu.com/s/1rm", 0);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(second), S(Failed), 30000);
    const QString folder2 = m_server->made.value(1);
    QVERIFY(m_server->exists(folder2));
    m_tm->remove(second, true);
    QTRY_VERIFY_WITH_TIMEOUT(!m_server->exists(folder2), 10000);
}

void TstBaidu::passcodeRoundTrip()
{
    m_server->shares.insert("pw", {kFakeCode, QStringLiteral("加密分享"), {{"x.bin", false, payload(50000, 15), {}}}});
    TaskSpec probe;
    probe.source = "https://pan.baidu.com/s/1pw";
    const SourceInfo locked = await(m_engine->inspect(probe));
    QVERIFY(locked.needsPasscode);
    probe.options.insert("share.code", kFakeCode);   // BRIEF-32 key, from a resolver
    const SourceInfo open = await(m_engine->inspect(probe));
    QVERIFY2(open.error.isEmpty(), qPrintable(open.error));
    QCOMPARE(open.title, QStringLiteral("加密分享"));
    QCOMPARE(open.fileCount, 1);
    QCOMPARE(open.size, 50000);

    const TaskId id = add("https://pan.baidu.com/s/1pw");
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Failed), 10000);
    QVERIFY2(snap(id).error.message.contains(QStringLiteral("需要提取码")), qPrintable(snap(id).error.message));
    auto actions = m_engine->actions(snap(id));
    QVERIFY(hasAction(actions, "passcode"));
    QVERIFY(actions.first().suggested);

    TaskActionResult r = await(m_engine->runAction(snap(id), "passcode", {{"passcode", "nope"}}));
    QVERIFY(r.ok && r.restart);
    m_tm->start(id);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Failed), 10000);
    QVERIFY2(snap(id).error.message.contains(QStringLiteral("提取码错误")), qPrintable(snap(id).error.message));

    r = await(m_engine->runAction(snap(id), "passcode", {{"passcode", kFakeCode}}));
    QVERIFY(r.restart);
    m_tm->start(id);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Completed), 20000);
    QCOMPARE(readFile(m_dir->filePath(QStringLiteral("dl/加密分享/x.bin"))), payload(50000, 15));
    QCOMPARE(m_server->transferCalls, 0);
}

void TstBaidu::errorKinds_data()
{
    QTest::addColumn<QString>("mode");
    QTest::addColumn<QString>("expected");
    QTest::newRow("no cookie") << "nocookie" << QStringLiteral("在火狐里登录百度网盘后重试");
    QTest::newRow("bad cookie") << "badcookie" << QStringLiteral("在火狐里登录百度网盘后重试");
    QTest::newRow("gone") << "gone" << QStringLiteral("分享失效");
    QTest::newRow("capacity") << "capacity" << QStringLiteral("容量不足");
}

void TstBaidu::errorKinds()
{
    QFETCH(QString, mode);
    QFETCH(QString, expected);
    m_server->shares.insert("e1", {{}, QStringLiteral("错误"), {{"x.bin", false, payload(1000, 16), {}}}});
    if (mode == "nocookie")
        configure([](QJsonObject &o) { o.insert("cookie", "PSTM=1"); });
    if (mode == "badcookie")
        configure([](QJsonObject &o) { o.insert("cookie", "BDUSS=stale"); });
    if (mode == "gone")
        m_server->shares["e1"].gone = true;
    if (mode == "capacity") {
        saving();
        m_server->capacityFull = true;
    }
    const TaskId id = add("https://pan.baidu.com/s/1e1");
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Failed), 10000);
    QVERIFY2(snap(id).error.message.contains(expected), qPrintable(snap(id).error.message));
    QVERIFY(m_server->transferred.isEmpty());
    if (mode == "capacity") {   // the empty temporary folder is the task's and is offered for cleanup
        QVERIFY(hasAction(m_engine->actions(snap(id)), "cleanup"));
        QVERIFY(await(m_engine->runAction(snap(id), "cleanup", {})).ok);
        QVERIFY(tempFolders().isEmpty());
    }
}

void TstBaidu::firefoxCookies()
{
    const QString profile = m_dir->filePath("ff/abcd.default-release");
    QVERIFY(QDir().mkpath(profile));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "mkbdcookies");
        db.setDatabaseName(profile + "/cookies.sqlite");
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec("CREATE TABLE moz_cookies (name TEXT, value TEXT, host TEXT, expiry INTEGER)"));
        const qint64 later = QDateTime::currentSecsSinceEpoch() + 3600;
        for (const auto &[n, v, h, e] : std::initializer_list<std::tuple<const char *, const char *, const char *, qint64>>{
                 {"BDUSS", "fake-bduss", ".baidu.com", later}, {"STOKEN", "fake-passport", "passport.baidu.com", later},
                 {"STOKEN", "fake-stoken", "pan.baidu.com", later}, {"PSTM", "1", ".baidu.com", later},
                 {"BAIDUID", "old", ".baidu.com", 1000}, {"BDUSS", "lookalike", ".notbaidu.com", later}}) {
            q.prepare("INSERT INTO moz_cookies VALUES (?, ?, ?, ?)");
            q.addBindValue(n);
            q.addBindValue(v);
            q.addBindValue(h);
            q.addBindValue(e);
            QVERIFY(q.exec());
        }
        db.close();
    }
    QSqlDatabase::removeDatabase("mkbdcookies");
    const baidu::Credentials c = baidu::loadCredentials(baidu::Settings::fromJson({{"firefoxProfile", profile}}));
    QCOMPARE(c.source, QStringLiteral("firefox"));
    QCOMPARE(c.cookie, QString::fromLatin1(FakeBaidu::kCookie));
    QVERIFY(c.loggedIn());

    // Nothing in Firefox: the manual cookie; neither: not logged in.
    const baidu::Credentials m = baidu::loadCredentials(
        baidu::Settings::fromJson({{"firefoxProfile", m_dir->filePath("nowhere")}, {"cookie", "BDUSS=m"}}));
    QCOMPARE(m.source, QStringLiteral("manual"));
    QVERIFY(!baidu::loadCredentials(baidu::Settings::fromJson({{"firefoxProfile", m_dir->filePath("nowhere")}})).loggedIn());

    // A job takes the browser login core put on the task first (CookieSource), only its login names, and only
    // when it carries BDUSS; else Firefox.
    const baidu::Settings ffs = baidu::Settings::fromJson({{"firefoxProfile", profile}});
    const baidu::Credentials t = baidu::loadCredentials(ffs, {{"Cookie", "BDUSS=task; PSTM=1; STOKEN=s"}});
    QCOMPARE(t.source, QStringLiteral("browser"));
    QCOMPARE(t.cookie, QStringLiteral("BDUSS=task; STOKEN=s"));
    QCOMPARE(baidu::loadCredentials(ffs, {{"Cookie", "PSTM=1"}}).source, QStringLiteral("firefox"));

    // The job reads it too, end to end.
    m_server->shares.insert("ffc", {{}, {}, {{"f.bin", false, payload(20000, 17), {}}}});
    configure([&](QJsonObject &o) { o.insert("cookieSource", "firefox"); o.insert("firefoxProfile", profile); o.insert("cookie", ""); });
    const TaskId id = add("https://pan.baidu.com/s/1ffc");
    QTRY_COMPARE_WITH_TIMEOUT(STATE(id), S(Completed), 20000);
    QVERIFY(QFileInfo::exists(profile + "/cookies.sqlite"));   // Firefox's copy is left as it was
}

void TstBaidu::upstreamProbe()
{
    UpstreamStatus s = await(m_engine->probePan());
    QCOMPARE(s.health, UpstreamHealth::Ok);
    configure([](QJsonObject &o) { o["cookie"] = "BDUSS=expired"; });
    s = await(m_engine->probePan());
    QCOMPARE(s.health, UpstreamHealth::NeedsLogin);
    QVERIFY(s.error.contains(QStringLiteral("在火狐里登录百度网盘后重试")));
    configure([](QJsonObject &o) { o["cookie"] = ""; o["apiBase"] = "http://127.0.0.1:9"; });
    s = await(m_engine->probePan());
    QCOMPARE(s.health, UpstreamHealth::NeedsLogin);
    configure([](QJsonObject &o) { o["apiBase"] = "http://127.0.0.1:9"; });
    s = await(m_engine->probePan());
    QCOMPARE(s.health, UpstreamHealth::Down);
}

void TstBaidu::pluginLoads()
{
    TestRegistry reg;
    plugin::MemoryPluginSettingsStore store;
    plugin::PluginHost host(reg, {QStringLiteral(HXIDM_BUILT_PLUGINS)}, store);
    host.loadAll();
    const auto plugins = host.plugins();
    const auto it = std::find_if(plugins.begin(), plugins.end(), [](const auto &p) { return p.info.id == "hx.baidu"; });
    QVERIFY(it != plugins.end());
    QVERIFY2(it->error.isEmpty(), qPrintable(it->error));
    QVERIFY(it->info.settingsSchema.value("properties").toObject().contains("directLink"));
    TaskSpec spec;
    spec.source = withCode("https://pan.baidu.com/s/1abc", "x1");
    Engine *e = reg.engineFor(spec);
    QVERIFY(e);
    QCOMPARE(e->id(), QStringLiteral("plugin.baidu"));
    spec.source = "https://pan.baidu.com/share/init?surl=abc";
    QVERIFY(reg.engineFor(spec));
    spec.source = "https://pan.baidu.com/disk/main";
    QVERIFY(!reg.engineFor(spec));
    const auto ups = host.upstreams();
    const auto up = std::find_if(ups.begin(), ups.end(), [](const auto &u) { return u.pluginId == "hx.baidu"; });
    QVERIFY(up != ups.end());
    QCOMPARE(up->upstream.id, QStringLiteral("pan"));
    QCOMPARE(up->upstream.url.host(), QStringLiteral("pan.baidu.com"));
    QCOMPARE(up->upstream.kind, UpstreamKind::NeedsLogin);
}

QTEST_MAIN(TstBaidu)
#include "tst_baidu.moc"
