// Per-plugin persisted state (enabled flag + settings). The app backs it with core's Store;
// MemoryPluginSettingsStore is for tests and headless use.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <optional>

namespace hxidm::plugin {

class PluginSettingsStore {
public:
    virtual ~PluginSettingsStore() = default;
    virtual std::optional<bool> enabled(const QString &pluginId) const = 0;   // nullopt = never set
    virtual void setEnabled(const QString &pluginId, bool enabled) = 0;
    virtual QJsonObject settings(const QString &pluginId) const = 0;
    virtual void setSettings(const QString &pluginId, const QJsonObject &settings) = 0;
};

class MemoryPluginSettingsStore final : public PluginSettingsStore {
public:
    std::optional<bool> enabled(const QString &pluginId) const override;
    void setEnabled(const QString &pluginId, bool enabled) override;
    QJsonObject settings(const QString &pluginId) const override;
    void setSettings(const QString &pluginId, const QJsonObject &settings) override;

private:
    QHash<QString, bool> m_enabled;
    QHash<QString, QJsonObject> m_settings;
};

// Fills keys missing from `settings` with `default` values of a JSON-schema-like object
// ({"properties": {"key": {"type": ..., "default": ...}}}).
QJsonObject withSchemaDefaults(const QJsonObject &schema, const QJsonObject &settings);

} // namespace hxidm::plugin
