#include "TestHttpServer.h"

#include <QTimer>
#include "rss.h"
#include "rss_fixtures.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace hxidm;
using namespace hxidm::rss;

namespace {

// Records add() calls; the rest of the TaskManager surface is not used by RssService.
class RecordingTasks final : public TaskManager {
public:
    QList<TaskSpec> added;
    TaskId add(TaskSpec spec) override { added.append(spec); return TaskId{quint64(added.size())}; }
    void start(TaskId) override {}
    void pause(TaskId) override {}
    void remove(TaskId, bool) override {}
    void startAll() override {}
    void pauseAll() override {}
    void resolveSelection(TaskId, QList<qint32>) override {}
    void setFileWanted(TaskId, qint32, bool) override {}
    void moveToQueue(TaskId, const QString &) override {}
    void addMirror(TaskId, const QString &) override {}
    QList<TaskSnapshot> tasks() const override { return {}; }
    std::optional<TaskSnapshot> task(TaskId) const override { return std::nullopt; }
    QList<QueueConfig> queues() const override { return {}; }
    void setQueue(const QueueConfig &) override {}
    Registry &registry() override { std::abort(); }
    Bandwidth &bandwidth() override { std::abort(); }
};

QByteArray rssItem(const QString &guid, const QString &title, qint64 size)
{
    return QStringLiteral("<item><title>%2</title><guid isPermaLink=\"false\">%1</guid><link>https://t.example/%1</link>"
                          "<enclosure url=\"https://t.example/%1.torrent\" length=\"%3\" type=\"application/x-bittorrent\"/>"
                          "<pubDate>Tue, 29 Dec 2026 10:00:00 +0000</pubDate></item>")
        .arg(guid, title).arg(size).toUtf8();
}

QByteArray rssDoc(const QByteArray &items)
{
    return "<?xml version=\"1.0\"?><rss version=\"2.0\" xmlns:torrent=\"http://xmlns.ezrss.it/0.1/\"><channel>"
           "<title>Show feed</title><link>https://t.example</link>" + items + "</channel></rss>";
}

const QByteArray kMixedRss = rssDoc(
    rssItem("a1", "Show.S01E01.1080p", 1500000000)
    + "<item><title>Show.S01E02 magnet</title><guid>m2</guid><link>https://t.example/page/m2</link>"
      "<torrent:contentLength>800000000</torrent:contentLength>"
      "<torrent:magnetURI><![CDATA[magnet:?xt=urn:btih:ABCDEF&dn=Show]]></torrent:magnetURI></item>"
      "<item><title>Plain page</title><link>https://blog.example/post</link></item>");


} // namespace

class TstRss : public QObject {
    Q_OBJECT

private slots:
    void parsesRss2()
    {
        const ParsedFeed f = parseFeed(kMixedRss);
        QVERIFY2(f.error.isEmpty(), qPrintable(f.error));
        QCOMPARE(f.title, QStringLiteral("Show feed"));
        QCOMPARE(f.items.size(), 3);
        QCOMPARE(f.items[0].guid, QStringLiteral("a1"));
        QCOMPARE(f.items[0].downloadUrl, QStringLiteral("https://t.example/a1.torrent"));
        QCOMPARE(f.items[0].size, 1500000000);
        QCOMPARE(f.items[0].published, QDateTime(QDate(2026, 12, 29), QTime(10, 0), QTimeZone::UTC));
        QCOMPARE(f.items[1].downloadUrl, QStringLiteral("magnet:?xt=urn:btih:ABCDEF&dn=Show"));
        QCOMPARE(f.items[1].size, 800000000);
        QCOMPARE(f.items[2].guid, QStringLiteral("https://blog.example/post"));
        QCOMPARE(f.items[2].downloadUrl, QStringLiteral("https://blog.example/post"));
    }

    void parsesAtom()
    {
        const ParsedFeed f = parseFeed(kAtom);
        QVERIFY2(f.error.isEmpty(), qPrintable(f.error));
        QCOMPARE(f.items.size(), 2);
        QCOMPARE(f.items[0].guid, QStringLiteral("tag:x,2026:5"));
        QCOMPARE(f.items[0].link, QStringLiteral("https://a.example/5"));
        QCOMPARE(f.items[0].downloadUrl, QStringLiteral("https://a.example/5.mp4"));
        QCOMPARE(f.items[0].size, 12345);
        QCOMPARE(f.items[1].downloadUrl, QStringLiteral("magnet:?xt=urn:btih:FFFF&dn=ep6"));
        QVERIFY(parseFeed("<html><body/></html>").error.contains("not an RSS"));
    }

    void filtersByRegexAndSize()
    {
        FeedFilters flt{"s01", "720p", 1000, 5000};
        FeedItem i;
        i.downloadUrl = "magnet:?x";
        i.title = "Show.S01E03.1080p";
        i.size = 2000;
        QVERIFY(flt.matches(i));
        i.size = 9000;
        QVERIFY(!flt.matches(i));
        i.size = -1;
        QVERIFY(flt.matches(i));
        i.title = "Show.S01E03.720p";
        QVERIFY(!flt.matches(i));
        i.title = "Show.S02E01";
        QVERIFY(!flt.matches(i));
    }

