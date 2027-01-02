#include "testhttpserver.h"
#include "testregistry.h"
#include "testupstreams.h"

#include "plugin/upstreamjson.h"
#include "plugin/upstreammonitor.h"
#include "plugin/upstreamprober.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

using namespace hxidm;
using namespace hxidm::plugin;
using namespace std::chrono_literals;
using namespace testupstreams;

class TestUpstreams : public QObject {
    Q_OBJECT

private:
    TestHttpServer server;
    TestRegistry registry;
    MemoryPluginSettingsStore store;
    QTemporaryDir dir;
    std::unique_ptr<PluginHost> host;
    std::unique_ptr<UpstreamMonitor> monitor;

    UpstreamRow row(const QString &pluginId, const QString &upstreamId) const
    {
        for (const UpstreamRow &r : monitor->rows()) {
            if (r.source.pluginId == pluginId && r.source.upstream.id == upstreamId)
                return r;
        }
        qFatal("no row %s/%s", qPrintable(pluginId), qPrintable(upstreamId));
    }

    bool idle() const
    {
        const auto rows = monitor->rows();
        return std::none_of(rows.begin(), rows.end(), [](const UpstreamRow &r) { return r.checking; });
    }

    int hits(const QByteArray &path) const
    {
        return int(std::count_if(server.requests.begin(), server.requests.end(),
                                 [&](const TestRequest &r) { return r.target == path; }));
    }

private slots:
    void initTestCase()
    {
        QVERIFY(server.isListening() && dir.isValid());
        server.route("/health/ok", {200, "application/json", "{\"code\": 0, \"data\": {}}", {}});
        server.route("/health/down", {503, "text/plain", "maintenance", {}});
        server.route("/health/login", {200, "application/json", "{\"status\":401,\"code\":31001,\"message\":\"require login\"}", {}});
        server.route("/health/limited", {429, "text/plain", "slow down", {}});
        server.route("/health/cookie", {200, "application/json", "{\"code\":0}", "SESSION=1"});
        server.route("/health/garbled", {200, "text/html", "<html>captcha</html>", {}});
        server.route("/health/third", {200, "text/plain", "ok", {}});
        const QString origin = server.url({});
        writePlugin(dir.path(), "decl", QString::fromUtf8(kDeclManifest).arg(origin), kDeclJs);
        writePlugin(dir.path(), "custom", QString::fromUtf8(kCustomManifest).arg(origin), kCustomJs);
        writePlugin(dir.path(), "bad", QString::fromUtf8(kBadManifest), kDeclJs);
        host = std::make_unique<PluginHost>(registry, QStringList{dir.path()}, store);
        host->setProbeTimeout(3s);
        host->loadAll();
        monitor = std::make_unique<UpstreamMonitor>(*host);
    }

    void classifiesAnswers()
    {
        UpstreamProbe p;
        p.loginPattern = QStringLiteral("31001");
        QCOMPARE(classifyProbe(p, 0, "Connection refused", {}).health, UpstreamHealth::Down);
        QCOMPARE(classifyProbe(p, 0, "Connection refused", {}).error, QStringLiteral("Connection refused"));
        QCOMPARE(classifyProbe(p, 200, {}, "{}").health, UpstreamHealth::Ok);
        QCOMPARE(classifyProbe(p, 302, {}, {}).health, UpstreamHealth::Ok);
        QCOMPARE(classifyProbe(p, 200, {}, "{\"code\":31001}").health, UpstreamHealth::NeedsLogin);
        QCOMPARE(classifyProbe(p, 401, {}, {}).health, UpstreamHealth::NeedsLogin);
        QCOMPARE(classifyProbe(p, 403, {}, {}).health, UpstreamHealth::NeedsLogin);
        QCOMPARE(classifyProbe(p, 429, {}, {}).health, UpstreamHealth::RateLimited);
        QCOMPARE(classifyProbe(p, 404, {}, {}).health, UpstreamHealth::Down);
        QCOMPARE(classifyProbe(p, 502, {}, {}).health, UpstreamHealth::Down);
        p.rateLimitPattern = QStringLiteral("too many");
        QCOMPARE(classifyProbe(p, 200, {}, "too many requests").health, UpstreamHealth::RateLimited);
        p.okPattern = QStringLiteral("\"ok\":true");
        QCOMPARE(classifyProbe(p, 200, {}, "{\"ok\":false}").health, UpstreamHealth::Down);
        QCOMPARE(classifyProbe(p, 200, {}, "{\"ok\":true}").health, UpstreamHealth::Ok);
    }

