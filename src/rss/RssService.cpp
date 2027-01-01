#include "RssJson.h"
#include "rss.h"

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

namespace hxidm::rss {

namespace {

constexpr int kMaxItemsPerFeed = 1000;
constexpr qint64 kMaxSleepMs = 3'600'000;   // monotonic timers stall across suspend: re-check hourly at most

RssService::Storage fileStorage(const QString &path)
{
    return {[path] {
                QFile f(path);
                return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
            },
            [path](const QByteArray &data) {
                QDir().mkpath(QFileInfo(path).absolutePath());
                QSaveFile f(path);
                if (f.open(QIODevice::WriteOnly)) {
                    f.write(data);
                    f.commit();
                }
            }};
}

} // namespace

RssService::RssService(TaskManager &tasks, Storage storage, QObject *parent)
    : QObject(parent), m_tasks(tasks), m_storage(std::move(storage)), m_nam(new QNetworkAccessManager(this))
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &RssService::tick);
    connect(this, &RssService::feedsChanged, this, &RssService::armRefresh);
    load();
}

RssService::RssService(TaskManager &tasks, const QString &jsonPath, QObject *parent)
    : RssService(tasks, fileStorage(jsonPath), parent)
{
}

RssService::~RssService() = default;

RssService::Feed *RssService::find(const QString &id)
{
    for (Feed &f : m_feeds)
        if (f.config.id == id)
            return &f;
    return nullptr;
}

const RssService::Feed *RssService::find(const QString &id) const
{
    return const_cast<RssService *>(this)->find(id);
}

QString RssService::addFeed(FeedConfig config)
{
    if (config.id.isEmpty() || find(config.id))
        config.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (config.name.isEmpty())
        config.name = config.url.host();
    m_feeds.append({config, {}, {}});
    save();
    emit feedsChanged();
    return config.id;
}

bool RssService::updateFeed(const FeedConfig &config)
{
    Feed *f = find(config.id);
    if (!f)
        return false;
    if (f->config.url != config.url) {   // a different feed: its history starts again
        f->items.clear();
        f->status = {};
    }
    f->config = config;
    save();
    emit feedsChanged();
    return true;
}

bool RssService::removeFeed(const QString &id)
{
    const auto n = m_feeds.removeIf([&](const Feed &f) { return f.config.id == id; });
    if (n == 0)
        return false;
    save();
    emit feedsChanged();
    return true;
}

QList<FeedConfig> RssService::feeds() const
{
    QList<FeedConfig> out;
    for (const Feed &f : m_feeds)
        out.append(f.config);
    return out;
}

std::optional<FeedConfig> RssService::feed(const QString &id) const
{
    const Feed *f = find(id);
    return f ? std::optional(f->config) : std::nullopt;
}

FeedStatus RssService::status(const QString &id) const
{
    const Feed *f = find(id);
    return f ? f->status : FeedStatus{};
}

QList<FeedItem> RssService::items(const QString &id) const
{
    const Feed *f = find(id);
    return f ? f->items : QList<FeedItem>{};
}

void RssService::fetchNow(const QString &id)
{
    for (Feed &f : m_feeds)
        if (id.isEmpty() ? f.config.enabled : f.config.id == id)
            fetch(f);
}

void RssService::setAutoRefresh(bool on)
{
    m_autoRefresh = on;
    if (on)
        tick();
    else
        m_timer.stop();
}

namespace {
QDateTime dueAt(const FeedConfig &c, const FeedStatus &s)
{
    return s.lastFetch.isValid() ? s.lastFetch.addSecs(qint64(std::max(1, c.intervalMinutes)) * 60) : QDateTime();
}
} // namespace

void RssService::tick()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (Feed &f : m_feeds) {
        const QDateTime due = dueAt(f.config, f.status);
        if (f.config.enabled && (!due.isValid() || due <= now))
            fetch(f);
    }
    armRefresh();
}

std::optional<QDateTime> RssService::nextRefresh() const
{
    if (!m_autoRefresh)
        return std::nullopt;
    std::optional<QDateTime> next;
    for (const Feed &f : m_feeds) {
        if (!f.config.enabled || !f.config.url.isValid() || m_inFlight.contains(f.config.id))   // in flight: re-armed when it lands
            continue;
        QDateTime due = dueAt(f.config, f.status);
        if (!due.isValid())
            due = QDateTime::currentDateTimeUtc();
        if (!next || due < *next)
            next = due;
    }
    return next;
}

void RssService::armRefresh()
{
    const auto next = nextRefresh();
    if (!next) {
        m_timer.stop();
        return;
    }
    const qint64 ms = std::clamp<qint64>(QDateTime::currentDateTimeUtc().msecsTo(*next), 0, kMaxSleepMs);
    m_timer.start(std::chrono::milliseconds(ms + (ms > 0 ? 500 : 0)));   // just past due: tick sees it due
}

