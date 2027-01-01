#include "wiringparts.h"

#include <QJsonDocument>
#include <QFuture>

namespace hxidm::app {

QFuture<TaskSpec> DefaultsAccelerator::accelerate(TaskSpec spec)
{
    if (spec.saveDir.isEmpty())
        spec.saveDir = m_lookup(QStringLiteral("download/dir")).toString();
    auto fill = [&](const char *option, const char *key) {
        const QString o = QString::fromLatin1(option);
        if (!spec.options.contains(o))
            spec.options.insert(o, m_lookup(QString::fromLatin1(key)));
    };
    fill("maxConnections", "download/connections");
    fill("seedRatio", "bt/seedRatio");
    fill("seedMinutes", "bt/seedMinutes");
    return QtFuture::makeReadyValueFuture(std::move(spec));
}

std::optional<bool> StorePluginSettings::enabled(const QString &id) const
{
    const bool whenTrue = m_store.pluginEnabled(id, true);
    if (whenTrue != m_store.pluginEnabled(id, false))
        return std::nullopt;   // never stored: the fallback came back
    return whenTrue;
}

QVariantMap btSettings(core::Settings &settings)
{
    return {{QStringLiteral("listenPort"), settings.get<int>(QStringLiteral("bt/port"), 6881)},
            {QStringLiteral("dht"), settings.get<bool>(QStringLiteral("bt/dht"), true)}};
}

rss::RssService::Storage rssStorage(core::Store &store)
{
    const QString key = QStringLiteral("rss");
    return {[&store, key] { return QJsonDocument(store.setting(key).toObject()).toJson(QJsonDocument::Compact); },
            [&store, key](const QByteArray &json) { store.setSetting(key, QJsonDocument::fromJson(json).object()); }};
}

} // namespace hxidm::app