    void parsesManifestUpstreams()
    {
        const auto ok = parseUpstreams(QJsonDocument::fromJson("[{\"id\":\"a\",\"url\":\"https://x.test/api\",\n"
            "            \"kind\":\"third-party-parse\",\"probe\":{\"url\":\"ping\",\"method\":\"head\"}}]").array());
        QVERIFY(std::holds_alternative<QList<Upstream>>(ok));
        const Upstream u = std::get<QList<Upstream>>(ok).value(0);
        QCOMPARE(u.kind, UpstreamKind::ThirdPartyParse);
        QCOMPARE(u.name, QStringLiteral("a"));
        QCOMPARE(u.probe.url, QUrl("https://x.test/ping"));
        QCOMPARE(u.probe.method, QStringLiteral("HEAD"));

        for (const char *bad : {"{\"id\":\"a\"}", "[{\"id\":\"a\"},{\"id\":\"a\"}]", "[{\"id\":\"a\",\"kind\":\"magic\"}]",
                                "[{\"id\":\"a\",\"probe\":{\"url\":\"ftp://x.test/\"}}]",
                                "[{\"id\":\"a\",\"url\":\"https://x.test\",\"probe\":{\"url\":\"/\",\"okPattern\":\"(\"}}]"}) {
            const QJsonDocument doc = QJsonDocument::fromJson(bad);
            const QJsonValue v = doc.isArray() ? QJsonValue(doc.array()) : QJsonValue(doc.object());
            QVERIFY2(std::holds_alternative<QString>(parseUpstreams(v)), bad);
        }

        const PluginRecord *badPlugin = testdata::record(host->plugins(), "bad");
        QVERIFY(badPlugin);
        QVERIFY2(badPlugin->error.contains("unknown kind"), qPrintable(badPlugin->error));
        QCOMPARE(upstreamStatusFromJson("needs-login").health, UpstreamHealth::NeedsLogin);
        QCOMPARE(upstreamStatusFromJson(QJsonObject{{"health", "nope"}}).health, UpstreamHealth::Unknown);
    }

    void listsUpstreamsAndMatchesUrls()
    {
        QCOMPARE(host->upstreams().size(), 10);
        QCOMPARE(host->upstreamPluginFor(QUrl("https://pan.decl.test/s/abc")), QStringLiteral("t.decl"));
        QCOMPARE(host->upstreamPluginFor(QUrl("https://pan.custom.test/x")), QStringLiteral("t.custom"));
        QVERIFY(host->upstreamPluginFor(QUrl("https://example.com/file.zip")).isEmpty());
        for (const UpstreamRow &r : monitor->rows()) {
            QCOMPARE(r.status.health, UpstreamHealth::Unknown);
            QVERIFY(!r.status.checkedAt.isValid());
        }
    }

    void checksEveryDeclaredState()
    {
        monitor->check();
        QTRY_VERIFY_WITH_TIMEOUT(idle(), 8000);
        QCOMPARE(row("t.decl", "ok").status.health, UpstreamHealth::Ok);
        QVERIFY(row("t.decl", "ok").status.latencyMs >= 0);
        QVERIFY(row("t.decl", "ok").status.checkedAt.isValid());
        QCOMPARE(row("t.decl", "down").status.health, UpstreamHealth::Down);
        QCOMPARE(row("t.decl", "down").status.error, QStringLiteral("HTTP 503"));
        QCOMPARE(row("t.decl", "login").status.health, UpstreamHealth::NeedsLogin);
        QCOMPARE(row("t.decl", "limited").status.health, UpstreamHealth::RateLimited);
        QCOMPARE(row("t.decl", "cookie").status.health, UpstreamHealth::NeedsLogin);
        QCOMPARE(row("t.decl", "garbled").status.health, UpstreamHealth::Down);
        QCOMPARE(row("t.decl", "nothing").status.health, UpstreamHealth::Unknown);
        QCOMPARE(row("t.decl", "nothing").status.error, QStringLiteral("没有健康检查"));
        QCOMPARE(row("t.decl", "third").status.health, UpstreamHealth::Ok);   // asked for: third party checked too
    }

    void sendsThePluginCookie()
    {
        QVERIFY(host->configure("t.decl", QJsonObject{{"cookies", QJsonObject{{"decl.test", "SESSION=1"}}}}));
        monitor->checkPlugin("t.decl");
        QTRY_VERIFY_WITH_TIMEOUT(idle(), 8000);
        QCOMPARE(row("t.decl", "cookie").status.health, UpstreamHealth::Ok);
        QCOMPARE(row("t.custom", "api").status.health, UpstreamHealth::RateLimited);   // untouched by checkPlugin
    }

