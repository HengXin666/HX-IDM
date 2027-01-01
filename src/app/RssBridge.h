// RssBridge: the RSS page's view of hxidm::rss::RssService: feeds with their status, a feed's items, and add /
// remove / refresh / download. Without a service (--demo) available is false and the page shows its placeholder.
//   QML: app.rss.feeds; app.rss.items(feedId); app.rss.addFeed(url, name, include, exclude, saveDir, auto)
#pragma once

#include <QObject>
#include <QPointer>
#include <QVariantList>

namespace hxidm::rss {
class RssService;
}

namespace hxidm::app {

class RssBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(QVariantList feeds READ feeds NOTIFY changed)
public:
    using QObject::QObject;
    void setService(rss::RssService *service);

    bool available() const { return !m_service.isNull(); }
    QVariantList feeds() const;   // [{ id, name, url, autoDownload, include, exclude, saveDir, lastFetch, error, count }]

    Q_INVOKABLE QVariantList items(const QString &feedId) const;   // [{ guid, title, size, published, downloaded, eligible }]
    Q_INVOKABLE QString addFeed(const QString &url, const QString &name, const QString &include,
                                const QString &exclude, const QString &saveDir, bool autoDownload);
    Q_INVOKABLE void removeFeed(const QString &feedId);
    Q_INVOKABLE void refresh(const QString &feedId);               // empty = every feed
    Q_INVOKABLE int downloadEligible(const QString &feedId);
    Q_INVOKABLE bool downloadItem(const QString &feedId, const QString &guid);

signals:
    void changed();
    void fetchFailed(const QString &feedId, const QString &message);

private:
    QPointer<rss::RssService> m_service;
};

} // namespace hxidm::app
