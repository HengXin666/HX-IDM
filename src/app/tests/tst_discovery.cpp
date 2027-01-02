// 浏览器 page logic (#32) against a local HTTP site and a synthetic Firefox profile: scanPage on a page shaped like a
// real article (file links, video, a netdisk share with its 提取码, a magnet), PageDiscovery fetching with the
// browser's cookie and sizing files with HEAD, a matching site resolver's items and links, a tab that is itself a
// file, and BrowserModel's tabs, de-dup (a task, a file in the folder, another tab) and 下载所选. The UI thread is
// never blocked: everything finishes through the event loop while a timer keeps ticking.
#include "BrowserModel.h"
#include "AppSettings.h"
#include "PageDiscovery.h"
#include "../../../tests/browser/profilefixture.h"
#include "../../../tests/plugin/testhttpserver.h"
#include "firefoxsession.h"

#include <core/core.h>

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace hxidm;
using namespace hxidm::app;
using K = Downloadable::Kind;

namespace {
// A site resolver like the mikuclub one: article pages /post/<n> give their download points (needs the cookie).
class SiteResolver : public Resolver {
public:
    QList<QHash<QString, QString>> seen;
    QString id() const override { return "site"; }
    QString name() const override { return "测试站"; }
    bool matches(const QUrl &u) const override { return u.path().startsWith(QLatin1String("/post/")); }
    QFuture<ResolveResult> resolve(const QUrl &url, const QHash<QString, QString> &headers) override
    {
        seen.append(headers);
        ResolveResult r;
        if (!headers.value(QStringLiteral("Cookie")).contains(QLatin1String("sid=")))
            return QtFuture::makeReadyValueFuture(ResolveResult{{}, QStringLiteral("在火狐里登录后重试"), true});
        ResolvedItem a{QStringLiteral("文章/part1.rar"), QStringLiteral("https://pan.quark.cn/s/abc123?pwd=x1y2"), 1000};
        a.extra.insert(QStringLiteral("share.code"), QStringLiteral("x1y2"));
        ResolvedItem b{QStringLiteral("文章/direct.zip"), url.resolved(QUrl(QStringLiteral("/files/direct.zip"))).toString(), 2000};
        r.items = {a, b};
        return QtFuture::makeReadyValueFuture(r);
    }
};

// A catch-all page sniffer (negative priority): it must not be asked, scanPage does its job
class CatchAll : public Resolver {
public:
    int asked = 0;
    QString id() const override { return "all"; }
    QString name() const override { return "all"; }
    int priority() const override { return -100; }
    bool matches(const QUrl &) const override { return true; }
    QFuture<ResolveResult> resolve(const QUrl &, const QHash<QString, QString> &) override
    {
        ++asked;
        return QtFuture::makeReadyValueFuture(ResolveResult{});
    }
};

QByteArray articleHtml(const QString &base)
{
    return QString::fromUtf8(
        "<!doctype html><html><head><meta charset=\"utf-8\"><title>测试文章 &amp; 资源</title>\n"
        "<meta property=\"og:video\" content=\"%1/media/trailer.mp4\"></head><body>\n"
        "<a href=\"/files/album.zip\">专辑 下载</a>\n"
        "<a href='files/manual.pdf'>说明书</a>\n"
        "<a href=\"/files/album.zip#again\">same file again</a>\n"
        "<p>链接：<a href=\"https://pan.baidu.com/s/1AbC-dEf\">https://pan.baidu.com/s/1AbC-dEf</a> 提取码：k9m2</p>\n"
        "<p>夸克 https://pan.quark.cn/s/abc123 密码: x1y2 解压密码: nope</p>\n"
        "<a href=\"https://pan.baidu.com/\">百度网盘首页</a>\n"
        "<a href=\"magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567&amp;dn=Show.S01E01.mkv\">磁力</a>\n"
        "<video controls><source src=\"/media/clip.webm\" type=\"video/webm\"></video>\n"
        "<script>var cfg = {\"hls\":\"https:\\/\\/cdn.example\\/live\\/index.m3u8\",\"label\":\"clip.mp4\"};</script>\n"
        "<a href=\"/post/2\">下一篇</a><a href=\"/about\">关于</a><a href=\"mailto:a@b.c\">mail</a><a href=\"javascript:void(0)\">x</a>\n"
        "</body></html>").arg(base).toUtf8();
}

template<class T>
const Downloadable *findItem(const QList<Downloadable> &items, T pred)
{
    for (const auto &d : items)
        if (pred(d))
            return &d;
    return nullptr;
}
} // namespace

