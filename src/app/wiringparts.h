// Small adapters AppRuntime (wiring.cpp) composes: settings -> task defaults, core Store -> plugin settings and RSS
// storage, and the demo plugin list. Internal to the app.
#pragma once

#include "wiring.h"

#include <core/Settings.h>
#include <plugin/pluginsettings.h>
#include <rss.h>

#include <functional>

namespace hxidm::app {

// Fills what an add left open from the settings page: save dir, connections, seed ratio / time. Applies to every
// add (UI, API, RSS, browser) because it runs in core's accelerator stage.
class DefaultsAccelerator final : public Accelerator {
public:
    using Lookup = std::function<QVariant(const QString &key)>;
    explicit DefaultsAccelerator(Lookup lookup) : m_lookup(std::move(lookup)) {}
    QString id() const override { return QStringLiteral("hx.defaults"); }
    int priority() const override { return -1000; }   // last: plugin accelerators see the user's own values
    bool applies(const TaskSpec &) const override { return true; }
    QFuture<TaskSpec> accelerate(TaskSpec spec) override;

private:
    Lookup m_lookup;
};

// PluginHost's persisted state in core's plugin_settings table.
class StorePluginSettings final : public plugin::PluginSettingsStore {
public:
    explicit StorePluginSettings(core::Store &store) : m_store(store) {}
    std::optional<bool> enabled(const QString &id) const override;
    void setEnabled(const QString &id, bool on) override { m_store.setPluginEnabled(id, on); }
    QJsonObject settings(const QString &id) const override { return m_store.pluginSettings(id); }
    void setSettings(const QString &id, const QJsonObject &s) override { m_store.setPluginSettings(id, s); }

private:
    core::Store &m_store;
};

QVariantMap btSettings(core::Settings &settings);             // bt/port, bt/dht -> bt::makeEngine settings
rss::RssService::Storage rssStorage(core::Store &store);      // feeds + items in the settings table, key "rss"
AppPluginHost demoPluginHost();
AppUpstreams demoUpstreams();

} // namespace hxidm::app
