#include "testhttpserver.h"
#include "testregistry.h"

#include "plugin/pluginhost.h"
#include "testdata.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using namespace hxidm::plugin;
using namespace std::chrono_literals;
using namespace testdata;


class TestPluginHost : public QObject {
    Q_OBJECT

private:
    TestHttpServer server;
    TestRegistry registry;
    MemoryPluginSettingsStore store;
    std::unique_ptr<PluginHost> host;

    Resolver *resolverFor(const QString &url, const QString &id)
    {
        for (Resolver *r : registry.resolversFor(QUrl(url))) {
            if (r->id() == id)
                return r;
        }
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(server.isListening());
        server.route("/site/page.html", {200, "text/html; charset=utf-8", kPage, {}});
        server.route("/api/share/list", {200, "application/json",
                                         kShareList, "SESSION=1"});
        server.route("/api/share/download", {200, "application/json",
                                             kShareDownload,
                                             "SESSION=1"});
        host = std::make_unique<PluginHost>(registry, QStringList{QStringLiteral(HXIDM_SOURCE_PLUGINS)}, store);
        host->loadAll();
    }

    void loadsBundledScriptPlugins()
    {
        const auto list = host->plugins();
        QCOMPARE(list.size(), 3);
        for (const char *id : {"hx.generic-media-sniffer", "hx.mirror-list", "hx.netdisk-template"}) {
            const PluginRecord *r = record(list, QLatin1String(id));
            QVERIFY2(r, id);
            QVERIFY2(r->error.isEmpty(), qPrintable(r->error));
            QVERIFY(r->enabled);
            QCOMPARE(r->kind, PluginKind::Js);
        }
    }