class TstDiscovery : public QObject {
    Q_OBJECT
private:
    QTemporaryDir home;
    std::unique_ptr<ProfileFixture> fx;
    browser::FirefoxSession session;
    TestHttpServer server;
    QByteArray cookie;

private slots:
    void initTestCase()
    {
        fx = std::make_unique<ProfileFixture>(home.path());
        fx->writeCookies({{QStringLiteral("127.0.0.1"), QStringLiteral("sid"), QStringLiteral("s3cr3t")}});
        fx->writeSession(ProfileFixture::sessionJson({{{server.url("/article"), QStringLiteral("测试文章")},
                                                        {server.url("/post/7"), QStringLiteral("文章 7")},
                                                        {server.url("/files/tab.zip"), QStringLiteral("tab.zip")}}}));
        browser::SessionSettings s;
        s.home = home.path();
        session.setSettings(s);
        cookie = session.cookieHeaderFor(QUrl(server.url("/"))).toUtf8();
        QCOMPARE(cookie, QByteArray("sid=s3cr3t"));

        const QByteArray html = articleHtml(server.url(QString()));
        server.route("/article", TestRoute{200, "text/html; charset=utf-8", html, cookie});
        server.route("/post/7", TestRoute{200, "text/html", "<html><title>文章 7</title><a href=\"/files/album.zip\">album</a></html>", cookie});
        server.route("/files/album.zip", TestRoute{200, "application/zip", QByteArray(12345, 'z'), cookie});
        server.route("/files/manual.pdf", TestRoute{200, "application/pdf", QByteArray(777, 'p'), cookie});
        server.route("/files/tab.zip", TestRoute{200, "application/zip", QByteArray(4321, 't'), cookie});
        server.route("/redirect", TestRoute{404, "text/plain", "", {}});
    }

    void scanPagePure()
    {
        QString title;
        const QUrl base(QStringLiteral("https://site.example/dir/article"));
        const auto items = scanPage(QString::fromUtf8(articleHtml(QStringLiteral("https://site.example"))), base, &title);
        QCOMPARE(title, QStringLiteral("测试文章 & 资源"));
        const auto album = findItem(items, [](auto &d) { return d.url.endsWith(QLatin1String("/files/album.zip")); });
        QVERIFY(album);
        QCOMPARE(album->kind, K::File);
        QCOMPARE(album->title, QStringLiteral("专辑 下载"));
        QCOMPARE(album->fileName, QStringLiteral("album.zip"));
        QCOMPARE(std::count_if(items.begin(), items.end(), [](auto &d) { return d.url.contains(QLatin1String("album.zip")); }), 1);
        QVERIFY(findItem(items, [](auto &d) { return d.url == QLatin1String("https://site.example/dir/files/manual.pdf"); }));
        const auto baidu = findItem(items, [](auto &d) { return d.url.contains(QLatin1String("pan.baidu.com/s/1AbC")); });
        QVERIFY(baidu);
        QCOMPARE(baidu->kind, K::Netdisk);
        QCOMPARE(baidu->provider, QStringLiteral("百度网盘"));
        QCOMPARE(baidu->code, QStringLiteral("k9m2"));
        const auto quark = findItem(items, [](auto &d) { return d.url.contains(QLatin1String("pan.quark.cn/s/abc123")); });
        QVERIFY(quark);
        QCOMPARE(quark->code, QStringLiteral("x1y2"));   // not the 解压密码 after it
        QVERIFY(!findItem(items, [](auto &d) { return d.kind == K::Netdisk && d.url == QLatin1String("https://pan.baidu.com/"); }));
        const auto magnet = findItem(items, [](auto &d) { return d.kind == K::Magnet; });
        QVERIFY(magnet);
        QCOMPARE(magnet->title, QStringLiteral("磁力"));
        QVERIFY(findItem(items, [](auto &d) { return d.kind == K::Media && d.url.endsWith(QLatin1String("/media/clip.webm")); }));
        QVERIFY(findItem(items, [](auto &d) { return d.kind == K::Media && d.url.endsWith(QLatin1String("/media/trailer.mp4")); }));
        QVERIFY(findItem(items, [](auto &d) { return d.kind == K::Media && d.url == QLatin1String("https://cdn.example/live/index.m3u8"); }));
        QVERIFY(!findItem(items, [](auto &d) { return d.url.endsWith(QLatin1String("/clip.mp4")); }));   // a label, not a link
        QVERIFY(findItem(items, [](auto &d) { return d.kind == K::Link && d.url.endsWith(QLatin1String("/post/2")); }));
        QVERIFY(!findItem(items, [](auto &d) { return d.url.startsWith(QLatin1String("mailto")) || d.url.startsWith(QLatin1String("javascript")); }));
    }

