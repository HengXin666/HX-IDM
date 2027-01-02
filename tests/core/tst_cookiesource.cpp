// Core and CookieSource (#32): with a real Firefox-profile reader (plugins/browser-session on a synthetic profile)
// in the registry, a resolver gets the page's Cookie in resolve(headers) and the http engine sends it for the file,
// both checked by a local server that answers 403 without it. A Cookie the caller set wins; the looked-up one is
// never persisted in the task; a site switched off in the source's settings gets none.
#include "../browser/profilefixture.h"
#include "../plugin/testhttpserver.h"
#include "firefoxsession.h"
#include "http.h"

#include <core/core.h>

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPromise>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using namespace hxidm::core;
using namespace std::chrono_literals;

namespace {
// Fetches the page with the headers core gave it, like a site resolver does; each body line is a file url.
class FetchingResolver : public Resolver {
public:
    QList<QHash<QString, QString>> seen;
    QString id() const override { return "fetch"; }
    QString name() const override { return "Fetch"; }
    bool matches(const QUrl &u) const override { return u.path().startsWith("/page"); }
    QFuture<ResolveResult> resolve(const QUrl &url, const QHash<QString, QString> &headers) override
    {
        seen.append(headers);
        QNetworkRequest req(url);
        for (auto it = headers.begin(); it != headers.end(); ++it)
            req.setRawHeader(it.key().toUtf8(), it.value().toUtf8());
        QNetworkReply *reply = m_nam.get(req);
        auto promise = std::make_shared<QPromise<ResolveResult>>();
        promise->start();
        QObject::connect(reply, &QNetworkReply::finished, reply, [reply, promise] {
            reply->deleteLater();
            ResolveResult r;
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status != 200) {
                r.error = QStringLiteral("HTTP %1").arg(status);
                r.needsLogin = status == 403;
            } else {
                int n = 0;
                for (const QByteArray &line : reply->readAll().split('\n')) {
                    if (!line.trimmed().isEmpty())
                        r.items.append(ResolvedItem{QStringLiteral("f%1.bin").arg(++n), QString::fromUtf8(line.trimmed())});
                }
            }
            promise->addResult(r);
            promise->finish();
        });
        return promise->future();
    }

private:
    QNetworkAccessManager m_nam;
};

QByteArray cookieOf(const TestRequest &r) { return r.headers.value("cookie"); }
} // namespace

class TstCookieSource : public QObject {
    Q_OBJECT
private:
    QTemporaryDir home;
    std::unique_ptr<ProfileFixture> fx;
    browser::FirefoxSession session;
    TestHttpServer server;
    const QByteArray login = "sid=42; wordpress_logged_in=u%7Ctoken";   // equal paths: the older (session) one first

    std::unique_ptr<TaskManagerImpl> manager(const QString &dataDir)
    {
        TaskManagerOptions o;
        o.dataDir = dataDir;
        o.pollInterval = 20ms;
        return makeTaskManagerImpl(std::move(o));
    }

private slots:
    void initTestCase()
    {
        fx = std::make_unique<ProfileFixture>(home.path());
        fx->writeSession(ProfileFixture::sessionJson({}, {{QStringLiteral("127.0.0.1"), QStringLiteral("sid"), QStringLiteral("42")}}));
        fx->writeCookies({{QStringLiteral("127.0.0.1"), QStringLiteral("wordpress_logged_in"), QStringLiteral("u%7Ctoken"),
                           QStringLiteral("/"), QDateTime::currentSecsSinceEpoch() + 3600, false, QString(), 1},
                          {QStringLiteral(".elsewhere.test"), QStringLiteral("other"), QStringLiteral("no")}});
        browser::SessionSettings s;
        s.home = home.path();
        session.setSettings(s);
        QCOMPARE(session.cookieHeaderFor(QUrl(server.url("/page"))).toUtf8(), login);

        server.route("/page/one", TestRoute{200, "text/plain", server.url("/file/a").toUtf8(), login});
        server.route("/page/two", TestRoute{200, "text/plain", (server.url("/file/a") + u'\n' + server.url("/file/b")).toUtf8(), login});
        server.route("/file/a", TestRoute{200, "application/octet-stream", QByteArray(70000, 'a'), login});
        server.route("/file/b", TestRoute{200, "application/octet-stream", QByteArray(30000, 'b'), login});
    }

