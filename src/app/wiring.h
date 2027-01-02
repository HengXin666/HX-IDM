// The one seam between the app and the core. AppRuntime builds and owns everything behind the UI: the core
// TaskManager (SQLite under dataDir), the http / bt / hls / dash engines, the plugin host, the built-in hooks, RSS
// and the API server, and applies AppSettings to them. With demo set it owns a DemoTaskManager instead.
//   auto rt = AppRuntime::create({.dataDir = dir}, &settings);   // tasks restore on the first event-loop turn
//   AppController controller(&rt->tasks(), &settings, rt->demo());
#pragma once

#include "UpstreamListModel.h"

#include <hxidm/services.h>

#include <QHash>
#include <QJsonObject>
#include <QVariantMap>
#include <QObject>
#include <functional>
#include <memory>

namespace hxidm::rss {
class RssService;
}

namespace hxidm::app {

class AppSettings;

struct AppWiringOptions {
    bool demo = false;            // --demo: animated fake tasks, no network, no disk writes
    QString dataDir;              // <AppData>: database, plugins, bt state
    QStringList pluginDirs;       // empty = PluginHost::defaultSearchDirs() + the build's plugin output dir
};

// Plugins for the 插件 settings page and how the page talks back to the plugin host.
struct AppPluginHost {
    QList<hxidm::PluginInfo> plugins;
    std::function<void(const QString &id, bool enabled)> setEnabled;
    std::function<void(const QString &id, const QJsonObject &settings)> configure;
    QHash<QString, QVariantMap> details;                    // per id: runtime ("js" | "cpp"), path, error
    std::function<bool(const QString &id)> reload;          // unset: the plugin cannot be reloaded
};

class AppRuntime : public QObject {
    Q_OBJECT
public:
    static std::unique_ptr<AppRuntime> create(const AppWiringOptions &opts, AppSettings *settings);
    ~AppRuntime() override;

    TaskManager &tasks();
    bool demo() const;
    AppPluginHost pluginHost();
    AppUpstreams upstreams();      // demo: a fixed list, no network
    // Background upstream checks run only while active (the window is shown), at most every 30 min each.
    void setUpstreamChecksActive(bool active);
    rss::RssService *rss();        // nullptr in demo
    quint16 apiPort() const;       // 0 when the API server is off
    // Why the task database could not be used (newer than this build, unreadable); then nothing else is built
    // and the app must not run. Empty when it opened.
    QString storeError() const;

signals:
    void pluginsChanged();
    void upstreamsChanged();
    void showRequested();          // HX-Island "打开": show or re-create the window
    void taskNote(quint64 taskId, const QString &line);   // a plugin's line for one task's log (PluginHost::taskNote)

private:
    AppRuntime() = default;
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace hxidm::app