    void discoverWithCookieAndSizes()
    {
        RegistryHolder reg;
        SiteResolver site;
        CatchAll all;
        reg.r.addResolver(&site);
        reg.r.addResolver(&all);
        reg.r.addCookieSource(&session);
        server.requests.clear();

        PageDiscovery d(reg.r);
        QSignalSpy done(&d, &PageDiscovery::finished);
        d.run(QUrl(server.url("/article")));
        QCOMPARE(done.size(), 0);   // run() only starts it: cookie lookup, fetch and scan finish through the event loop
        QVERIFY(done.wait(10000));
        const PageScan scan = done.first().first().value<PageScan>();
        QVERIFY2(scan.error.isEmpty(), qPrintable(scan.error));
        QVERIFY(scan.sentCookie);
        QCOMPARE(scan.title, QStringLiteral("测试文章 & 资源"));
        QCOMPARE(all.asked, 0);
        for (const TestRequest &r : server.requests)
            QCOMPARE(r.headers.value("cookie"), cookie);   // the page and the HEADs
        const auto album = findItem(scan.items, [](auto &i) { return i.url.endsWith(QLatin1String("/files/album.zip")); });
        QVERIFY(album);
        QCOMPARE(album->size, 12345);
        QCOMPARE(findItem(scan.items, [](auto &i) { return i.url.endsWith(QLatin1String("manual.pdf")); })->size, 777);
        QVERIFY(std::any_of(server.requests.begin(), server.requests.end(), [](auto &r) { return r.method == "HEAD"; }));
        // /post/2 is a page the site resolver takes; /about is nothing
        const auto next = findItem(scan.items, [](auto &i) { return i.url.endsWith(QLatin1String("/post/2")); });
        QVERIFY(next);
        QCOMPARE(next->kind, K::SitePage);
        QCOMPARE(next->provider, QStringLiteral("测试站"));
        QVERIFY(!findItem(scan.items, [](auto &i) { return i.kind == K::Link; }));
        qInfo("discovered %lld items in %lld ms", qint64(scan.items.size()), scan.elapsedMs);
    }

    void siteResolverItems()
    {
        RegistryHolder reg;
        SiteResolver site;
        reg.r.addResolver(&site);
        reg.r.addCookieSource(&session);
        PageDiscovery d(reg.r);
        d.setProbeSizes(false);
        QSignalSpy done(&d, &PageDiscovery::finished);
        d.run(QUrl(server.url("/post/7")));
        QVERIFY(done.wait(10000));
        const PageScan scan = done.first().first().value<PageScan>();
        QCOMPARE(site.seen.size(), 1);
        QCOMPARE(site.seen.first().value(QStringLiteral("Cookie")).toUtf8(), cookie);
        QCOMPARE(scan.items.size(), 3);   // the two download points, then the page's own link
        QCOMPARE(scan.items[0].kind, K::Site);
        QCOMPARE(scan.items[0].siteIndex, 0);
        QCOMPARE(scan.items[0].code, QStringLiteral("x1y2"));
        QCOMPARE(scan.items[1].siteIndex, 1);
        QCOMPARE(scan.items[2].kind, K::File);

        // without a login the resolver's answer is shown, and the page still lists what it has
        RegistryHolder anon;
        anon.r.addResolver(&site);
        PageDiscovery d2(anon.r);
        d2.setProbeSizes(false);
        QSignalSpy done2(&d2, &PageDiscovery::finished);
        d2.run(QUrl(server.url("/post/7")));
        QVERIFY(done2.wait(10000));
        const PageScan s2 = done2.first().first().value<PageScan>();
        QVERIFY(s2.needsLogin);
        QVERIFY2(s2.siteError.contains(QStringLiteral("登录")), qPrintable(s2.siteError));
        QVERIFY(!s2.sentCookie);
        QCOMPARE(s2.error, QStringLiteral("HTTP 403"));
    }

    void tabThatIsAFile()
    {
        RegistryHolder reg;
        reg.r.addCookieSource(&session);
        PageDiscovery d(reg.r);
        QSignalSpy done(&d, &PageDiscovery::finished);
        d.run(QUrl(server.url("/files/tab.zip")));
        QVERIFY(done.wait(10000));
        const PageScan scan = done.first().first().value<PageScan>();
        QVERIFY(scan.pageIsFile);
        QCOMPARE(scan.items.size(), 1);
        QCOMPARE(scan.items[0].fileName, QStringLiteral("tab.zip"));
        QCOMPARE(scan.items[0].size, 4321);
    }

