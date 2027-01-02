// hx.mikuclub (plugins/mikuclub): article download points, login detection, list pages, against a local fake site.
#include "testdata.h"
#include "testhttpserver.h"
#include "testmikuclub.h"
#include "testregistry.h"

#include "plugin/pluginhost.h"

#include <QTest>

using namespace hxidm;
using namespace hxidm::plugin;
using namespace testdata;

class TestMikuClub : public QObject {
    Q_OBJECT

private:
    TestHttpServer server;
    TestRegistry registry;
    MemoryPluginSettingsStore store;
    std::unique_ptr<PluginHost> host;
    std::unique_ptr<FakeMikuClub> site;

    Resolver *mikuclub() const
    {
        for (Resolver *r : registry.resolversFor(QUrl("https://www.mikuclub.uk/1234567"))) {
            if (r->id() == "hx.mikuclub")
                return r;
        }
        return nullptr;
    }
    QByteArray lastCookieFor(const QByteArray &path) const
    {
        for (qsizetype i = server.requests.size() - 1; i >= 0; --i) {
            if (server.requests[i].target.startsWith(path))
                return server.requests[i].headers.value("cookie");
        }
        return "<none>";
    }

private slots:
    void initTestCase()
    {
        QVERIFY(server.isListening());
        site = std::make_unique<FakeMikuClub>(server);
        host = std::make_unique<PluginHost>(registry, QStringList{QStringLiteral(HXIDM_SOURCE_PLUGINS)}, store);
        host->loadAll();
        const PluginRecord *rec = record(host->plugins(), "hx.mikuclub");
        QVERIFY(rec);
        QVERIFY2(rec->error.isEmpty(), qPrintable(rec->error));
        QVERIFY(mikuclub());
    }

    void matchesSiteUrls()
    {
        const auto takes = [this](const char *url) {
            for (Resolver *r : registry.resolversFor(QUrl(QString::fromUtf8(url)))) {
                if (r->id() == "hx.mikuclub")
                    return true;
            }
            return false;
        };
        for (const char *url : {"https://www.mikuclub.uk/1234567", "https://mikuclub.uk/1234567/", "https://www.mikuclub.win/42",
                                "http://www.mikuclub.cc/1234567?utm=1#download", "https://www.mikuclub.uk/recent",
                                "https://www.mikuclub.uk/photo/acg-image", "https://www.mikuclub.uk/cos"})
            QVERIFY2(takes(url), url);
        for (const char *url : {"https://www.example.com/1234567", "https://www.mikuclub.uk/wp-json/utils/v2/post_list",
                                "https://www.mikuclub.uk/forums/topicid/5778", "https://www.mikuclub.uk/wp-content/a.webp",
                                "https://www.mikuclub.uk/1234567/comment-page-2", "https://notmikuclub.uk/1"})
            QVERIFY2(!takes(url), url);
        // A site resolver goes before the catch-all page sniffer
        const QList<Resolver *> order = registry.resolversFor(QUrl("https://www.mikuclub.uk/1234567"));
        QVERIFY(!order.isEmpty());
        QCOMPARE(order.first()->id(), "hx.mikuclub");
    }