    void firstFetchCollectsHistoryThenDownloadsNewEligible()
    {
        TestHttpServer srv;
        QByteArray items = rssItem("e1", "Show.S01E01.1080p", 2000) + rssItem("e2", "Show.S01E02.720p", 2000)
                         + rssItem("x1", "Other.S03E01", 2000);
        srv.route("/feed.xml", rssDoc(items), "application/rss+xml");
        QTemporaryDir dir;
        const QString store = dir.filePath("rss.json");
        RecordingTasks tasks;
        QString id;
        {
            RssService rss(tasks, store);
            FeedConfig cfg;
            cfg.url = QUrl(srv.url("/feed.xml"));
            cfg.saveDir = "/downloads/show";
            cfg.queue = "tv";
            cfg.filters = {"Show\\.S01", "720p", 0, 0};
            id = rss.addFeed(cfg);
            QSignalSpy updated(&rss, &RssService::feedUpdated);

            rss.fetchNow(id);
            QVERIFY(updated.wait(5000));
            QCOMPARE(updated.last().at(1).toInt(), 3);
            QCOMPARE(tasks.added.size(), 0);   // history only
            QVERIFY(rss.status(id).initialized);

            items = rssItem("e3", "Show.S01E03.1080p", 2000) + rssItem("e4", "Show.S01E04.720p", 2000) + items;
            srv.route("/feed.xml", rssDoc(items));
            rss.fetchNow(id);
            QVERIFY(updated.wait(5000));
            QCOMPARE(updated.last().at(1).toInt(), 2);
            QCOMPARE(tasks.added.size(), 1);
            QCOMPARE(tasks.added[0].source, QStringLiteral("https://t.example/e3.torrent"));
            QCOMPARE(tasks.added[0].saveDir, QStringLiteral("/downloads/show"));
            QCOMPARE(tasks.added[0].queue, QStringLiteral("tv"));

            QCOMPARE(rss.downloadAllEligible(id), 1);   // e1 from history
            QCOMPARE(tasks.added[1].source, QStringLiteral("https://t.example/e1.torrent"));
            QCOMPARE(rss.downloadAllEligible(id), 0);

            rss.fetchNow(id);   // same document: nothing new
            QVERIFY(updated.wait(5000));
            QCOMPARE(updated.last().at(1).toInt(), 0);
            QCOMPARE(tasks.added.size(), 2);
        }
        RssService reloaded(tasks, store);
        QCOMPARE(reloaded.feeds().size(), 1);
        QVERIFY(reloaded.status(id).initialized);
        const auto all = reloaded.items(id);
        QCOMPARE(all.size(), 5);
        QCOMPARE(std::count_if(all.cbegin(), all.cend(), [](const FeedItem &i) { return i.downloaded; }), 2);
        QCOMPARE(reloaded.feed(id)->filters.exclude, QStringLiteral("720p"));
        QVERIFY(reloaded.removeFeed(id));
        QVERIFY(reloaded.feeds().isEmpty());
    }

    void autoRefreshSleepsUntilTheNextDueFeed()
    {
        TestHttpServer srv;
        srv.route("/feed.xml", rssDoc(rssItem("e1", "Show.S01E01", 2000)), "application/rss+xml");
        QTemporaryDir dir;
        RecordingTasks tasks;
        RssService rss(tasks, dir.filePath("rss.json"));
        auto activeTimers = [&rss] {
            const auto timers = rss.findChildren<QTimer *>();
            return std::count_if(timers.begin(), timers.end(), [](QTimer *t) { return t->isActive(); });
        };
        rss.setAutoRefresh(true);
        QVERIFY(!rss.nextRefresh());   // no feed: nothing to wake for
        QCOMPARE(activeTimers(), 0);

        FeedConfig cfg;
        cfg.url = QUrl(srv.url("/feed.xml"));
        cfg.intervalMinutes = 30;
        QSignalSpy updated(&rss, &RssService::feedUpdated);
        const QString id = rss.addFeed(cfg);   // never fetched: due now
        QVERIFY(updated.wait(5000));
        QTRY_VERIFY(rss.nextRefresh().has_value());
        const qint64 wait = QDateTime::currentDateTimeUtc().secsTo(*rss.nextRefresh());
        QVERIFY2(wait > 29 * 60 && wait <= 30 * 60, qPrintable(QString::number(wait)));
        QCOMPARE(activeTimers(), 1);

        rss.setAutoRefresh(false);
        QCOMPARE(activeTimers(), 0);
        QVERIFY(!rss.nextRefresh());
        QVERIFY(rss.removeFeed(id));
    }
};

QTEST_MAIN(TstRss)
#include "tst_rss.moc"
