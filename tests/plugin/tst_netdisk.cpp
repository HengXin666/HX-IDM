// Script netdisk resolvers against local fake servers, and the hx.fetch options they rely on.
#include "testhttpserver.h"
#include "testregistry.h"

#include "plugin/pluginhost.h"
#include "testdata.h"

#include <QJsonDocument>
#include <QJsonObject>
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
        for (const char *id : {"t.fetch"}) {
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
};

QTEST_MAIN(TestNetdisk)
#include "tst_netdisk.moc"
