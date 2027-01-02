// Script netdisk resolvers (lanzou, tianyi) against local fake servers, and the hx.fetch options they rely on.
#include "testhttpserver.h"
#include "testregistry.h"

#include "plugin/pluginhost.h"
#include "testdata.h"
#include "testlanzou.h"
#include "testtianyi.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using namespace hxidm::plugin;
using namespace testdata;

namespace {

constexpr auto kFetchManifest = R"({"id": "t.fetch", "kind": ["resolver"], "matches": ["^http://127\\.0\\.0\\.1"]})";
// Reports what one fetch saw: status, location, cookies, final url
constexpr auto kFetchScript = R"JS(
function* resolve(url, headers) {
  const opts = JSON.parse(headers.opts || '{}');
  const r = yield hx.fetch(url, opts);
  return { items: [{ url: r.url, title: JSON.stringify({ status: r.status, location: r.headers.location || '',
                                                         cookies: r.cookies, text: r.text }) }] };
}
)JS";

QStringList titles(const ResolveResult &r)
{
    QStringList out;
    for (const ResolvedItem &i : r.items)
        out << i.title;
    return out;
}

} // namespace

class TestNetdisk : public QObject {
    Q_OBJECT

private:
    TestHttpServer server;
    TestRegistry registry;
    MemoryPluginSettingsStore store;
    std::unique_ptr<PluginHost> host;
    QTemporaryDir extra;

    QJsonObject fetchOnce(const QString &path, const QJsonObject &opts)
    {
        Resolver *r = registry.resolver("t.fetch");
        const QString json = QString::fromUtf8(QJsonDocument(opts).toJson(QJsonDocument::Compact));
        const ResolveResult res = await(r->resolve(QUrl(server.url(path)), {{"opts", json}}));
        if (!res.error.isEmpty() || res.items.size() != 1)
            qFatal("fetch plugin: %s", qPrintable(res.error));
        QJsonObject o = QJsonDocument::fromJson(res.items.first().title.toUtf8()).object();
        o.insert("url", res.items.first().url);
        return o;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(server.isListening());
        QVERIFY(extra.isValid());
        QDir(extra.path()).mkpath("fetch");
        writeFile(extra.filePath("fetch/manifest.json"), kFetchManifest);
        writeFile(extra.filePath("fetch/main.js"), kFetchScript);
        host = std::make_unique<PluginHost>(registry, QStringList{QStringLiteral(HXIDM_SOURCE_PLUGINS), extra.path()}, store);
        host->loadAll();
        for (const char *id : {"hx.lanzou", "hx.tianyi", "t.fetch"}) {
            const PluginRecord *rec = nullptr;
            for (const PluginRecord &p : host->plugins())
                rec = p.info.id == QLatin1String(id) ? &p : rec;
            QVERIFY2(rec, id);
            QVERIFY2(rec->error.isEmpty(), qPrintable(rec->error));
        }
    }

    // redirect: 'manual' hands the 3xx to the script; Set-Cookie comes back as cookies; credentials: 'omit'
    // keeps the plugin's shared jar out of the request
    void fetchManualRedirectAndCookies()
    {
        TestRoute hop{302, "text/html", "", {}, {}};
        hop.extraHeaders << "Location: /fetch/target" << "Set-Cookie: a=1; Path=/" << "Set-Cookie: b=two; Path=/; HttpOnly";
        server.route("/fetch/hop", hop);
        server.handle("/fetch/target", [](const TestRequest &r) {
            return TestRoute{200, "text/plain", "cookie=" + r.headers.value("cookie"), {}, {}};
        });

        QJsonObject o = fetchOnce("/fetch/hop", {{"redirect", "manual"}, {"credentials", "omit"}});
        QCOMPARE(o.value("status").toInt(), 302);
        QCOMPARE(o.value("location").toString(), "/fetch/target");
        QCOMPARE(o.value("cookies").toObject(), (QJsonObject{{"a", "1"}, {"b", "two"}}));
        QCOMPARE(o.value("url").toString(), server.url("/fetch/hop"));

        // omit stored nothing: a default follow now starts with an empty jar, then keeps a and b
        o = fetchOnce("/fetch/target", {});
        QCOMPARE(o.value("text").toString(), "cookie=");
        o = fetchOnce("/fetch/hop", {});
        QCOMPARE(o.value("status").toInt(), 200);
        QCOMPARE(o.value("url").toString(), server.url("/fetch/target"));
        QVERIFY2(o.value("text").toString().contains("a=1"), qPrintable(o.value("text").toString()));
        // omit sends only the Cookie header the script gives, not the jar's a / b
        o = fetchOnce("/fetch/target", {{"credentials", "omit"}, {"headers", QJsonObject{{"Cookie", "mine=1"}}}});
        QCOMPARE(o.value("text").toString(), "cookie=mine=1");
    }

