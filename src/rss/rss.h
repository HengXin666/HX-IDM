// RSS / Atom subscriptions that feed TaskManager. Owner: W8. FluxDown parity: the first fetch of a feed only
// records history (nothing is downloaded); later fetches download new items that pass the filters when
// autoDownload is on; downloadAllEligible() downloads matching history on demand. Items are deduped by guid.
// Usage:
//   hxidm::rss::RssService rss(taskManager, dataDir + "/rss.json");
//   rss.addFeed({.url = QUrl("https://site/feed.xml"), .name = "Show", .saveDir = "/dl"});
//   rss.setAutoRefresh(true);
#pragma once

#include <hxidm/services.h>

#include <QDateTime>
#include <QObject>
#include <QTimer>
#include <functional>

class QNetworkAccessManager;

namespace hxidm::rss {

struct FeedItem {
    QString guid;               // guid / Atom id; falls back to link, enclosure, then title
    QString title;
    QString link;               // web page of the item
    QString downloadUrl;        // chosen payload: enclosure (.torrent or other) > magnet > link
    QString description;
    qint64 size = -1;           // enclosure length / torrent contentLength, -1 = unknown
    QDateTime published;
    QDateTime firstSeen;
    bool downloaded = false;
};

struct FeedFilters {
    QString include;            // case-insensitive regex on the title; empty = everything
    QString exclude;            // case-insensitive regex on the title; empty = nothing
    qint64 minSize = 0;         // bytes, 0 = no bound; items of unknown size pass size bounds
    qint64 maxSize = 0;
    bool matches(const FeedItem &item) const;
};

struct FeedConfig {
    QString id;                 // assigned by addFeed when empty
    QUrl url;
    QString name;
    int intervalMinutes = 30;
    FeedFilters filters;
    QString saveDir;
    QString queue = QStringLiteral("default");
    bool autoDownload = true;
    bool enabled = true;
};

struct FeedStatus {
    bool initialized = false;   // first fetch done (history collected)
    QDateTime lastFetch;
    QString lastError;
};

struct ParsedFeed {
    QString title;
    QList<FeedItem> items;
    QString error;
};

ParsedFeed parseFeed(const QByteArray &xml);   // RSS 2.0 or Atom 1.0, torrent / torznab extensions

class RssService : public QObject {
    Q_OBJECT
public:
    struct Storage {
        std::function<QByteArray()> load;
        std::function<void(const QByteArray &)> save;
    };

    RssService(TaskManager &tasks, Storage storage, QObject *parent = nullptr);
    RssService(TaskManager &tasks, const QString &jsonPath, QObject *parent = nullptr);
    ~RssService() override;

    QString addFeed(FeedConfig config);
    bool updateFeed(const FeedConfig &config);     // by id; keeps items and status
    bool removeFeed(const QString &id);
    QList<FeedConfig> feeds() const;
    std::optional<FeedConfig> feed(const QString &id) const;
    FeedStatus status(const QString &id) const;
    QList<FeedItem> items(const QString &id) const;   // newest first

    void fetchNow(const QString &id = {});         // empty = every enabled feed
    void setAutoRefresh(bool on);                  // fetches each enabled feed when its interval is due
    // When the auto-refresh timer next fires (nullopt: off, or no enabled feed). Sleeps one-shot until then.
    std::optional<QDateTime> nextRefresh() const;
    int downloadAllEligible(const QString &id = {});   // returns tasks added
    bool downloadItem(const QString &feedId, const QString &guid);

signals:
    void feedsChanged();
    void feedUpdated(const QString &id, int newItems);
    void fetchFailed(const QString &id, const QString &message);
    void itemsDownloaded(const QString &id, int count);

private:
    struct Feed {
        FeedConfig config;
        FeedStatus status;
        QList<FeedItem> items;
    };

    Feed *find(const QString &id);
    const Feed *find(const QString &id) const;
    void fetch(Feed &feed);
    void merge(const QString &id, const ParsedFeed &parsed);
    bool download(Feed &feed, FeedItem &item);
    void tick();
    void armRefresh();
    void load();
    void save() const;

    TaskManager &m_tasks;
    Storage m_storage;
    QList<Feed> m_feeds;
    QSet<QString> m_inFlight;
    QNetworkAccessManager *m_nam;
    QTimer m_timer{this};
    bool m_autoRefresh = false;
};

} // namespace hxidm::rss
