// plugins/browser-session on synthetic Firefox profiles: mozLz4, profile discovery, tabs from the sessionstore,
// cookies from a copy of cookies.sqlite (+ -wal) and the sessionstore, browser matching rules, re-reading on change,
// the per-site opt-out, the plugin through PluginHost (a switched-off plugin gives nothing), and the time to list a
// 200-tab session.
#include "cookiejar.h"
#include "firefox.h"
#include "firefoxsession.h"
#include "profilefixture.h"
#include "../plugin/testregistry.h"

#include "plugin/pluginhost.h"

#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

using namespace hxidm;
using namespace hxidm::browser;

class TstBrowserSession : public QObject {
    Q_OBJECT
private:
    static qint64 now() { return QDateTime::currentSecsSinceEpoch(); }
    static QList<FixtureCookie> standardCookies()
    {
        return {
            {QStringLiteral(".example.com"), QStringLiteral("domain"), QStringLiteral("d1")},
            {QStringLiteral("www.example.com"), QStringLiteral("hostonly"), QStringLiteral("h1")},
            {QStringLiteral(".example.com"), QStringLiteral("deep"), QStringLiteral("p1"), QStringLiteral("/a")},
            {QStringLiteral(".example.com"), QStringLiteral("sec"), QStringLiteral("s1"), QStringLiteral("/"), now() + 3600, true},
            {QStringLiteral(".example.com"), QStringLiteral("old"), QStringLiteral("x"), QStringLiteral("/"), now() - 10},
            // Firefox 133+ writes expiry in milliseconds
            {QStringLiteral(".example.com"), QStringLiteral("ms"), QStringLiteral("m1"), QStringLiteral("/"), (now() + 3600) * 1000},
            {QStringLiteral(".example.com"), QStringLiteral("container"), QStringLiteral("c1"), QStringLiteral("/"), now() + 3600,
             false, QStringLiteral("^userContextId=2")},
            {QStringLiteral(".example.com"), QStringLiteral("sid"), QStringLiteral("fromdb")},
            {QStringLiteral(".other.org"), QStringLiteral("o"), QStringLiteral("o1")},
        };
    }
    static QStringList names(const QString &header)
    {
        QStringList out;
        for (const QString &p : header.split(QStringLiteral("; "), Qt::SkipEmptyParts))
            out << p.section(u'=', 0, 0);
        return out;
    }

private slots:
    void mozLz4RoundTrip()
    {
        const QByteArray json = "{\"windows\":[],\"x\":\"" + QByteArray(5000, 'a') + "\"}";
        const QByteArray file = encodeMozLz4(json);
        QVERIFY(file.startsWith(QByteArray("mozLz40\0", 8)));
        QVERIFY(file.size() < json.size());
        QCOMPARE(decodeMozLz4(file).value_or(QByteArray()), json);
        QVERIFY(!decodeMozLz4("mozLz41" + file.mid(7)));         // bad magic
        QVERIFY(!decodeMozLz4(file.left(file.size() - 4)));       // truncated block
        QVERIFY(!decodeMozLz4(QByteArray("short")));
    }

