#include "RssBridge.h"

#include <rss.h>

namespace hxidm::app {

void RssBridge::setService(rss::RssService *service)
{
    if (m_service)
        m_service->disconnect(this);
    m_service = service;
    if (service) {
        connect(service, &rss::RssService::feedsChanged, this, &RssBridge::changed);
        connect(service, &rss::RssService::feedUpdated, this, &RssBridge::changed);
        connect(service, &rss::RssService::itemsDownloaded, this, &RssBridge::changed);
        connect(service, &rss::RssService::fetchFailed, this, [this](const QString &id, const QString &msg) {
            emit fetchFailed(id, msg);
            emit changed();
        });
    }
    emit changed();
}

QVariantList RssBridge::feeds() const
{
    QVariantList out;
    if (!m_service)
        return out;
    for (const auto &f : m_service->feeds()) {
        const auto st = m_service->status(f.id);
        out.append(QVariantMap{{QStringLiteral("id"), f.id}, {QStringLiteral("name"), f.name.isEmpty() ? f.url.host() : f.name},
                               {QStringLiteral("url"), f.url.toString()}, {QStringLiteral("autoDownload"), f.autoDownload},
                               {QStringLiteral("include"), f.filters.include}, {QStringLiteral("exclude"), f.filters.exclude},
                               {QStringLiteral("saveDir"), f.saveDir}, {QStringLiteral("lastFetch"), st.lastFetch},
                               {QStringLiteral("error"), st.lastError},
                               {QStringLiteral("count"), int(m_service->items(f.id).size())}});
    }
    return out;
}

QVariantList RssBridge::items(const QString &feedId) const
{
    QVariantList out;
    const auto feed = m_service ? m_service->feed(feedId) : std::nullopt;
    if (!feed)
        return out;
    for (const auto &i : m_service->items(feedId))
        out.append(QVariantMap{{QStringLiteral("guid"), i.guid}, {QStringLiteral("title"), i.title},
                               {QStringLiteral("size"), double(i.size)}, {QStringLiteral("published"), i.published},
                               {QStringLiteral("downloaded"), i.downloaded},
                               {QStringLiteral("eligible"), feed->filters.matches(i)}});
    return out;
}

QString RssBridge::addFeed(const QString &url, const QString &name, const QString &include, const QString &exclude,
                           const QString &saveDir, bool autoDownload)
{
    const QUrl u = QUrl::fromUserInput(url.trimmed());
    if (!m_service || !u.isValid() || u.scheme().isEmpty())
        return {};
    rss::FeedConfig cfg;
    cfg.url = u;
    cfg.name = name.trimmed();
    cfg.filters.include = include.trimmed();
    cfg.filters.exclude = exclude.trimmed();
    cfg.saveDir = saveDir;
    cfg.autoDownload = autoDownload;
    const QString id = m_service->addFeed(cfg);
    m_service->fetchNow(id);
    return id;
}

void RssBridge::removeFeed(const QString &feedId)
{
    if (m_service)
        m_service->removeFeed(feedId);
}

void RssBridge::refresh(const QString &feedId)
{
    if (m_service)
        m_service->fetchNow(feedId);
}

int RssBridge::downloadEligible(const QString &feedId)
{
    return m_service ? m_service->downloadAllEligible(feedId) : 0;
}

bool RssBridge::downloadItem(const QString &feedId, const QString &guid)
{
    return m_service && m_service->downloadItem(feedId, guid);
}

} // namespace hxidm::app