void RssService::fetch(Feed &feed)
{
    const QString id = feed.config.id;
    if (m_inFlight.contains(id) || !feed.config.url.isValid())
        return;
    m_inFlight.insert(id);
    QNetworkRequest req(feed.config.url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "HX-IDM-RSS/1");
    req.setTransferTimeout(30000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, id] {
        reply->deleteLater();
        m_inFlight.remove(id);
        Feed *f = find(id);
        if (!f)
            return;
        f->status.lastFetch = QDateTime::currentDateTimeUtc();
        armRefresh();
        ParsedFeed parsed;
        if (reply->error() != QNetworkReply::NoError)
            parsed.error = reply->errorString();
        else
            parsed = parseFeed(reply->readAll());
        if (!parsed.error.isEmpty()) {
            f->status.lastError = parsed.error;
            save();
            emit fetchFailed(id, parsed.error);
            return;
        }
        merge(id, parsed);
    });
}

void RssService::merge(const QString &id, const ParsedFeed &parsed)
{
    Feed &f = *find(id);
    f.status.lastError.clear();
    QSet<QString> known;
    for (const FeedItem &i : f.items)
        known.insert(i.guid);
    const bool firstFetch = !f.status.initialized;
    QList<FeedItem> fresh;
    for (FeedItem item : parsed.items) {
        if (known.contains(item.guid))
            continue;
        known.insert(item.guid);
        item.firstSeen = QDateTime::currentDateTimeUtc();
        fresh.append(item);
    }
    f.items = fresh + f.items;
    if (f.items.size() > kMaxItemsPerFeed)
        f.items.resize(kMaxItemsPerFeed);
    f.status.initialized = true;

    int downloaded = 0;
    if (!firstFetch && f.config.autoDownload)
        for (int i = 0; i < std::min(fresh.size(), f.items.size()); ++i)
            if (f.config.filters.matches(f.items[i]) && download(f, f.items[i]))
                ++downloaded;
    save();
    emit feedUpdated(id, int(fresh.size()));
    if (downloaded)
        emit itemsDownloaded(id, downloaded);
}

bool RssService::download(Feed &feed, FeedItem &item)
{
    if (item.downloaded || item.downloadUrl.isEmpty())
        return false;
    TaskSpec spec;
    spec.source = item.downloadUrl;
    spec.saveDir = feed.config.saveDir;
    spec.queue = feed.config.queue;
    spec.options.insert(QStringLiteral("rssFeed"), feed.config.id);
    spec.options.insert(QStringLiteral("rssTitle"), item.title);
    if (!m_tasks.add(spec).valid())
        return false;
    item.downloaded = true;
    return true;
}

int RssService::downloadAllEligible(const QString &id)
{
    int total = 0;
    for (Feed &f : m_feeds) {
        if (!id.isEmpty() && f.config.id != id)
            continue;
        int n = 0;
        for (FeedItem &item : f.items)
            if (f.config.filters.matches(item) && download(f, item))
                ++n;
        if (n)
            emit itemsDownloaded(f.config.id, n);
        total += n;
    }
    if (total)
        save();
    return total;
}

bool RssService::downloadItem(const QString &feedId, const QString &guid)
{
    Feed *f = find(feedId);
    if (!f)
        return false;
    for (FeedItem &item : f->items)
        if (item.guid == guid && download(*f, item)) {
            save();
            emit itemsDownloaded(feedId, 1);
            return true;
        }
    return false;
}

void RssService::load()
{
    if (!m_storage.load)
        return;
    const QJsonArray feeds = QJsonDocument::fromJson(m_storage.load()).object().value("feeds").toArray();
    for (const QJsonValue v : feeds) {
        const QJsonObject o = v.toObject();
        Feed f{json::toConfig(o.value("config").toObject()), json::toStatus(o.value("status").toObject()), {}};
        for (const QJsonValue i : o.value("items").toArray())
            f.items.append(json::toItem(i.toObject()));
        if (!f.config.id.isEmpty())
            m_feeds.append(f);
    }
}

void RssService::save() const
{
    if (!m_storage.save)
        return;
    QJsonArray feeds;
    for (const Feed &f : m_feeds) {
        QJsonArray items;
        for (const FeedItem &i : f.items)
            items.append(json::fromItem(i));
        feeds.append(QJsonObject{{"config", json::fromConfig(f.config)}, {"status", json::fromStatus(f.status)}, {"items", items}});
    }
    m_storage.save(QJsonDocument(QJsonObject{{"version", 1}, {"feeds", feeds}}).toJson(QJsonDocument::Compact));
}

} // namespace hxidm::rss
