#include "testhttpserver.h"
#include "testregistry.h"

#include "plugin/pluginhost.h"
#include "testdata.h"
#include "testqfile.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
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
        QCOMPARE(list.size(), 7);
        for (const char *id : {"hx.generic-media-sniffer", "hx.lanzou", "hx.mikuclub", "hx.mirror-list",
                               "hx.netdisk-template", "hx.qq-flash-transfer", "hx.tianyi"}) {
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

    // The sniffer matches every page, qfile shares too, and its folder sorts first: it must go after site
    // resolvers, and a file name in a title is not a link (#28: every file of a share failed with HTTP 404)
    void siteResolverRunsBeforeSniffer()
    {
        QStringList ids;
        for (Resolver *r : registry.resolversFor(QUrl("https://qfile.qq.com/q/aKzJTjvody")))
            ids << r->id();
        QCOMPARE(ids, (QStringList{"hx.qq-flash-transfer", "hx.generic-media-sniffer"}));

        QVERIFY(host->setEnabled("hx.qq-flash-transfer", false));   // toggling keeps the order
        QVERIFY(host->setEnabled("hx.qq-flash-transfer", true));
        QVERIFY(host->reload("hx.generic-media-sniffer"));
        ids.clear();
        for (Resolver *r : registry.resolversFor(QUrl("https://qfile.qq.com/q/aKzJTjvody")))
            ids << r->id();
        QCOMPARE(ids, (QStringList{"hx.qq-flash-transfer", "hx.generic-media-sniffer"}));

        server.route("/q/aKzJTjvody", {200, "text/html; charset=utf-8", kFileListPage, {}});
        Resolver *sniffer = resolverFor(server.url("/q/aKzJTjvody"), "hx.generic-media-sniffer");
        QVERIFY(sniffer);
        const ResolveResult res = await(sniffer->resolve(QUrl(server.url("/q/aKzJTjvody")), {}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QVERIFY2(res.items.isEmpty(), qPrintable(res.items.value(0).url));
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

    void qqFlashTransferResolvesShare()
    {
        FakeQFile qfile(server);
        const QString share = QStringLiteral("https://qfile.qq.com/q/abc123");
        Resolver *r = resolverFor(share, "hx.qq-flash-transfer");
        QVERIFY(r);
        QVERIFY(!resolverFor("https://qfile.qq.com/other", "hx.qq-flash-transfer"));
        QVERIFY(host->configure("hx.qq-flash-transfer", {{"apiBase", server.url("")}}));

        const ResolveResult res = await(r->resolve(QUrl(share), {}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(qfile.badSignatures, 0);
        QStringList titles;
        for (int i = 0; i < 30; ++i)
            titles << QStringLiteral("f%1.bin").arg(i, 2, 10, QLatin1Char('0'));
        titles << QStringLiteral("子目录/a.mp4") << QStringLiteral("子目录/b.txt");
        for (int i = 30; i < 35; ++i)
            titles << QStringLiteral("f%1.bin").arg(i);
        const auto titlesOf = [](const ResolveResult &rr) {
            QStringList got;
            for (const ResolvedItem &i : rr.items)
                got << i.title;
            return got;
        };
        QStringList inFolder;
        for (const QString &t : titles)
            inFolder << QStringLiteral("闪传_合集_ 第1期_/") + t;
        QCOMPARE(titlesOf(res), inFolder);
        QCOMPARE(qfile.batchSizes.mid(0, 2), (QList<int>{30, 7}));

        const ResolvedItem &a = res.items.at(30);
        QCOMPARE(a.url, server.url("/dl/u-a.mp4"));
        QCOMPARE(a.size, 100);
        QCOMPARE(a.mime, "video/mp4");
        QCOMPARE(a.headers.value("Referer"), "https://qfile.qq.com/");
        QVERIFY(a.headers.value("User-Agent").startsWith("Mozilla/5.0"));
        QCOMPARE(a.extra.value("sha1").toString(), "sha-a");
        QCOMPARE(a.extra.value("filesetId").toString(), QString::fromUtf8(FakeQFile::kFileset));
        QCOMPARE(res.items.first().size, 1000);
        QCOMPARE(res.items.last().url, server.url("/dl/u-f34.bin"));

        // No folder when the share has no name or GetFileset fails; the files still resolve
        qfile.filesetName = QString();
        QCOMPARE(titlesOf(await(r->resolve(QUrl(share), {}))), titles);
        qfile.filesetName = QStringLiteral(" .. ");
        QCOMPARE(titlesOf(await(r->resolve(QUrl(share), {}))), titles);
        qfile.filesetName = QStringLiteral("这个不能人声音露出来");
        qfile.filesetFails = true;
        const ResolveResult noSet = await(r->resolve(QUrl(share), {}));
        QVERIFY2(noSet.error.isEmpty(), qPrintable(noSet.error));
        QCOMPARE(titlesOf(noSet), titles);
        qfile.filesetFails = false;
        QCOMPARE(await(r->resolve(QUrl(share), {})).items.first().title, QStringLiteral("这个不能人声音露出来/f00.bin"));

        // One file: its own name, no share folder, and no GetFileset call for a name that would not be used
        const int setCalls = qfile.filesetCalls;
        const ResolveResult solo = await(r->resolve(QUrl("https://qfile.qq.com/q/one1"), {}));
        QVERIFY2(solo.error.isEmpty(), qPrintable(solo.error));
        QCOMPARE(titlesOf(solo), QStringList{QStringLiteral("solo.mp4")});
        QCOMPARE(solo.items.first().url, server.url("/dl/u-solo.mp4"));
        QCOMPARE(qfile.filesetCalls, setCalls);

        const ResolveResult captcha = await(r->resolve(QUrl("https://qfile.qq.com/q/captcha"), {}));
        QVERIFY(captcha.items.isEmpty());
        QVERIFY2(captcha.error.contains("captcha"), qPrintable(captcha.error));

        QNetworkAccessManager nam;
        QNetworkRequest forged(QUrl(server.url(QByteArray(FakeQFile::kPrefix)
                                               + "trpc.file.flashtransfer.FlashTransferService/GetFilesetIDByCode")));
        forged.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        forged.setRawHeader("x-qq-ar-nonce", "1");
        forged.setRawHeader("x-qq-ar-timestamp", "2");
        forged.setRawHeader("x-qq-ar-signature", FakeQFile::sign("{}", "1", "3"));
        QNetworkReply *reply = nam.post(forged, QByteArray("{}"));
        QTRY_VERIFY(reply->isFinished());
        QCOMPARE(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 403);
        QCOMPARE(qfile.badSignatures, 1);
        delete reply;
    }

    // #18: several links at once interleave suspended generators on one engine
    void qqFlashTransferResolvesSharesConcurrently()
    {
        FakeQFile qfile(server);
        const QUrl share(QStringLiteral("https://qfile.qq.com/q/abc123"));
        Resolver *r = resolverFor(share.toString(), "hx.qq-flash-transfer");
        QVERIFY(r);
        QVERIFY(host->configure("hx.qq-flash-transfer", {{"apiBase", server.url("")}}));
        QList<QFuture<ResolveResult>> futures;
        for (int i = 0; i < 3; ++i)
            futures << r->resolve(share, {});
        for (const QFuture<ResolveResult> &f : futures) {
            const ResolveResult res = await(f);
            QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
            QCOMPARE(res.items.size(), 37);
        }
    }

    void qqFlashTransferLive()
    {
        if (qEnvironmentVariable("HXIDM_LIVE_QFILE") != "1")
            QSKIP("set HXIDM_LIVE_QFILE=1 to hit qfile.qq.com");
        TestRegistry reg;
        MemoryPluginSettingsStore st;
        PluginHost h(reg, {QStringLiteral(HXIDM_SOURCE_PLUGINS)}, st);
        h.loadAll();
        const QUrl share("https://qfile.qq.com/q/cotciGgIhO");
        Resolver *r = nullptr;
        for (Resolver *c : reg.resolversFor(share))
            r = c->id() == "hx.qq-flash-transfer" ? c : r;
        QVERIFY(r);
        const ResolveResult res = await(r->resolve(share, {}), 20000);
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(res.items.size(), 10);
        for (const ResolvedItem &i : res.items) {
            QVERIFY(i.url.startsWith("https://"));
            QVERIFY(i.size > 0);
        }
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
