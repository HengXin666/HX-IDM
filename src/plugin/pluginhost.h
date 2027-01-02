// Plugin host: finds C++ (QPluginLoader on hxidm::Plugin) and script (manifest.json + main.js) plugins,
// registers what they provide into the Registry through per-plugin proxies, and turns them on and off at
// runtime. Create it after the Registry and destroy it before the Registry is used for the last time:
// the Registry keeps pointers to the host's proxies.
//
//   hxidm::plugin::PluginHost host(registry, PluginHost::defaultSearchDirs(), store);
//   host.loadAll();
//   host.setEnabled("hx.mirror-list", false);
#pragma once

#include "plugin/pluginsettings.h"

#include <hxidm/services.h>

#include <QObject>
#include <chrono>
#include <map>
#include <memory>

namespace hxidm::plugin {

enum class PluginKind : std::uint8_t { Cpp, Js };

struct PluginRecord {
    PluginInfo info;
    PluginKind kind = PluginKind::Js;
    bool enabled = false;
    QString path;          // plugin folder (js) or library file (cpp)
    QString error;         // empty when loaded fine
};

// One upstream as the status page lists it.
struct PluginUpstream {
    QString pluginId;
    QString pluginName;
    bool pluginEnabled = false;
    Upstream upstream;
};

class ResolverProxy;
class UpstreamProber;
class AcceleratorProxy;
class HookProxy;
class EngineProxy;
class CookieSourceProxy;

class PluginHost : public QObject {
    Q_OBJECT
public:
    PluginHost(Registry &registry, QStringList searchDirs, PluginSettingsStore &store, QObject *parent = nullptr);
    ~PluginHost() override;

    // <AppDataLocation>/plugins and <applicationDirPath>/plugins.
    static QStringList defaultSearchDirs();

    // Per script call deadline (resolve / accelerate / onEvent / loading main.js). Default 15 s.
    void setScriptTimeout(std::chrono::milliseconds timeout) { m_timeout = timeout; }

    void loadAll();                                   // scans search dirs; already loaded paths are skipped
    QList<PluginRecord> plugins() const;
    bool setEnabled(const QString &id, bool enabled);
    bool configure(const QString &id, const QJsonObject &settings);
    bool reload(const QString &id);

    // Upstreams of every loaded plugin (disabled ones too, so the page can say why they are not checked).
    QList<PluginUpstream> upstreams() const;
    // The plugin's own probeUpstream() when it has one, else the declared HTTP probe with the plugin's cookie.
    // Finishes on the host's thread. A disabled plugin answers Unknown without any request.
    QFuture<UpstreamStatus> probeUpstream(const QString &pluginId, const QString &upstreamId);
    // First enabled plugin that declares upstreams and has a resolver or engine taking this url; empty when none.
    QString upstreamPluginFor(const QUrl &url) const;
    void setProbeTimeout(std::chrono::milliseconds timeout);

signals:
    void pluginsChanged();
    void logMessage(const QString &pluginId, const QString &message);   // may be emitted from any thread
    // A line for one task's log from a C++ plugin that declares the signal taskNote(quint64 taskId, QString line)
    // (the unpack hook's 解压中 / 已解压 / 需要密码 ...); forwarded as it comes, on the plugin's thread.
    void taskNote(quint64 taskId, const QString &line);

private:
    struct Entry;
    void scanDir(const QString &dir);
    void addJs(const QString &dir);
    void addCpp(const QString &file);
    void addEntry(std::unique_ptr<Entry> entry);
    Entry *find(const QString &id) const;
    bool activate(Entry &e);          // instantiate if needed, attach proxies, open gate
    void deactivate(Entry &e);        // close gate, detach proxies, drop script runtime
    void instantiate(Entry &e);
    void attach(Entry &e);
    void detach(Entry &e);
    QJsonObject effectiveSettings(const Entry &e) const;
    QList<Upstream> upstreamsOf(const Entry &e) const;
    QString cookieFor(const Entry &e, const QString &domain) const;

    Registry &m_registry;
    QStringList m_searchDirs;
    PluginSettingsStore &m_store;
    std::chrono::milliseconds m_timeout{15000};
    std::vector<std::unique_ptr<Entry>> m_entries;
    std::map<QString, std::unique_ptr<ResolverProxy>> m_resolvers;
    std::map<QString, std::unique_ptr<AcceleratorProxy>> m_accelerators;
    std::map<QString, std::unique_ptr<HookProxy>> m_hooks;
    std::map<QString, std::unique_ptr<EngineProxy>> m_engines;
    std::map<QString, std::unique_ptr<CookieSourceProxy>> m_cookieSources;
    UpstreamProber *m_prober;
};

} // namespace hxidm::plugin
