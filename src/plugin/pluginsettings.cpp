#include "plugin/pluginsettings.h"

namespace hxidm::plugin {

std::optional<bool> MemoryPluginSettingsStore::enabled(const QString &pluginId) const
{
    const auto it = m_enabled.constFind(pluginId);
    if (it == m_enabled.cend())
        return std::nullopt;
    return *it;
}

void MemoryPluginSettingsStore::setEnabled(const QString &pluginId, bool enabled)
{
    m_enabled.insert(pluginId, enabled);
}

QJsonObject MemoryPluginSettingsStore::settings(const QString &pluginId) const
{
    return m_settings.value(pluginId);
}

void MemoryPluginSettingsStore::setSettings(const QString &pluginId, const QJsonObject &settings)
{
    m_settings.insert(pluginId, settings);
}

QJsonObject withSchemaDefaults(const QJsonObject &schema, const QJsonObject &settings)
{
    QJsonObject merged = settings;
    const QJsonObject props = schema.value(QLatin1String("properties")).toObject();
    for (auto it = props.begin(); it != props.end(); ++it) {
        const QJsonValue def = it.value().toObject().value(QLatin1String("default"));
        if (!merged.contains(it.key()) && !def.isUndefined())
            merged.insert(it.key(), def);
    }
    return merged;
}

} // namespace hxidm::plugin
