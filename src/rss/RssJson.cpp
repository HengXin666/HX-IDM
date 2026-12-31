#include "RssJson.h"

namespace hxidm::rss::json {

QJsonObject fromConfig(const FeedConfig &c)
{
    return {{"id", c.id}, {"url", c.url.toString()}, {"name", c.name}, {"interval", c.intervalMinutes},
            {"include", c.filters.include}, {"exclude", c.filters.exclude},
            {"minSize", c.filters.minSize}, {"maxSize", c.filters.maxSize},
            {"saveDir", c.saveDir}, {"queue", c.queue}, {"autoDownload", c.autoDownload}, {"enabled", c.enabled}};
}

FeedConfig toConfig(const QJsonObject &o)
{
    FeedConfig c;
    c.id = o.value("id").toString();
    c.url = QUrl(o.value("url").toString());
    c.name = o.value("name").toString();
    c.intervalMinutes = o.value("interval").toInt(30);
    c.filters.include = o.value("include").toString();
    c.filters.exclude = o.value("exclude").toString();
    c.filters.minSize = o.value("minSize").toInteger();
    c.filters.maxSize = o.value("maxSize").toInteger();
    c.saveDir = o.value("saveDir").toString();
    c.queue = o.value("queue").toString(QStringLiteral("default"));
    c.autoDownload = o.value("autoDownload").toBool(true);
    c.enabled = o.value("enabled").toBool(true);
    return c;
}

QJsonObject fromStatus(const FeedStatus &s)
{
    return {{"initialized", s.initialized}, {"lastFetch", s.lastFetch.toString(Qt::ISODate)}, {"lastError", s.lastError}};
}

FeedStatus toStatus(const QJsonObject &o)
{
    return {o.value("initialized").toBool(), QDateTime::fromString(o.value("lastFetch").toString(), Qt::ISODate),
            o.value("lastError").toString()};
}

QJsonObject fromItem(const FeedItem &i)
{
    return {{"guid", i.guid}, {"title", i.title}, {"link", i.link}, {"downloadUrl", i.downloadUrl},
            {"size", i.size}, {"published", i.published.toString(Qt::ISODate)},
            {"firstSeen", i.firstSeen.toString(Qt::ISODate)}, {"downloaded", i.downloaded}};
}

FeedItem toItem(const QJsonObject &o)
{
    FeedItem i;
    i.guid = o.value("guid").toString();
    i.title = o.value("title").toString();
    i.link = o.value("link").toString();
    i.downloadUrl = o.value("downloadUrl").toString();
    i.size = o.value("size").toInteger(-1);
    i.published = QDateTime::fromString(o.value("published").toString(), Qt::ISODate);
    i.firstSeen = QDateTime::fromString(o.value("firstSeen").toString(), Qt::ISODate);
    i.downloaded = o.value("downloaded").toBool();
    return i;
}

} // namespace hxidm::rss::json