    void matchingRules()
    {
        QVERIFY(domainMatches(QStringLiteral(".example.com"), QStringLiteral("example.com")));
        QVERIFY(domainMatches(QStringLiteral(".example.com"), QStringLiteral("a.b.example.com")));
        QVERIFY(!domainMatches(QStringLiteral(".example.com"), QStringLiteral("badexample.com")));
        QVERIFY(domainMatches(QStringLiteral("www.example.com"), QStringLiteral("WWW.example.com")));
        QVERIFY(!domainMatches(QStringLiteral("www.example.com"), QStringLiteral("a.www.example.com")));
        QVERIFY(pathMatches(QStringLiteral("/"), QStringLiteral("/anything")));
        QVERIFY(pathMatches(QStringLiteral("/a"), QStringLiteral("/a")));
        QVERIFY(pathMatches(QStringLiteral("/a"), QStringLiteral("/a/b")));
        QVERIFY(!pathMatches(QStringLiteral("/a"), QStringLiteral("/ab")));
        QVERIFY(pathMatches(QStringLiteral("/a/"), QStringLiteral("/a/b")));
        QVERIFY(pathMatches(QStringLiteral("/"), QString()));
        QCOMPARE(normalizeExpiry(1'700'000'000), 1'700'000'000);
        QCOMPARE(normalizeExpiry(1'700'000'000'000LL), 1'700'000'000);
    }

    void jarOrderAndFilters()
    {
        CookieJar jar;
        jar.setCookies({{QStringLiteral(".example.com"), QStringLiteral("a"), QStringLiteral("1"), QStringLiteral("/"), 0, false, 2},
                        {QStringLiteral(".example.com"), QStringLiteral("b"), QStringLiteral("2"), QStringLiteral("/x"), 0, false, 5},
                        {QStringLiteral(".example.com"), QStringLiteral("c"), QStringLiteral("3"), QStringLiteral("/"), 0, false, 1},
                        {QStringLiteral(".example.com"), QStringLiteral("s"), QStringLiteral("4"), QStringLiteral("/"), 0, true, 0},
                        {QStringLiteral(".example.com"), QStringLiteral("a"), QStringLiteral("new"), QStringLiteral("/"), 0, false, 9}});
        QCOMPARE(jar.size(), 4);   // the later "a" replaced the first
        // longer path first, then older first; secure only on https
        QCOMPARE(jar.headerFor(QUrl(QStringLiteral("http://www.example.com/x/y"))), QStringLiteral("b=2; c=3; a=new"));
        QCOMPARE(jar.headerFor(QUrl(QStringLiteral("https://example.com/"))), QStringLiteral("s=4; c=3; a=new"));
        QCOMPARE(jar.headerFor(QUrl(QStringLiteral("ftp://example.com/"))), QString());
    }

    void profileDiscovery()
    {
        QTemporaryDir home;
        // an old-style root with a stale profile and the current ~/.config one named by [Install…]
        ProfileFixture old(home.path(), QStringLiteral(".mozilla/firefox"), QStringLiteral("zz99.default"), false);
        old.writeSession(ProfileFixture::sessionJson({{{QStringLiteral("https://old.example/"), QStringLiteral("old")}}}));
        ProfileFixture fx(home.path());
        QCOMPARE(findFirefoxProfile(firefoxRoots(home.path())), QDir::cleanPath(fx.dir));

        // no [Install…]: the profile with the newest session wins
        QTemporaryDir home2;
        ProfileFixture a(home2.path(), QStringLiteral(".mozilla/firefox"), QStringLiteral("aaaa.one"), false);
        ProfileFixture b(home2.path(), QStringLiteral(".var/app/org.mozilla.firefox/.mozilla/firefox"), QStringLiteral("bbbb.two"), false);
        a.writeSession(ProfileFixture::sessionJson({}));
        b.writeSession(ProfileFixture::sessionJson({}));
        a.touch(a.sessionPath(), -100);
        QCOMPARE(findFirefoxProfile(firefoxRoots(home2.path())), QDir::cleanPath(b.dir));
        a.touch(a.sessionPath(), 100);
        QCOMPARE(findFirefoxProfile(firefoxRoots(home2.path())), QDir::cleanPath(a.dir));

        QTemporaryDir empty;
        QCOMPARE(findFirefoxProfile(firefoxRoots(empty.path())), QString());
    }

    void sessionTabs()
    {
        const QByteArray json = ProfileFixture::sessionJson(
            {{{QStringLiteral("https://www.example.com/a"), QStringLiteral("A 页"), {QStringLiteral("https://www.example.com/")}},
              {QStringLiteral("about:blank"), QStringLiteral("new tab")},
              {QStringLiteral("https://b.example/x?y=1"), QStringLiteral("B")}},
             {{QStringLiteral("https://c.example/"), QStringLiteral("C")}}});
        const auto s = parseSession(json);
        QVERIFY(s);
        QCOMPARE(s->pages.size(), 3);   // about: and the private window dropped
        QCOMPARE(s->pages[0].url, QStringLiteral("https://www.example.com/a"));   // the current history entry
        QCOMPARE(s->pages[0].title, QStringLiteral("A 页"));
        QCOMPARE(s->pages[0].window, 0);
        QCOMPARE(s->pages[0].index, 0);
        QVERIFY(s->pages[0].active);
        QCOMPARE(s->pages[1].url, QStringLiteral("https://b.example/x?y=1"));
        QCOMPARE(s->pages[1].index, 1);
        QVERIFY(!s->pages[1].active);
        QCOMPARE(s->pages[2].window, 1);
        QVERIFY(!parseSession("not json"));
    }

    void cookiesFromProfile()
    {
        QTemporaryDir home;
        ProfileFixture fx(home.path());
        const FixtureCookie sessionSid{QStringLiteral(".example.com"), QStringLiteral("sid"), QStringLiteral("fromsession")};
        const FixtureCookie containerSession{QStringLiteral(".example.com"), QStringLiteral("cs"), QStringLiteral("z"),
                                             QStringLiteral("/"), 0, false, QStringLiteral("^userContextId=1")};
        fx.writeSession(ProfileFixture::sessionJson({{{QStringLiteral("https://www.example.com/a/b"), QStringLiteral("t")}}},
                                                    {sessionSid, containerSession}));
        fx.writeCookies(standardCookies());

        FirefoxSession s;
        SessionSettings settings;
        settings.home = home.path();
        s.setSettings(settings);
        QCOMPARE(s.profileDir(), QDir::cleanPath(fx.dir));
        QCOMPARE(s.openPages().size(), 1);

        const QString https = s.cookieHeaderFor(QUrl(QStringLiteral("https://www.example.com/a/b")));
        QCOMPARE(names(https).first(), QStringLiteral("deep"));   // the longest path first
        for (const char *n : {"domain", "hostonly", "deep", "sec", "ms", "sid"})
            QVERIFY2(names(https).contains(QLatin1String(n)), n);
        for (const char *n : {"old", "container", "cs", "o"})
            QVERIFY2(!names(https).contains(QLatin1String(n)), n);
        QVERIFY(https.contains(QLatin1String("sid=fromsession")));   // the session's value wins over the db's
        QVERIFY(!https.contains(QLatin1String("fromdb")));

        const QStringList http = names(s.cookieHeaderFor(QUrl(QStringLiteral("http://example.com/"))));
        QVERIFY(!http.contains(QLatin1String("sec")));
        QVERIFY(!http.contains(QLatin1String("hostonly")));
        QVERIFY(!http.contains(QLatin1String("deep")));
        QVERIFY(http.contains(QLatin1String("domain")));
        QCOMPARE(s.cookieHeaderFor(QUrl(QStringLiteral("https://nothing.test/"))), QString());

        // per-site opt-out, subdomains included
        settings.excludedSites = {QStringLiteral("example.com")};
        s.setSettings(settings);
        QCOMPARE(s.cookieHeaderFor(QUrl(QStringLiteral("https://www.example.com/a"))), QString());
        QVERIFY(!s.cookieHeaderFor(QUrl(QStringLiteral("https://x.other.org/"))).isEmpty());
        QCOMPARE(SessionSettings::fromJson(QJsonObject{{QStringLiteral("excludedSites"),
                                                        QStringLiteral(" .Bank.example, https://pay.example/x\n*.a.test")}})
                     .excludedSites,
                 (QStringList{QStringLiteral("bank.example"), QStringLiteral("pay.example"), QStringLiteral("a.test")}));
    }

    void rereadsOnChangeAndReadsWal()
    {
        QTemporaryDir home;
        ProfileFixture fx(home.path());
        fx.writeSession(ProfileFixture::sessionJson({{{QStringLiteral("https://one.example/"), QStringLiteral("1")}}}));
        fx.writeCookies({{QStringLiteral(".example.com"), QStringLiteral("a"), QStringLiteral("1")}});
        FirefoxSession s;
        SessionSettings settings;
        settings.home = home.path();
        s.setSettings(settings);
        QCOMPARE(s.cookieHeaderFor(QUrl(QStringLiteral("https://example.com/"))), QStringLiteral("a=1"));
        QCOMPARE(s.openPages().size(), 1);

        // Firefox running: rows still in cookies.sqlite-wal, db file locked by it; we read our copy of both
        fx.writeCookies({{QStringLiteral(".example.com"), QStringLiteral("b"), QStringLiteral("2")}}, true);
        QVERIFY(QFileInfo(fx.dir + QStringLiteral("/cookies.sqlite-wal")).size() > 0);
        fx.touch(fx.dir + QStringLiteral("/cookies.sqlite-wal"), 5);
        fx.writeSession(ProfileFixture::sessionJson({{{QStringLiteral("https://one.example/"), QStringLiteral("1")},
                                                      {QStringLiteral("https://two.example/"), QStringLiteral("2")}}}));
        fx.touch(fx.sessionPath(), 5);
        // unchanged within the recheck window, then read again
        QCOMPARE(s.cookieHeaderFor(QUrl(QStringLiteral("https://example.com/"))), QStringLiteral("a=1"));
        QTest::qWait(int(FirefoxSession::kRecheck.count()) + 100);
        // a lookup never reads files itself: it serves the snapshot and a worker refreshes it
        QElapsedTimer t;
        t.start();
        const QString first = s.cookieHeaderFor(QUrl(QStringLiteral("https://example.com/")));
        QVERIFY2(t.elapsed() < 200, "the lookup waited for the refresh");
        QVERIFY(first == QStringLiteral("a=1") || first == QStringLiteral("b=2"));
        QTRY_COMPARE(s.cookieHeaderFor(QUrl(QStringLiteral("https://example.com/"))), QStringLiteral("b=2"));
        QCOMPARE(s.openPages().size(), 2);
        // the original db was only read
        QVERIFY(QFileInfo(fx.dir + QStringLiteral("/cookies.sqlite-wal")).size() > 0);
        fx.closeWal();
    }

    void pluginThroughHost()
    {
        QTemporaryDir home, plugins;
        ProfileFixture fx(home.path());
        fx.writeSession(ProfileFixture::sessionJson({{{QStringLiteral("https://www.example.com/"), QStringLiteral("t")}}}));
        fx.writeCookies({{QStringLiteral(".example.com"), QStringLiteral("a"), QStringLiteral("1")}});
        const QString lib = QStringLiteral(HXIDM_BUILT_PLUGINS "/libhxidm_browser_session.so");
        QVERIFY2(QFile::exists(lib), qPrintable(lib));
        QVERIFY(QFile::link(lib, plugins.filePath(QStringLiteral("libhxidm_browser_session.so"))));

        TestRegistry registry;
        plugin::MemoryPluginSettingsStore store;
        store.setSettings(QStringLiteral("hx.browser-session"), QJsonObject{{QStringLiteral("profile"), fx.dir}});
        plugin::PluginHost host(registry, {plugins.path()}, store);
        host.loadAll();
        QCOMPARE(host.plugins().size(), 1);
        QVERIFY2(host.plugins().first().error.isEmpty(), qPrintable(host.plugins().first().error));
        QCOMPARE(registry.cookieSources().size(), 1);
        const QUrl url(QStringLiteral("https://www.example.com/x"));
        QCOMPARE(cookieHeaderFor(registry, url), QStringLiteral("a=1"));
        QCOMPARE(registry.cookieSources().first()->openPages().size(), 1);
        // a Cookie the caller set is kept; otherwise the source's is added
        QCOMPARE(withCookieFor(registry, url, {{QStringLiteral("cookie"), QStringLiteral("mine=1")}}).value(QStringLiteral("cookie")),
                 QStringLiteral("mine=1"));
        QCOMPARE(withCookieFor(registry, url, {}).value(QStringLiteral("Cookie")), QStringLiteral("a=1"));
        QCOMPARE(cookieHeaderFor(registry, QUrl(QStringLiteral("magnet:?xt=urn:btih:00"))), QString());

        QVERIFY(host.setEnabled(QStringLiteral("hx.browser-session"), false));
        QCOMPARE(cookieHeaderFor(registry, url), QString());
        QVERIFY(registry.cookieSources().first()->openPages().isEmpty());
        QVERIFY(host.setEnabled(QStringLiteral("hx.browser-session"), true));
        host.configure(QStringLiteral("hx.browser-session"),
                       QJsonObject{{QStringLiteral("profile"), fx.dir}, {QStringLiteral("excludedSites"), QStringLiteral("example.com")}});
        QCOMPARE(cookieHeaderFor(registry, url), QString());
    }

    // Measure: listing 200 tabs (decode + parse a ~4 MB session) and the cookie lookup after it is cached.
    void twoHundredTabs()
    {
        QTemporaryDir home;
        ProfileFixture fx(home.path());
        QList<QList<FixtureTab>> windows(4);
        for (int i = 0; i < 200; ++i)
            windows[i % 4].append({QStringLiteral("https://site%1.example/page/%2").arg(i % 37).arg(i),
                                   QStringLiteral("标签页 %1").arg(i),
                                   {QStringLiteral("https://site.example/a"), QStringLiteral("https://site.example/b")}});
        const QByteArray json = ProfileFixture::sessionJson(windows, {}, 20000);
        fx.writeSession(json);
        QList<FixtureCookie> cookies;
        for (int i = 0; i < 3000; ++i)
            cookies.append({QStringLiteral(".site%1.example").arg(i % 300), QStringLiteral("c%1").arg(i), QStringLiteral("v")});
        fx.writeCookies(cookies);

        QElapsedTimer t;
        t.start();
        const auto parsed = readSessionFile(fx.sessionPath());
        const qint64 parseMs = t.elapsed();
        QVERIFY(parsed);
        QCOMPARE(parsed->pages.size(), 200);

        FirefoxSession s;
        SessionSettings settings;
        settings.home = home.path();
        s.setSettings(settings);
        t.restart();
        const QList<BrowserPage> pages = s.openPages();   // profile + session + 3000 cookies, first read
        const qint64 firstMs = t.elapsed();
        t.restart();
        QString h;
        for (int i = 0; i < 200; ++i)
            h = s.cookieHeaderFor(QUrl(pages[i].url));
        const qint64 lookupMs = t.elapsed();
        QCOMPARE(pages.size(), 200);
        QVERIFY(!h.isEmpty());
        qInfo("200 tabs: session %.1f MB -> parse %lld ms; first openPages (with 3000 cookies) %lld ms; "
              "200 cookie lookups %lld ms", json.size() / 1048576.0, parseMs, firstMs, lookupMs);
        QVERIFY2(firstMs < 3000, "listing 200 tabs took too long");
    }
};

QTEST_GUILESS_MAIN(TstBrowserSession)
#include "tst_browsersession.moc"