    void lanzouMatchesShareLinksOnly()
    {
        const auto matched = [this](const char *url) {
            for (Resolver *r : registry.resolversFor(QUrl(QString::fromLatin1(url))))
                if (r->id() == "hx.lanzou")
                    return true;
            return false;
        };
        QVERIFY(matched("https://wwbou.lanzouq.com/i9te83mgt7cf"));
        QVERIFY(matched("https://www.lanzoui.com/b00t5sclg"));
        QVERIFY(matched("https://lanzoux.com/ia0usha?pwd=66wa"));
        QVERIFY(matched("https://www.lanzn.com/icPINgm6zpe"));
        QVERIFY(!matched("https://developer4.lanrar.com/file/?x"));
        QVERIFY(!matched("https://developer2oss.lanzouc.com/file/?x"));
        QVERIFY(!matched("https://wwbou.lanzouq.com/fn?abc"));
        QVERIFY(!matched("https://www.lanzoux.com/u/someone"));
    }

    void lanzouResolvesFileBehindWaf()
    {
        FakeLanzou fake(server);
        Resolver *r = registry.resolver("hx.lanzou");
        QVERIFY(r);
        const ResolveResult res = await(r->resolve(QUrl(server.url("/i100")), {}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(titles(res), QStringList{QStringLiteral("demo 包.zip")});
        const ResolvedItem &item = res.items.first();
        QCOMPARE(item.url, server.url("/real/demo.zip"));
        QCOMPARE(item.headers.value("Referer"), server.url("/i100"));
        QVERIFY(item.headers.value("User-Agent").startsWith("Mozilla/5.0"));
        QCOMPARE(item.extra.value("sizeText").toString(), "1.5 M");
        QVERIFY(fake.challenges >= 1);   // the WAF page came first and its cookie was computed from the page's own key
        QCOMPARE(fake.ajaxBodies.size(), 1);
        QVERIFY(fake.ajaxBodies.first().contains("sign=SIGN-fn-good"));   // not a commented-out decoy
    }

    void lanzouPassesVerifyPage()
    {
        FakeLanzou fake(server);
        const ResolveResult res = await(registry.resolver("hx.lanzou")->resolve(QUrl(server.url("/i200")), {}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(res.items.first().url, server.url("/real/verify.bin?fn=verify.bin"));
        QCOMPARE(fake.verifyEls, QList<QByteArray>{"2"});   // the visible button, not a hidden "goto" one
    }

    void lanzouPassword()
    {
        FakeLanzou fake(server);
        Resolver *r = registry.resolver("hx.lanzou");
        ResolveResult res = await(r->resolve(QUrl(server.url("/i300")), {}));
        QVERIFY(res.items.isEmpty());
        QVERIFY2(res.error.contains("提取码"), qPrintable(res.error));
        QVERIFY(fake.ajaxBodies.isEmpty());   // no guess sent without a code

        res = await(r->resolve(QUrl(server.url("/i300?pwd=nope")), {}));
        QVERIFY2(res.error.contains("提取码不对"), qPrintable(res.error));

        res = await(r->resolve(QUrl(server.url("/i300?pwd=k9x2")), {}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(titles(res), QStringList{QStringLiteral("秘密 文档.txt")});
        QCOMPARE(res.items.first().url, server.url("/real/secret.txt"));
        QCOMPARE(res.items.first().extra.value("share.code").toString(), "k9x2");
        QCOMPARE(res.items.first().headers.value("Referer"), server.url("/i300"));   // the code stays off the referer
    }

    void lanzouFolderThenAccelerate()
    {
        FakeLanzou fake(server);
        Resolver *r = registry.resolver("hx.lanzou");
        ResolveResult res = await(r->resolve(QUrl(server.url("/b400")), {}));
        QVERIFY2(res.error.contains("提取码"), qPrintable(res.error));

        res = await(r->resolve(QUrl(server.url("/b400?pwd=f0ld")), {}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(fake.folderPages, 2);
        QCOMPARE(res.items.size(), 50);   // 48 + 1 on page 1 (the ad is skipped), 1 on page 2
        QCOMPARE(res.items.first().title, QStringLiteral("合集_第1期/part0.zip"));
        QCOMPARE(res.items.first().url, server.url("/i500"));
        QCOMPARE(res.items.at(48).title, QStringLiteral("合集_第1期/setup & go.exe"));
        QCOMPARE(res.items.at(48).url, server.url("/i100?webpage=Wp_1"));   // the page token is kept
        QCOMPARE(res.items.last().title, QStringLiteral("合集_第1期/readme.txt"));
        QCOMPARE(res.items.first().extra.value("group.name").toString(), QStringLiteral("合集_第1期"));
        QCOMPARE(res.items.first().extra.value("sizeText").toString(), "2.0 M");

        // Each file turns into its direct link when its download starts
        Accelerator *acc = registry.accelerator("hx.lanzou");
        QVERIFY(acc);
        TaskSpec spec;
        spec.source = res.items.at(48).url;
        spec.fileName = "keep.exe";
        spec.headers = res.items.at(48).headers;
        const TaskSpec out = await(acc->accelerate(spec));
        QCOMPARE(out.source, server.url("/real/demo.zip"));
        QCOMPARE(out.fileName, "keep.exe");
        QCOMPARE(out.headers.value("Referer"), server.url("/i100?webpage=Wp_1"));

        TaskSpec direct;
        direct.source = "https://developer4.lanrar.com/file/?x";
        QVERIFY(!acc->applies(direct));
        direct.source = "https://wwx.lanzoui.com/iAbc";
        QVERIFY(acc->applies(direct));
    }

    void lanzouDeadShare()
    {
        FakeLanzou fake(server);
        const ResolveResult res = await(registry.resolver("hx.lanzou")->resolve(QUrl(server.url("/idead")), {}));
        QVERIFY(res.items.isEmpty());
        QVERIFY2(res.error.contains("不存在"), qPrintable(res.error));
    }

    void tianyiNeedsLogin()
    {
        FakeTianyi fake(server);
        QVERIFY(host->configure("hx.tianyi", {{"webBase", server.url("")}, {"apiBase", server.url("")}}));
        const qsizetype before = server.requests.size();
        const ResolveResult res = await(registry.resolver("hx.tianyi")->resolve(QUrl("https://cloud.189.cn/t/fileA"), {}));
        QVERIFY(res.needsLogin);
        QVERIFY(res.items.isEmpty());
        QCOMPARE(server.requests.size(), before);   // nothing sent without a cookie
    }

    void tianyiSingleFile()
    {
        FakeTianyi fake(server);
        QVERIFY(host->configure("hx.tianyi", {{"webBase", server.url("")}, {"apiBase", server.url("")}}));
        Resolver *r = registry.resolver("hx.tianyi");
        const ResolveResult res = await(r->resolve(QUrl("https://cloud.189.cn/t/fileA"), {{"Cookie", FakeTianyi::kCookie}}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(titles(res), QStringList{"a.mkv"});
        QCOMPARE(res.items.first().url, server.url("/cdn/f1?s=11&sig=1"));
        QCOMPARE(res.items.first().size, 1234);
        QCOMPARE(fake.badSignatures, 0);
        QCOMPARE(fake.ssoCookies, (QList<QByteArray>{FakeTianyi::kCookie, FakeTianyi::kCookie}));
        QVERIFY(!res.items.first().headers.contains("Cookie"));   // the direct link is signed; the login stays home

        const ResolveResult gone = await(r->resolve(QUrl("https://cloud.189.cn/web/share?code=nope"), {{"Cookie", FakeTianyi::kCookie}}));
        QVERIFY2(gone.error.contains("分享不存在"), qPrintable(gone.error));
        QVERIFY(!gone.needsLogin);
    }

    void tianyiFolderWithAccessCode()
    {
        FakeTianyi fake(server);
        QVERIFY(host->configure("hx.tianyi", {{"webBase", server.url("")}, {"apiBase", server.url("")}}));
        Resolver *r = registry.resolver("hx.tianyi");
        const QHash<QString, QString> login{{"Cookie", FakeTianyi::kCookie}};
        ResolveResult res = await(r->resolve(QUrl("https://cloud.189.cn/t/dirB"), login));
        QVERIFY2(res.error.contains("访问码"), qPrintable(res.error));
        res = await(r->resolve(QUrl("https://cloud.189.cn/t/dirB?pwd=zzzz"), login));
        QVERIFY2(res.error.contains("访问码不对"), qPrintable(res.error));

        res = await(r->resolve(QUrl("https://cloud.189.cn/t/dirB?pwd=ab12"), login), 20000);
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(res.items.size(), 102);
        QCOMPARE(res.items.first().title, QStringLiteral("合集_第1期/part000.rar"));
        QCOMPARE(res.items.at(99).title, QStringLiteral("合集_第1期/sub_dir/inner.txt"));
        QCOMPARE(res.items.last().title, QStringLiteral("合集_第1期/part100.rar"));
        QCOMPARE(res.items.last().url, server.url("/cdn/p100?s=22&sig=1"));
        QCOMPARE(res.items.at(99).size, 5);
        QCOMPARE(res.items.first().extra.value("md5").toString(), "MD5-p0");
        QCOMPARE(res.items.first().extra.value("share.code").toString(), "ab12");
        QCOMPARE(res.items.first().extra.value("group.name").toString(), QStringLiteral("合集_第1期"));
        QCOMPARE(fake.badSignatures, 0);
    }

    void tianyiRefreshesTokenThenFallsBackToCookie()
    {
        FakeTianyi fake(server);
        QVERIFY(host->configure("hx.tianyi", {{"webBase", server.url("")}, {"apiBase", server.url("")},
                                              {"cookie", FakeTianyi::kCookie}}));   // the settings cookie when core gives none
        Resolver *r = registry.resolver("hx.tianyi");
        // A cached token that went stale: one fresh ssoH5 round, then the link
        fake.expireFirstTokens = 1000;
        ResolveResult res = await(r->resolve(QUrl("https://cloud.189.cn/t/fileA"), {}));
        QVERIFY2(res.needsLogin, qPrintable(res.error));
        QVERIFY2(res.error.contains("登录"), qPrintable(res.error));
        fake.expireFirstTokens = fake.tokenIssued;   // every token so far is dead, the next one works
        res = await(r->resolve(QUrl("https://cloud.189.cn/t/fileA"), {}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(res.items.first().url, server.url("/cdn/f1?s=11&sig=1"));

        // No accessToken from ssoH5 at all: the web endpoint with the cookie
        fake.ssoGivesToken = false;
        res = await(r->resolve(QUrl("https://cloud.189.cn/t/fileA"), {{"Cookie", "COOKIE_LOGIN_USER=other"}}));
        QVERIFY(res.needsLogin);   // that cookie is not logged in
        // The token cached for this cookie is tried first; once it fails a fresh one is asked for, none comes,
        // and the cookie path answers
        fake.expireFirstTokens = 1000;
        res = await(r->resolve(QUrl("https://cloud.189.cn/t/fileA"), {{"Cookie", FakeTianyi::kCookie}}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(res.items.first().url, server.url("/web/f1"));
    }

    // Real share, anonymous: resolve, turn the first folder entry into its link, then read 1 byte of the file
    void lanzouLive()
    {
        const QString url = qEnvironmentVariable("HXIDM_LIVE_LANZOU");
        if (url.isEmpty())
            QSKIP("set HXIDM_LIVE_LANZOU=<share url> to resolve a real 蓝奏云 share");
        const ResolveResult res = await(registry.resolver("hx.lanzou")->resolve(QUrl(url), {}), 15000);
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QVERIFY(!res.items.isEmpty());
        for (const ResolvedItem &i : res.items)
            qInfo().noquote() << "live item:" << i.title << i.extra.value("sizeText").toString();
        TaskSpec spec;
        spec.source = res.items.first().url;
        spec.headers = res.items.first().headers;
        if (Accelerator *acc = registry.accelerator("hx.lanzou"); acc->applies(spec))
            spec = await(acc->accelerate(spec), 15000);
        QVERIFY2(!spec.source.contains("lanzou"), qPrintable(spec.source));
        qInfo().noquote() << "live link host:" << QUrl(spec.source).host();

        QNetworkAccessManager nam;
        QNetworkRequest req{QUrl(spec.source)};
        for (auto it = spec.headers.begin(); it != spec.headers.end(); ++it)
            req.setRawHeader(it.key().toUtf8(), it.value().toUtf8());
        req.setRawHeader("Range", "bytes=0-0");
        QNetworkReply *reply = nam.get(req);
        QTRY_VERIFY_WITH_TIMEOUT(reply->isFinished(), 15000);
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        qInfo().noquote() << "live GET Range 0-0:" << status << reply->rawHeader("Content-Type")
                          << reply->rawHeader("Content-Range") << QString::fromUtf8(reply->rawHeader("Content-Disposition"));
        QVERIFY(status == 206 || status == 200);
        QVERIFY(!reply->rawHeader("Content-Type").startsWith("text/html"));
        delete reply;
    }
};

QTEST_MAIN(TestNetdisk)
#include "tst_netdisk.moc"