    void runsScriptProbe()
    {
        monitor->checkPlugin("t.custom");
        QTRY_VERIFY_WITH_TIMEOUT(idle(), 8000);
        const UpstreamRow api = row("t.custom", "api");
        QVERIFY2(api.status.health == UpstreamHealth::RateLimited, qPrintable(api.status.error));
        QCOMPARE(api.status.error, QStringLiteral("慢点"));
        const UpstreamRow broken = row("t.custom", "broken");
        QCOMPARE(broken.status.health, UpstreamHealth::Unknown);
        QVERIFY2(broken.status.error.contains("boom"), qPrintable(broken.status.error));
    }

    void unreachableServerIsDown()
    {
        QTcpServer closed;
        QVERIFY(closed.listen(QHostAddress::LocalHost, 0));
        const quint16 port = closed.serverPort();
        closed.close();
        UpstreamProber prober;
        UpstreamProbe p;
        p.url = QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(port));
        const UpstreamStatus s = testdata::await(prober.run(p, {}));
        QCOMPARE(s.health, UpstreamHealth::Down);
        QVERIFY(!s.error.isEmpty());
    }

    void disabledPluginIsNotProbed()
    {
        const int before = hits("/health/ok");
        QVERIFY(host->setEnabled("t.decl", false));
        const UpstreamStatus s = testdata::await(host->probeUpstream("t.decl", "ok"));
        QCOMPARE(s.health, UpstreamHealth::Unknown);
        QCOMPARE(s.error, QStringLiteral("插件已停用"));
        monitor->check();
        QTRY_VERIFY_WITH_TIMEOUT(idle(), 8000);
        QCOMPARE(hits("/health/ok"), before);
        QVERIFY(host->setEnabled("t.decl", true));
    }

    void templateProbesWithItsCookie()
    {
        server.route("/api/user", {200, "application/json", "{}", "SESSION=1"});
        TestRegistry reg;
        MemoryPluginSettingsStore st;
        PluginHost h(reg, {QStringLiteral(HXIDM_SOURCE_PLUGINS)}, st);
        h.loadAll();
        const QString id = QStringLiteral("hx.netdisk-template");
        const auto all = h.upstreams();   // other bundled plugins declare theirs too
        QCOMPARE(std::count_if(all.begin(), all.end(), [&](const PluginUpstream &u) { return u.pluginId == id; }), 1);
        const int before = hits("/api/user");
        QCOMPARE(testdata::await(h.probeUpstream(id, "api")).health, UpstreamHealth::NeedsLogin);
        QCOMPARE(hits("/api/user"), before);   // no cookie, no request
        h.configure(id, QJsonObject{{"apiBase", server.url({})}, {"cookie", "SESSION=2"}});
        QCOMPARE(testdata::await(h.probeUpstream(id, "api")).health, UpstreamHealth::NeedsLogin);
        h.configure(id, QJsonObject{{"apiBase", server.url({})}, {"cookie", "SESSION=1"}});
        QCOMPARE(testdata::await(h.probeUpstream(id, "api")).health, UpstreamHealth::Ok);
        QCOMPARE(hits("/api/user"), before + 2);
    }

    // Background: nothing armed while inactive; while active one single-shot to the next due check, third-party
    // parse servers skipped; inactive again = no timer and no more requests.
    void backgroundOnlyWhileActive()
    {
        UpstreamMonitor bg(*host);
        bg.setFirstDelay(50ms);
        bg.setInterval(400ms);
        QVERIFY(!bg.backgroundArmed());
        const int okBefore = hits("/health/ok");
        const int thirdBefore = hits("/health/third");
        QTest::qWait(150);
        QCOMPARE(hits("/health/ok"), okBefore);

        bg.setActive(true);
        QVERIFY(bg.backgroundArmed());
        QTRY_COMPARE_WITH_TIMEOUT(hits("/health/ok"), okBefore + 1, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(hits("/health/ok"), okBefore + 2, 3000);   // again after the interval
        QCOMPARE(hits("/health/third"), thirdBefore);

        bg.setActive(false);
        QTRY_VERIFY_WITH_TIMEOUT(!bg.backgroundArmed(), 3000);
        QTest::qWait(300);
        const int settled = hits("/health/ok");
        QTest::qWait(700);
        QCOMPARE(hits("/health/ok"), settled);
        QVERIFY(!bg.backgroundArmed());
    }
};

QTEST_GUILESS_MAIN(TestUpstreams)
#include "tst_upstreams.moc"