    void snifferFindsMediaLinks()
    {
        const QString page = server.url("/site/page.html");
        Resolver *r = resolverFor(page, "hx.generic-media-sniffer");
        QVERIFY(r);
        QVERIFY(!resolverFor(server.url("/site/clip.mp4"), "hx.generic-media-sniffer"));

        const ResolveResult res = await(r->resolve(QUrl(page), {{"X-Test", "1"}}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QStringList urls;
        for (const ResolvedItem &i : res.items)
            urls << i.url;
        QCOMPARE(urls.size(), 4);
        QVERIFY(urls.contains(server.url("/media/clip.mp4")));
        QVERIFY(urls.contains(server.url("/site/hls/master.m3u8")));
        QVERIFY(urls.contains("https://cdn.example.com/og.mp4"));
        QVERIFY(urls.contains("https://cdn.example.com/live/stream.m3u8?token=1"));
        for (const ResolvedItem &i : res.items) {
            QCOMPARE(i.headers.value("Referer"), page);
            QVERIFY(i.title.startsWith("Demo & Page - "));
        }
        QCOMPARE(server.requests.last().headers.value("x-test"), QByteArray("1"));
    }

    void netdiskAsksForLoginThenResolves()
    {
        const QString share = QStringLiteral("https://pan.example.com/s/abc?pwd=k9");
        Resolver *r = resolverFor(share, "hx.netdisk-template");
        QVERIFY(r);
        ResolveResult res = await(r->resolve(QUrl(share), {}));
        QVERIFY(res.needsLogin);
        QVERIFY(res.items.isEmpty());

        QVERIFY(host->configure("hx.netdisk-template", {{"cookie", "SESSION=1"}, {"apiBase", server.url("")}}));
        res = await(r->resolve(QUrl(share), {}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(res.items.size(), 1);
        const ResolvedItem &item = res.items.first();
        QCOMPARE(item.title, "movie.mkv");
        QCOMPARE(item.size, 1234);
        QCOMPARE(item.url, "https://dl.example.com/movie.mkv?sig=x");
        QCOMPARE(item.mirrors, QStringList{"https://dl2.example.com/movie.mkv"});
        QCOMPARE(item.headers.value("Cookie"), "SESSION=1");
        QVERIFY(server.requests.last().target.contains("fid=7"));
    }

    void mirrorListAddsMirrorsPerRules()
    {
        const QJsonArray rules{
            QJsonObject{{"from", kGithubRule}, {"to", "https://mirror.example.com/gh/$1"}},
            QJsonObject{{"from", "^https://nomatch/"}, {"to", "https://never/"}},
            QJsonObject{{"from", "(["}, {"to", "bad regex is skipped"}},
        };
        QVERIFY(host->configure("hx.mirror-list", {{"rules", rules}}));
        TaskSpec spec;
        spec.source = "https://github.com/o/r/releases/download/v1/a.zip";
        spec.mirrors = {"https://existing.example.com/a.zip"};
        const auto accs = registry.acceleratorsFor(spec);
        QCOMPARE(accs.size(), 1);
        QCOMPARE(accs.first()->priority(), 10);
        const TaskSpec out = await(accs.first()->accelerate(spec));
        QCOMPARE(out.source, spec.source);
        QCOMPARE(out.mirrors, (QStringList{"https://existing.example.com/a.zip",
                                           "https://mirror.example.com/gh/o/r/releases/download/v1/a.zip"}));
    }

    void badPluginsFailCleanly()
    {
        QTemporaryDir dir;
        writeJsPlugin(dir.path(), "t.thrower", "resolver", "function resolve(u) { throw new Error('boom'); }");
        writeJsPlugin(dir.path(), "t.flaky", "resolver",
                      "function resolve(u) { if (u.indexOf('loop') >= 0) { while (true) {} }\n"
                      "  return {items: [{url: 'http://ok/' + u.length}]}; }");
        writeJsPlugin(dir.path(), "t.sleeper", "resolver", "function* resolve(u) { yield hx.sleep(1e7); }");
        writeJsPlugin(dir.path(), "t.syntax", "resolver", "function resolve( {");
        writeJsPlugin(dir.path(), "t.toplevel", "resolver", "while (true) {}");
        writeJsPlugin(dir.path(), "t.noexport", "resolver", "var x = 1;");
        QDir(dir.path()).mkpath("t.broken");
        writeFile(dir.path() + "/t.broken/manifest.json", "{ nope");

        TestRegistry reg;
        MemoryPluginSettingsStore st;
        PluginHost h(reg, {dir.path()}, st);
        h.setScriptTimeout(1000ms);
        h.loadAll();
        const auto list = h.plugins();
        for (const char *id : {"t.syntax", "t.toplevel", "t.noexport", "t.broken"}) {
            const PluginRecord *r = record(list, QLatin1String(id));
            QVERIFY2(r, id);
            QVERIFY2(!r->error.isEmpty() && !r->enabled, id);
        }
        QVERIFY(record(list, "t.toplevel")->error.contains("timed out"));

        const auto byId = [&](const QString &id) {
            for (Resolver *r : reg.resolversFor(QUrl("http://x/")))
                if (r->id() == id)
                    return r;
            return static_cast<Resolver *>(nullptr);
        };
        for (const char *id : {"t.thrower", "t.flaky", "t.sleeper"})
            QVERIFY2(byId(QLatin1String(id)), id);
        QElapsedTimer t;
        t.start();
        auto thrown = byId("t.thrower")->resolve(QUrl("http://x/"), {});
        auto looped = byId("t.flaky")->resolve(QUrl("http://x/loop"), {});
        auto slept = byId("t.sleeper")->resolve(QUrl("http://x/"), {});
        QVERIFY(await(thrown).error.contains("boom"));
        QVERIFY(await(looped).error.contains("timed out"));
        QVERIFY(await(slept).error.contains("timed out"));
        QVERIFY(t.elapsed() < 5000);

        const ResolveResult recovered = await(byId("t.flaky")->resolve(QUrl("http://x/"), {}));
        QVERIFY2(recovered.error.isEmpty(), qPrintable(recovered.error));
        QCOMPARE(recovered.items.size(), 1);
    }

    void scriptHookReceivesEvents()
    {
        QTemporaryDir dir;
        server.route("/hook", {200, "text/plain", "ok", {}});
        writeJsPlugin(dir.path(), "t.hook", "hook",
                      "function* onEvent(e) { yield hx.fetch(hx.settings.endpoint + '?kind=' + e.kind"
                      " + '&id=' + e.task.id + '&name=' + encodeURIComponent(e.task.name)); }");
        TestRegistry reg;
        MemoryPluginSettingsStore st;
        st.setSettings("t.hook", {{"endpoint", server.url("/hook")}});
        PluginHost h(reg, {dir.path()}, st);
        h.loadAll();
        QCOMPARE(reg.hooks().size(), 1);
        TaskEvent ev{TaskEvent::Kind::Completed, {}};
        ev.task.id = TaskId{42};
        ev.task.displayName = "demo";
        reg.hooks().first()->onEvent(ev);
        QTRY_VERIFY(!server.requests.isEmpty() && server.requests.last().target.startsWith("/hook"));
        QCOMPARE(server.requests.last().target, QByteArray("/hook?kind=completed&id=42&name=demo"));
    }

    void cppHookLoadsAndReceivesEvents()
    {
        QTemporaryDir tmp;
        TestRegistry reg;
        MemoryPluginSettingsStore st;
        PluginHost h(reg, {QStringLiteral(HXIDM_BUILT_PLUGINS)}, st);
        h.loadAll();
        const PluginRecord *r = record(h.plugins(), "hx.hello-hook");
        QVERIFY(r);
        QCOMPARE(r->kind, PluginKind::Cpp);
        QVERIFY2(r->error.isEmpty() && r->enabled, qPrintable(r->error));
        QVERIFY(record(h.plugins(), "hx.mirror-list"));

        const QString log = tmp.filePath("hook.log");
        QVERIFY(h.configure("hx.hello-hook", {{"logFile", log}}));
        TaskEvent ev{TaskEvent::Kind::Completed, {}};
        ev.task.id = TaskId{7};
        ev.task.displayName = "file.iso";
        for (Hook *hook : reg.hooks())
            hook->onEvent(ev);
        QFile f(log);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("hello-hook: completed #7 file.iso\n"));
        f.close();

        QVERIFY(h.setEnabled("hx.hello-hook", false));
        for (Hook *hook : reg.hooks())
            hook->onEvent(ev);
        QCOMPARE(QFileInfo(log).size(), qint64(34));
    }

    void disableRemovesFromEffect()
    {
        const QString page = server.url("/site/page.html");
        QVERIFY(host->setEnabled("hx.generic-media-sniffer", false));
        QVERIFY(!resolverFor(page, "hx.generic-media-sniffer"));
        QCOMPARE(store.enabled("hx.generic-media-sniffer"), std::optional<bool>(false));
        QVERIFY(!record(host->plugins(), "hx.generic-media-sniffer")->enabled);

        TaskSpec spec;
        spec.source = "https://github.com/o/r/a.zip";
        QVERIFY(host->setEnabled("hx.mirror-list", false));
        QVERIFY(registry.acceleratorsFor(spec).isEmpty());

        TestRegistry reg2;
        PluginHost second(reg2, {QStringLiteral(HXIDM_SOURCE_PLUGINS)}, store);
        second.loadAll();
        QVERIFY(!record(second.plugins(), "hx.generic-media-sniffer")->enabled);
        QVERIFY(reg2.resolversFor(QUrl(page)).isEmpty());

        QVERIFY(host->setEnabled("hx.generic-media-sniffer", true));
        Resolver *r = resolverFor(page, "hx.generic-media-sniffer");
        QVERIFY(r);
        QCOMPARE(await(r->resolve(QUrl(page), {})).items.size(), 4);
    }

    void reloadKeepsSettings()
    {
        QVERIFY(host->setEnabled("hx.mirror-list", true));
        QVERIFY(host->reload("hx.mirror-list"));
        TaskSpec spec;
        spec.source = "https://github.com/o/r/a.zip";
        const auto accs = registry.acceleratorsFor(spec);
        QCOMPARE(accs.size(), 1);
        QCOMPARE(await(accs.first()->accelerate(spec)).mirrors, QStringList{"https://mirror.example.com/gh/o/r/a.zip"});
    }

    void cleanupTestCase() { host.reset(); }
};

QTEST_MAIN(TestPluginHost)
#include "tst_pluginhost.moc"