    void resolverAndJobGetTheBrowserCookie()
    {
        QTemporaryDir data, save;
        auto m = manager(data.path());
        auto engine = http::makeEngine();
        FetchingResolver resolver;
        m->registry().addEngine(engine.get());
        m->registry().addResolver(&resolver);
        m->registry().addCookieSource(&session);
        server.requests.clear();

        TaskSpec spec;
        spec.source = server.url("/page/one");
        spec.saveDir = save.path();
        const TaskId id = m->add(spec);
        QTRY_COMPARE_WITH_TIMEOUT(stateName(m->task(id)->state), stateName(TaskState::Completed), 15000);
        QCOMPARE(resolver.seen.size(), 1);
        QCOMPARE(resolver.seen.first().value(QStringLiteral("Cookie")).toUtf8(), login);
        QCOMPARE(QFileInfo(save.filePath(QStringLiteral("f1.bin"))).size(), 70000);
        bool fileSeen = false;
        for (const TestRequest &r : server.requests) {
            QCOMPARE(cookieOf(r), login);   // the page and every request for the file
            fileSeen = fileSeen || r.target == "/file/a";
        }
        QVERIFY(fileSeen);
        // looked up each time, never kept in the task
        for (auto it = m->task(id)->spec.headers.cbegin(); it != m->task(id)->spec.headers.cend(); ++it)
            QVERIFY(it.key().compare(QLatin1String("cookie"), Qt::CaseInsensitive) != 0);
    }

    void multiFileJobsGetTheCookie()
    {
        QTemporaryDir data, save;
        auto m = manager(data.path());
        auto engine = http::makeEngine();
        FetchingResolver resolver;
        m->registry().addEngine(engine.get());
        m->registry().addResolver(&resolver);
        m->registry().addCookieSource(&session);
        server.requests.clear();

        TaskSpec spec;
        spec.source = server.url("/page/two");
        spec.saveDir = save.path();
        const TaskId id = m->add(spec);
        QTRY_COMPARE_WITH_TIMEOUT(stateName(m->task(id)->state), stateName(TaskState::Completed), 15000);
        QCOMPARE(m->task(id)->engine, QStringLiteral("multi"));
        QCOMPARE(QFileInfo(save.filePath(QStringLiteral("f2.bin"))).size(), 30000);
        for (const TestRequest &r : server.requests)
            QCOMPARE(cookieOf(r), login);
    }

    void callersCookieWins()
    {
        QTemporaryDir data;
        auto m = manager(data.path());
        FetchingResolver resolver;
        m->registry().addResolver(&resolver);
        m->registry().addCookieSource(&session);
        TaskSpec spec;
        spec.source = server.url("/page/one");
        spec.saveDir = data.path();
        spec.headers.insert(QStringLiteral("cookie"), QStringLiteral("mine=1"));
        const TaskId id = m->add(spec);
        QTRY_COMPARE_WITH_TIMEOUT(stateName(m->task(id)->state), stateName(TaskState::Failed), 10000);
        QCOMPARE(resolver.seen.size(), 1);
        QCOMPARE(resolver.seen.first().value(QStringLiteral("cookie")), QStringLiteral("mine=1"));
        QVERIFY(!resolver.seen.first().contains(QStringLiteral("Cookie")));
        QVERIFY2(m->task(id)->error.message.contains(QLatin1String("needs login")), qPrintable(m->task(id)->error.message));
    }

    void siteSwitchedOffGetsNone()
    {
        QTemporaryDir data;
        browser::FirefoxSession off;
        browser::SessionSettings s;
        s.home = home.path();
        s.excludedSites = {QStringLiteral("127.0.0.1")};
        off.setSettings(s);
        auto m = manager(data.path());
        FetchingResolver resolver;
        m->registry().addResolver(&resolver);
        m->registry().addCookieSource(&off);
        TaskSpec spec;
        spec.source = server.url("/page/one");
        spec.saveDir = data.path();
        const TaskId id = m->add(spec);
        QTRY_COMPARE_WITH_TIMEOUT(stateName(m->task(id)->state), stateName(TaskState::Failed), 10000);
        QVERIFY(!resolver.seen.first().contains(QStringLiteral("Cookie")));
    }
};

QTEST_GUILESS_MAIN(TstCookieSource)
#include "tst_cookiesource.moc"
