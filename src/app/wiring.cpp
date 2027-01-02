#include "wiring.h"

#include "AppSettings.h"
#include "DemoTaskManager.h"
#include "wiringparts.h"

#include <apiserver.h>
#include <bt.h>
#include <core/core.h>
#include <hooks.h>
#include <island.h>
#include <http.h>
#include <media.h>
#include <plugin/pluginhost.h>
#include <plugin/upstreammonitor.h>
#include <rss.h>

#include <QDir>
#include <QJsonArray>
#include <QLoggingCategory>
#include <QSet>

Q_LOGGING_CATEGORY(lcWiring, "hxidm.app.wiring")

namespace hxidm::app {

namespace {
// One record per plugin id: the copy that runs. A copy in a later search dir (the AppImage's bundled one behind
// the user's own) is a duplicate that never runs, and its enabled = false must not stand for the plugin (#28)
QList<plugin::PluginRecord> shownPlugins(const plugin::PluginHost &host)
{
    QList<plugin::PluginRecord> out;
    QSet<QString> seen;
    for (const auto &p : host.plugins()) {
        if (p.error.startsWith(QLatin1String("duplicate plugin id")) || seen.contains(p.info.id))
            continue;
        seen.insert(p.info.id);
        out.append(p);
    }
    return out;
}
} // namespace

// Members are declared in construction order and destroyed in reverse: the API server, RSS and the plugin host go
// before the TaskManager (its Registry holds the host's proxies), hooks and engines after it (jobs and the
// Registry point at them until the TaskManager is gone).
struct AppRuntime::Impl {
    AppSettings *settings = nullptr;
    bool demo = false;
    std::vector<std::unique_ptr<Engine>> engines;
    std::vector<std::unique_ptr<Hook>> hooks;
    std::unique_ptr<DefaultsAccelerator> defaults;
    std::unique_ptr<TaskManager> tasks;
    core::TaskManagerImpl *core = nullptr;
    std::unique_ptr<StorePluginSettings> pluginStore;
    std::unique_ptr<plugin::PluginHost> plugins;
    std::unique_ptr<plugin::UpstreamMonitor> upstreams;
    std::unique_ptr<rss::RssService> rss;
    std::unique_ptr<api::ApiServer> api;
    std::unique_ptr<island::IslandProvider> island;

