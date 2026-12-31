// JSON (de)serialization of RSS feed configs, status and item history for RssService storage.
#pragma once

#include "rss.h"

#include <QJsonObject>

namespace hxidm::rss::json {

QJsonObject fromConfig(const FeedConfig &c);
FeedConfig toConfig(const QJsonObject &o);
QJsonObject fromStatus(const FeedStatus &s);
FeedStatus toStatus(const QJsonObject &o);
QJsonObject fromItem(const FeedItem &i);
FeedItem toItem(const QJsonObject &o);

} // namespace hxidm::rss::json
