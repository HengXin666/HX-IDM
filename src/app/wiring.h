// The one seam between the app and the core. The lead swaps the bodies in wiring.cpp for the real core
// (core::TaskManager with engines and the plugin host); nothing else in src/app names a concrete core type.
#pragma once

#include <hxidm/services.h>

#include <functional>
#include <memory>

namespace hxidm::app {

struct AppWiringOptions {
    bool demo = false;            // --demo: animated fake tasks, no network, no disk writes
    QString dataDir;              // <AppData>: database, plugins, resume blobs
};

// The TaskManager the UI drives. Called once at start-up; parent owns nothing, the caller owns the result.
std::unique_ptr<hxidm::TaskManager> makeAppTaskManager(const AppWiringOptions &opts, QObject *parent = nullptr);

// Plugins for the 插件 settings page and how the page talks back to the plugin host.
struct AppPluginHost {
    QList<hxidm::PluginInfo> plugins;
    std::function<void(const QString &id, bool enabled)> setEnabled;
    std::function<void(const QString &id, const QJsonObject &settings)> configure;
};
AppPluginHost makeAppPluginHost(hxidm::TaskManager &tasks, const AppWiringOptions &opts);

} // namespace hxidm::app