    void modelTabsDedupAndDownload()
    {
        QTemporaryDir data, save;
        QFile existing(save.filePath(QStringLiteral("manual.pdf")));   // same name and size: already here
        QVERIFY(existing.open(QIODevice::WriteOnly));
        existing.write(QByteArray(777, 'p'));
        existing.close();
        AppSettings settings(data.filePath(QStringLiteral("s.ini")), nullptr);
        settings.setValue(QStringLiteral("download/dir"), save.path());
        core::TaskManagerOptions o;
        o.dataDir = data.path();
        auto tm = core::makeTaskManagerImpl(std::move(o));
        SiteResolver site;
        tm->registry().addResolver(&site);
        tm->registry().addCookieSource(&session);
        TaskSpec already;   // a task for the pdf's sibling exists: the baidu share
        already.source = QStringLiteral("https://pan.baidu.com/s/1AbC-dEf");
        already.saveDir = save.path();
        tm->add(already);

        BrowserModel model(tm.get(), &settings);
        QVERIFY(model.available());
        QSignalSpy tabs(&model, &BrowserModel::tabsLoaded);
        model.refreshTabs();
        QTRY_COMPARE_WITH_TIMEOUT(tabs.size(), 1, 5000);   // may already have come: a finished future calls back at once
        QCOMPARE(model.tabs().size(), 3);
        QVERIFY(model.tabsMs() >= 0);
        QSignalSpy pages(&model, &BrowserModel::pageDone);
        model.discover({});
        QTRY_COMPARE_WITH_TIMEOUT(pages.size(), 3, 15000);
        QVERIFY(!model.busy());

        const auto itemWhere = [&](auto pred) {
            for (const QVariant &v : model.items()) {
                const QVariantMap m = v.toMap();
                if (pred(m))
                    return m;
            }
            return QVariantMap();
        };
        const QString article = server.url("/article"), post = server.url("/post/7");
        const auto of = [&](const QString &tab, const QString &tail) {
            return itemWhere([&](const QVariantMap &m) { return m["tab"] == tab && m["url"].toString().contains(tail); });
        };
        QCOMPARE(of(article, "album.zip")["status"].toString(), QStringLiteral("new"));
        QCOMPARE(of(post, "album.zip")["status"].toString(), QStringLiteral("dup"));          // another tab has it
        QCOMPARE(of(article, "manual.pdf")["status"].toString(), QStringLiteral("exists"));   // same name + size here
        QCOMPARE(of(article, "pan.baidu.com")["status"].toString(), QStringLiteral("task"));
        QCOMPARE(of(article, "pan.quark.cn")["code"].toString(), QStringLiteral("x1y2"));
        const QVariantList listed = model.items();   // nothing is checked until the user checks it
        QVERIFY(std::all_of(listed.begin(), listed.end(), [](const QVariant &v) { return !v.toMap()["checked"].toBool(); }));

        // 全选 takes only the new ones; then the checked ones become tasks: files with the page as Referer, the
        // share with its code, the site's pick as one task of the page with wantedFiles
        model.checkAll(article, true);
        QVERIFY(!of(article, "manual.pdf")["checked"].toBool());
        QVERIFY(of(article, "album.zip")["checked"].toBool());
        model.checkAll(QString(), false);
        QCOMPARE(model.checkedCount(), 0);
        model.setChecked(of(article, "album.zip")["key"].toString(), true);
        model.setChecked(of(article, "pan.quark.cn")["key"].toString(), true);
        const QString siteZip = itemWhere([&](const QVariantMap &m) { return m["tab"] == post && m["kind"] == "site" && m["url"].toString().contains("direct.zip"); })["key"].toString();
        QVERIFY(!siteZip.isEmpty());
        model.setChecked(siteZip, true);
        QCOMPARE(model.checkedCount(), 3);
        const int before = int(tm->tasks().size());
        QCOMPARE(model.downloadChecked(), 3);
        QCOMPARE(int(tm->tasks().size()), before + 3);
        QCOMPARE(model.checkedCount(), 0);
        bool sawFile = false, sawShare = false, sawSite = false;
        for (const TaskSnapshot &t : tm->tasks()) {
            if (t.spec.source.endsWith(QLatin1String("/files/album.zip"))) {
                sawFile = true;
                QCOMPARE(t.spec.headers.value(QStringLiteral("Referer")), article);
                QCOMPARE(t.spec.saveDir, save.path());
            } else if (t.spec.source.startsWith(QLatin1String("https://pan.quark.cn/s/abc123"))) {
                sawShare = t.spec.source.contains(QLatin1String("pwd=x1y2"));
            } else if (t.spec.source == post) {
                sawSite = t.spec.options.value(QStringLiteral("wantedFiles")).toList() == QVariantList{1};
            }
        }
        QVERIFY(sawFile);
        QVERIFY(sawShare);
        QVERIFY(sawSite);
        QCOMPARE(of(article, "album.zip")["status"].toString(), QStringLiteral("task"));
    }

private:
    struct RegistryHolder {
        core::RegistryImpl r;
    };
};

QTEST_GUILESS_MAIN(TstDiscovery)
#include "tst_discovery.moc"