    void articleGivesDownloadPoints()
    {
        const QString page = server.url("/1234567");
        const ResolveResult res = await(mikuclub()->resolve(QUrl(page), {{"Cookie", FakeMikuClub::kCookie}}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QVERIFY(!res.needsLogin);
        QCOMPARE(lastCookieFor("/1234567"), QByteArray(FakeMikuClub::kCookie));

        QStringList titles, urls;
        for (const ResolvedItem &i : res.items) {
            titles << i.title;
            urls << i.url;
        }
        const QString group = QStringLiteral("测试_合集_第1期 & 样例 【10P】");
        QCOMPARE(titles, (QStringList{"下载点1 · 百度网盘", "下载点2 · 夸克网盘", group + "/pack.part1.rar",
                                      group + "/合集.zip", "正文链接1 · 阿里云盘", "正文链接2"}));
        QCOMPARE(urls, (QStringList{"https://pan.baidu.com/s/1TestShareAAAA?pwd=ab12",   // already carries its code
                                    "https://pan.quark.cn/s/0123456789ab?pwd=qk99",
                                    server.url("/files/pack.part1.rar"),
                                    "https://cdn.example.net/dl/%E5%90%88%E9%9B%86.zip?sig=1",
                                    "https://www.alipan.com/s/TestAli123?pwd=x7y8",
                                    "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567&dn=test"}));

        for (const ResolvedItem &i : res.items)
            QCOMPARE(i.extra.value("group.name").toString(), group);

        const ResolvedItem &baidu = res.items[0];
        QCOMPARE(baidu.extra.value("share.code").toString(), "ab12");
        QCOMPARE(baidu.extra.value("unpack.password").toString(), "unzip.example");
        QCOMPARE(baidu.extra.value("kind").toString(), "netdisk");
        QCOMPARE(baidu.extra.value("netdisk").toString(), "baidu");
        QVERIFY(baidu.headers.isEmpty());   // the site cookie never goes to a netdisk

        const ResolvedItem &quark = res.items[1];
        QCOMPARE(quark.extra.value("share.code").toString(), "qk99");
        QCOMPARE(quark.extra.value("unpack.password").toString(), QStringLiteral("unzip.example\n第二个密码"));
        QCOMPARE(quark.extra.value("info").toString(), QStringLiteral("备用 {点} \"引号\"};"));

        const ResolvedItem &sameHost = res.items[2];
        QCOMPARE(sameHost.extra.value("kind").toString(), "direct");
        QCOMPARE(sameHost.headers.value("Cookie"), FakeMikuClub::kCookie);
        QCOMPARE(sameHost.headers.value("Referer"), page);
        QVERIFY(!sameHost.extra.contains("unpack.password"));
        QVERIFY(!sameHost.extra.contains("share.code"));

        const ResolvedItem &foreign = res.items[3];
        QVERIFY(!foreign.headers.contains("Cookie"));
        QCOMPARE(foreign.headers.value("Referer"), page);
        QCOMPARE(foreign.extra.value("unpack.password").toString(), "p3");
        QCOMPARE(foreign.extra.value("status").toString(), "is_not_valid");

        QCOMPARE(res.items[4].extra.value("share.code").toString(), "x7y8");
        QCOMPARE(res.items[5].extra.value("kind").toString(), "link");
    }

    void noCookieNeedsLogin()
    {
        const int before = int(server.requests.size());
        const ResolveResult res = await(mikuclub()->resolve(QUrl(server.url("/1234567")), {}));
        QVERIFY(res.needsLogin);
        QVERIFY(res.items.isEmpty());
        QVERIFY2(res.error.contains("在火狐里登录终音社后重试"), qPrintable(res.error));
        QCOMPARE(int(server.requests.size()), before);   // nothing to ask the site without a login
    }

    void loggedOutPageNeedsLogin()
    {
        const ResolveResult res = await(mikuclub()->resolve(QUrl(server.url("/1234567")), {{"Cookie", FakeMikuClub::kExpiredCookie}}));
        QCOMPARE(lastCookieFor("/1234567"), QByteArray(FakeMikuClub::kExpiredCookie));
        QVERIFY(res.needsLogin);
        QVERIFY(res.items.isEmpty());
        QVERIFY2(res.error.contains("在火狐里登录终音社后重试"), qPrintable(res.error));
    }

    void missingArticleAndNoDownloads()
    {
        ResolveResult res = await(mikuclub()->resolve(QUrl(server.url("/1000001")), {{"Cookie", FakeMikuClub::kCookie}}));
        QVERIFY(!res.needsLogin);
        QVERIFY2(res.error.contains("文章不存在"), qPrintable(res.error));

        res = await(mikuclub()->resolve(QUrl(server.url("/1000002")), {{"Cookie", FakeMikuClub::kCookie}}));
        QVERIFY(!res.needsLogin);
        QVERIFY(res.items.isEmpty());
        QVERIFY2(res.error.contains("没有下载点"), qPrintable(res.error));
    }

    void listPageGivesArticles()
    {
        site->listQueries.clear();
        const ResolveResult res = await(mikuclub()->resolve(QUrl(server.url("/recent")), {{"Cookie", FakeMikuClub::kCookie}}));
        QVERIFY2(res.error.isEmpty(), qPrintable(res.error));
        QCOMPARE(site->listQueries.size(), 1);
        const QByteArray q = site->listQueries.first();
        QVERIFY2(q.contains("paged=1"), q.constData());
        QVERIFY2(q.contains("pagename=recent"), q.constData());
        QVERIFY2(q.contains("category__not_in%5B%5D=44&category__not_in%5B%5D=45"), q.constData());
        QCOMPARE(lastCookieFor("/wp-json/utils/v2/post_list"), QByteArray(FakeMikuClub::kCookie));

        QStringList titles, urls;
        for (const ResolvedItem &i : res.items) {
            titles << i.title;
            urls << i.url;
            QCOMPARE(i.extra.value("kind").toString(), "article");
        }
        QCOMPARE(titles, (QStringList{"合集 A & B", "合集 C"}));   // ad and duplicate dropped
        // Another mirror domain is moved onto the page's own host, where the login cookie is
        QCOMPARE(urls, (QStringList{server.url("/501"), server.url("/502")}));

        // Anonymous list pages work too (the site lists without a login)
        const ResolveResult anon = await(mikuclub()->resolve(QUrl(server.url("/recent")), {}));
        QCOMPARE(anon.items.size(), 2);
        // A stale session's nonce is refused: the list is asked again without it
        const ResolveResult stale = await(mikuclub()->resolve(QUrl(server.url("/recent")), {{"Cookie", FakeMikuClub::kExpiredCookie}}));
        QVERIFY2(stale.error.isEmpty(), qPrintable(stale.error));
        QCOMPARE(stale.items.size(), 2);
        QCOMPARE(lastCookieFor("/wp-json/utils/v2/post_list"), QByteArray());
    }

    void otherPagesLeaveItToOthers()
    {
        const ResolveResult res = await(mikuclub()->resolve(QUrl(server.url("/about")), {{"Cookie", FakeMikuClub::kCookie}}));
        QVERIFY(res.items.isEmpty());
        QVERIFY(res.error.isEmpty());
        QVERIFY(!res.needsLogin);
    }
};

QTEST_MAIN(TestMikuClub)
#include "tst_mikuclub.moc"