    QVariant value(const char *key) const { return settings->value(QString::fromLatin1(key)); }
    void mirrorSettings();
    void applySchedule();
    void applyHooks();
    void applyApi();
    void applyIsland();
    QJsonArray pluginJson() const;
};

void AppRuntime::Impl::mirrorSettings()
{
    // Core Settings hold what the core side reads (bt session, API, hooks); AppSettings stays the UI's store.
    for (auto it = AppSettings::defaults().begin(); it != AppSettings::defaults().end(); ++it)
        core->settings().setRaw(it.key(), QJsonValue::fromVariant(settings->value(it.key())));
}

// 按计划启动和停止 off: every queue's cron pair is parked in AppSettings and cleared in core, so core runs the
// queues all day; on: parked pairs go back to the queues that have none.
void AppRuntime::Impl::applySchedule()
{
    const bool on = value("queue/scheduleOn").toBool();
    for (QueueConfig q : tasks->queues()) {
        const QString parked = QStringLiteral("queue/parked/%1").arg(q.name);
        if (!on && (!q.scheduleCron.isEmpty() || !q.stopCron.isEmpty())) {
            settings->setValue(parked, QStringList{q.scheduleCron, q.stopCron});
            q.scheduleCron.clear();
            q.stopCron.clear();
            tasks->setQueue(q);
        } else if (on && q.scheduleCron.isEmpty() && q.stopCron.isEmpty()) {
            const QStringList pair = settings->value(parked).toStringList();
            if (pair.size() != 2)
                continue;
            q.scheduleCron = pair[0];
            q.stopCron = pair[1];
            tasks->setQueue(q);
        }
    }
}

void AppRuntime::Impl::applyHooks()
{
    for (const auto &h : hooks)
        core->registryImpl().removeHook(h.get());
    hooks.clear();
    const QUrl webhook(value("hooks/webhookUrl").toString());
    if (webhook.isValid() && !webhook.isEmpty()) {
        hooks::WebhookConfig cfg;
        cfg.url = webhook;
        cfg.secret = value("hooks/webhookSecret").toString().toUtf8();
        hooks.push_back(hooks::makeWebhookHook({cfg}));
    }
    hooks::PostProcessConfig post;
    post.moveByCategory = value("hooks/moveByCategory").toBool();
    post.categoryRoot = value("hooks/categoryRoot").toString();
    post.command = value("hooks/command").toString();
    post.remux = value("hooks/remux").toBool();
    hooks.push_back(hooks::makePostProcessHook(std::move(post)));
    for (const auto &h : hooks)
        core->registry().addHook(h.get());
}

void AppRuntime::Impl::applyApi()
{
    api.reset();
    if (!value("api/enabled").toBool())
        return;
    api::ApiServerConfig cfg;
    cfg.port = quint16(value("api/port").toUInt());
    cfg.token = value("api/token").toString();
    cfg.plugins = [this] { return pluginJson(); };
    api = std::make_unique<api::ApiServer>(*tasks, cfg);
    if (!api->start()) {
        qCWarning(lcWiring) << "API server:" << api->errorString();
        api.reset();
    }
}

void AppRuntime::Impl::applyIsland()
{
    island->setNotifyOnComplete(core->settings().get<bool>(QLatin1String(island::kSettingNotifyOnComplete), true));
    island->setEnabled(core->settings().get<bool>(QLatin1String(island::kSettingEnabled), true));
}

QJsonArray AppRuntime::Impl::pluginJson() const
{
    QJsonArray out;
    if (!plugins)
        return out;
    for (const auto &p : plugins->plugins())
        out.append(QJsonObject{{QStringLiteral("id"), p.info.id}, {QStringLiteral("name"), p.info.name},
                               {QStringLiteral("version"), p.info.version},
                               {QStringLiteral("description"), p.info.description},
                               {QStringLiteral("enabled"), p.enabled}, {QStringLiteral("error"), p.error},
                               {QStringLiteral("kind"), p.kind == plugin::PluginKind::Cpp ? "cpp" : "js"}});
    return out;
}

std::unique_ptr<AppRuntime> AppRuntime::create(const AppWiringOptions &opts, AppSettings *settings)
{
    std::unique_ptr<AppRuntime> rt(new AppRuntime);
    rt->d = std::make_unique<Impl>();
    Impl &d = *rt->d;
    d.settings = settings;
    d.demo = opts.demo;
    if (opts.demo) {
        // The demo's queues follow 按计划启动和停止 like the real ones: off, no schedule is in force or shown.
        auto demo = std::make_unique<DemoTaskManager>();
        DemoTaskManager *dm = demo.get();
        dm->setScheduleEnabled(settings->value(QStringLiteral("queue/scheduleOn")).toBool());
        connect(settings, &AppSettings::changed, rt.get(), [dm](const QString &key, const QVariant &value) {
            if (key == QLatin1String("queue/scheduleOn"))
                dm->setScheduleEnabled(value.toBool());
        });
        d.tasks = std::move(demo);
        return rt;
    }

    auto core = core::makeTaskManagerImpl({.dataDir = opts.dataDir, .maxRetries = d.value("download/retries").toInt()});
    d.core = core.get();
    d.tasks = std::move(core);
    if (!d.core->isStoreOpen())
        return rt;
    d.mirrorSettings();

    // Engines right after construction: restored tasks start on the first event-loop turn.
    d.engines.push_back(http::makeEngine());
    d.engines.push_back(bt::makeEngine(QDir(opts.dataDir).filePath(QStringLiteral("bt")), btSettings(d.core->settings())));
    d.engines.push_back(media::makeHlsEngine());
    d.engines.push_back(media::makeDashEngine());
    for (const auto &e : d.engines)
        d.core->registry().addEngine(e.get());
    d.defaults = std::make_unique<DefaultsAccelerator>([settings](const QString &k) { return settings->value(k); });
    d.core->registry().addAccelerator(d.defaults.get());
    d.applyHooks();
    d.applySchedule();

    d.pluginStore = std::make_unique<StorePluginSettings>(d.core->store());
    QStringList dirs = opts.pluginDirs;
    if (dirs.isEmpty()) {
        dirs = plugin::PluginHost::defaultSearchDirs();
#ifdef HXIDM_PLUGIN_BUILD_DIR
        dirs.append(QStringLiteral(HXIDM_PLUGIN_BUILD_DIR));
#endif
    }
    d.plugins = std::make_unique<plugin::PluginHost>(d.core->registry(), dirs, *d.pluginStore);
    d.plugins->loadAll();
    // The 插件 page shows what the host actually did; the host's own state is in the database, these keys mirror it
    for (const auto &p : shownPlugins(*d.plugins))
        settings->setValue(QStringLiteral("plugins/%1/enabled").arg(p.info.id), p.enabled);
    connect(d.plugins.get(), &plugin::PluginHost::pluginsChanged, rt.get(), &AppRuntime::pluginsChanged);
    d.upstreams = std::make_unique<plugin::UpstreamMonitor>(*d.plugins);
    connect(d.upstreams.get(), &plugin::UpstreamMonitor::changed, rt.get(), &AppRuntime::upstreamsChanged);
    connect(d.plugins.get(), &plugin::PluginHost::taskNote, rt.get(), &AppRuntime::taskNote, Qt::QueuedConnection);
    connect(d.plugins.get(), &plugin::PluginHost::logMessage, rt.get(),
            [](const QString &id, const QString &msg) { qCInfo(lcWiring).noquote() << id << msg; });

    core::Store &store = d.core->store();
    d.rss = std::make_unique<rss::RssService>(*d.tasks, rssStorage(store));
    d.rss->setAutoRefresh(true);
    d.applyApi();
    d.island = std::make_unique<island::IslandProvider>(*d.tasks);
    d.applyIsland();
    connect(d.island.get(), &island::IslandProvider::showRequested, rt.get(), &AppRuntime::showRequested);

    connect(settings, &AppSettings::changed, rt.get(), [&d](const QString &key, const QVariant &value) {
        if (!key.startsWith(QLatin1String("queue/parked/")))
            d.core->settings().setRaw(key, QJsonValue::fromVariant(value));
        if (key.startsWith(QLatin1String("queue/")))
            d.applySchedule();
        else if (key.startsWith(QLatin1String("hooks/")))
            d.applyHooks();
        else if (key.startsWith(QLatin1String("api/")))
            d.applyApi();
        else if (key.startsWith(QLatin1String("island/")))
            d.applyIsland();
    });
    return rt;
}

AppRuntime::~AppRuntime() = default;

TaskManager &AppRuntime::tasks() { return *d->tasks; }
bool AppRuntime::demo() const { return d->demo; }
QString AppRuntime::storeError() const { return d->core ? d->core->store().error() : QString(); }
rss::RssService *AppRuntime::rss() { return d->rss.get(); }
quint16 AppRuntime::apiPort() const { return d->api ? d->api->port() : 0; }

AppPluginHost AppRuntime::pluginHost()
{
    if (d->demo)
        return demoPluginHost();
    AppPluginHost host;
    for (const auto &p : shownPlugins(*d->plugins)) {
        host.plugins.append(p.info);
        host.details.insert(p.info.id, {{QStringLiteral("runtime"), p.kind == plugin::PluginKind::Cpp ? QStringLiteral("cpp")
                                                                                                    : QStringLiteral("js")},
                                        {QStringLiteral("path"), p.path},
                                        {QStringLiteral("error"), p.error}});
    }
    plugin::PluginHost *h = d->plugins.get();
    host.reload = [h](const QString &id) { return h->reload(id); };
    host.setEnabled = [h](const QString &id, bool on) { h->setEnabled(id, on); };
    host.configure = [h](const QString &id, const QJsonObject &s) { h->configure(id, s); };
    return host;
}

AppUpstreams AppRuntime::upstreams()
{
    if (d->demo)
        return demoUpstreams();
    plugin::UpstreamMonitor *mon = d->upstreams.get();
    plugin::PluginHost *host = d->plugins.get();
    AppUpstreams out;
    out.rows = [mon] {
        QList<AppUpstreamRow> rows;
        for (const plugin::UpstreamRow &r : mon->rows())
            rows << AppUpstreamRow{r.source.pluginId, r.source.pluginName, r.source.pluginEnabled, r.source.upstream,
                                   r.status, r.checking};
        return rows;
    };
    out.check = [mon](const QString &id) { id.isEmpty() ? mon->check() : mon->checkPlugin(id); };
    out.pluginFor = [host](const QUrl &url) { return host->upstreamPluginFor(url); };
    return out;
}

void AppRuntime::setUpstreamChecksActive(bool active)
{
    if (d->upstreams)
        d->upstreams->setActive(active);
}

} // namespace hxidm::app
