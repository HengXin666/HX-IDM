#include "plugin/pluginhost.h"

#include "plugin/jsplugin.h"
#include "plugin/proxies.h"
#include "plugin/upstreamprober.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QDir>
#include <QJsonArray>
#include <QLibrary>
#include <QLoggingCategory>
#include <QPluginLoader>
#include <QStandardPaths>

Q_LOGGING_CATEGORY(lcPlugin, "hxidm.plugin")

namespace hxidm::plugin {

struct PluginHost::Entry {
    PluginRecord record;
    std::optional<JsManifest> manifest;          // js only
    std::unique_ptr<QPluginLoader> loader;       // cpp only
    std::unique_ptr<JsPlugin> js;
    Plugin *instance = nullptr;
    std::shared_ptr<PluginGate> gate = std::make_shared<PluginGate>();
};

namespace {

template<class Proxy, class Target, class Make, class Register>
void attachAll(std::map<QString, std::unique_ptr<Proxy>> &proxies, const QString &pluginId,
               const QList<Target *> &targets, const std::shared_ptr<PluginGate> &gate, Make make, Register reg)
{
    for (Target *t : targets) {
        const QString key = pluginId + QLatin1Char('/') + t->id();
        auto &slot = proxies[key];
        if (!slot) {
            slot = make(t);
            reg(slot.get());
        }
        slot->attach(t, gate);
    }
}

template<class Proxy>
void detachAll(std::map<QString, std::unique_ptr<Proxy>> &proxies, const QString &pluginId)
{
    const QString prefix = pluginId + QLatin1Char('/');
    for (auto &[key, proxy] : proxies) {
        if (key.startsWith(prefix))
            proxy->detach();
    }
}

} // namespace

PluginHost::PluginHost(Registry &registry, QStringList searchDirs, PluginSettingsStore &store, QObject *parent)
    : QObject(parent), m_registry(registry), m_searchDirs(std::move(searchDirs)), m_store(store)
    , m_prober(new UpstreamProber(this))
{
}

PluginHost::~PluginHost()
{
    for (auto &e : m_entries)
        deactivate(*e);
}

QStringList PluginHost::defaultSearchDirs()
{
    return {
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/plugins"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/plugins"),
    };
}

void PluginHost::loadAll()
{
    for (const QString &dir : std::as_const(m_searchDirs))
        scanDir(dir);
    emit pluginsChanged();
}

void PluginHost::scanDir(const QString &path)
{
    const QDir dir(path);
    for (const QFileInfo &fi : dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Name)) {
        const QString abs = fi.absoluteFilePath();
        const bool known = std::any_of(m_entries.begin(), m_entries.end(),
                                       [&](const auto &e) { return e->record.path == abs; });
        if (known)
            continue;
        if (fi.isDir() && QFileInfo::exists(abs + QStringLiteral("/manifest.json")))
            addJs(abs);
        else if (fi.isFile() && QLibrary::isLibrary(abs))
            addCpp(abs);
    }
}

void PluginHost::addJs(const QString &dir)
{
    auto e = std::make_unique<Entry>();
    e->record.kind = PluginKind::Js;
    e->record.path = dir;
    auto parsed = parseJsManifest(dir);
    if (auto *error = std::get_if<QString>(&parsed)) {
        e->record.info.id = QFileInfo(dir).fileName();
        e->record.error = *error;
    } else {
        e->manifest = std::get<JsManifest>(std::move(parsed));
        e->record.info = e->manifest->info;
    }
    addEntry(std::move(e));
}

void PluginHost::addCpp(const QString &file)
{
    auto e = std::make_unique<Entry>();
    e->record.kind = PluginKind::Cpp;
    e->record.path = file;
    e->record.info.id = QFileInfo(file).completeBaseName();
    e->loader = std::make_unique<QPluginLoader>(file);
    if (e->loader->metaData().value(QLatin1String("IID")).toString() != QLatin1String(HxIdmPlugin_iid)) {
        qCDebug(lcPlugin) << "skipping non hx-idm library" << file;
        return;
    }
    instantiate(*e);
    addEntry(std::move(e));
}

void PluginHost::addEntry(std::unique_ptr<Entry> entry)
{
    Entry &e = *entry;
    if (e.record.error.isEmpty() && find(e.record.info.id))
        e.record.error = QStringLiteral("duplicate plugin id %1").arg(e.record.info.id);
    m_entries.push_back(std::move(entry));
    e.record.enabled = e.record.error.isEmpty() && m_store.enabled(e.record.info.id).value_or(true);
    if (e.record.enabled)
        e.record.enabled = activate(e);
    if (!e.record.error.isEmpty())
        qCWarning(lcPlugin) << "plugin" << e.record.info.id << "failed:" << e.record.error;
}

PluginHost::Entry *PluginHost::find(const QString &id) const
{
    for (const auto &e : m_entries) {
        if (e->record.info.id == id && !e->record.error.startsWith(QLatin1String("duplicate")))
            return e.get();
    }
    return nullptr;
}

QList<PluginRecord> PluginHost::plugins() const
{
    QList<PluginRecord> out;
    for (const auto &e : m_entries)
        out << e->record;
    return out;
}

void PluginHost::instantiate(Entry &e)
{
    if (e.record.kind == PluginKind::Cpp) {
        e.record.error.clear();
        QObject *root = e.loader->instance();
        e.instance = qobject_cast<Plugin *>(root);
        if (!e.instance) {
            e.record.error = root ? QStringLiteral("library does not implement hxidm::Plugin") : e.loader->errorString();
            return;
        }
        e.record.info = e.instance->info();
        e.instance->configure(effectiveSettings(e));
        if (root->metaObject()->indexOfSignal("taskNote(quint64,QString)") >= 0)
            connect(root, SIGNAL(taskNote(quint64,QString)), this, SIGNAL(taskNote(quint64,QString)), Qt::UniqueConnection);
        return;
    }
    if (!e.manifest)
        return;   // record.error already says why
    e.record.error.clear();
    const QString id = e.record.info.id;
    auto js = std::make_unique<JsPlugin>(*e.manifest, m_timeout, [this, id](const QString &msg) {
        qCInfo(lcPlugin).noquote() << id << msg;
        emit logMessage(id, msg);
    });
    if (QString error = js->start(effectiveSettings(e)); !error.isEmpty()) {
        e.record.error = error;
        return;
    }
    e.js = std::move(js);
    e.instance = e.js.get();
}

bool PluginHost::activate(Entry &e)
{
    if (!e.instance)
        instantiate(e);
    if (!e.instance)
        return false;
    attach(e);
    e.gate->open.store(true);
    return true;
}

void PluginHost::deactivate(Entry &e)
{
    e.gate->open.store(false);
    if (e.record.kind == PluginKind::Js) {
        detach(e);
        e.instance = nullptr;
        e.js.reset();
    }
}

void PluginHost::attach(Entry &e)
{
    const QString id = e.record.info.id;
    Plugin &p = *e.instance;
    attachAll(m_resolvers, id, p.resolvers(), e.gate,
              [](Resolver *r) { return std::make_unique<ResolverProxy>(r->id(), r->name(), r->priority()); },
              [this](Resolver *r) { m_registry.addResolver(r); });
    attachAll(m_accelerators, id, p.accelerators(), e.gate,
              [](Accelerator *a) { return std::make_unique<AcceleratorProxy>(a->id(), a->priority()); },
              [this](Accelerator *a) { m_registry.addAccelerator(a); });
    attachAll(m_hooks, id, p.hooks(), e.gate, [](Hook *h) { return std::make_unique<HookProxy>(h->id()); },
              [this](Hook *h) { m_registry.addHook(h); });
    attachAll(m_engines, id, p.engines(), e.gate,
              [](Engine *g) { return std::make_unique<EngineProxy>(g->id(), g->schemes()); },
              [this](Engine *g) { m_registry.addEngine(g); });
    attachAll(m_cookieSources, id, p.cookieSources(), e.gate,
              [](CookieSource *c) { return std::make_unique<CookieSourceProxy>(c->id(), c->name(), c->priority()); },
              [this](CookieSource *c) { m_registry.addCookieSource(c); });
    for (CookieSource *c : p.cookieSources())
        m_cookieSources[id + QLatin1Char('/') + c->id()]->setPriority(c->priority());
    for (Resolver *r : p.resolvers())   // a reload may change the manifest's priority
        m_resolvers[id + QLatin1Char('/') + r->id()]->setPriority(r->priority());
    for (Accelerator *a : p.accelerators())
        m_accelerators[id + QLatin1Char('/') + a->id()]->setPriority(a->priority());
}

void PluginHost::detach(Entry &e)
{
    const QString id = e.record.info.id;
    detachAll(m_resolvers, id);
    detachAll(m_accelerators, id);
    detachAll(m_hooks, id);
    detachAll(m_engines, id);
    detachAll(m_cookieSources, id);
}

QJsonObject PluginHost::effectiveSettings(const Entry &e) const
{
    return withSchemaDefaults(e.record.info.settingsSchema, m_store.settings(e.record.info.id));
}

bool PluginHost::setEnabled(const QString &id, bool enabled)
{
    Entry *e = find(id);
    if (!e)
        return false;
    m_store.setEnabled(id, enabled);
    if (enabled && !e->record.enabled)
        e->record.enabled = activate(*e);
    else if (!enabled && e->record.enabled) {
        deactivate(*e);
        e->record.enabled = false;
    }
    emit pluginsChanged();
    return e->record.enabled == enabled;
}

bool PluginHost::configure(const QString &id, const QJsonObject &settings)
{
    Entry *e = find(id);
    if (!e)
        return false;
    m_store.setSettings(id, settings);
    if (e->instance)
        e->instance->configure(effectiveSettings(*e));
    return true;
}

bool PluginHost::reload(const QString &id)
{
    Entry *e = find(id);
    if (!e)
        return false;
    const bool wasEnabled = e->record.enabled;
    e->gate->open.store(false);
    detach(*e);
    e->instance = nullptr;
    e->js.reset();
    if (e->record.kind == PluginKind::Cpp) {
        e->loader->unload();
    } else {
        auto parsed = parseJsManifest(e->record.path);
        if (auto *error = std::get_if<QString>(&parsed)) {
            e->record.error = *error;
            e->manifest.reset();
        } else {
            e->manifest = std::get<JsManifest>(std::move(parsed));
            e->record.info = e->manifest->info;
        }
    }
    e->record.enabled = false;
    if (wasEnabled)
        e->record.enabled = activate(*e);
    else if (e->record.kind == PluginKind::Cpp)
        instantiate(*e);
    emit pluginsChanged();
    return e->record.error.isEmpty();
}

QList<Upstream> PluginHost::upstreamsOf(const Entry &e) const
{
    if (e.record.kind == PluginKind::Js)
        return e.manifest ? e.manifest->upstreams : QList<Upstream>{};
    return e.instance ? e.instance->upstreams() : QList<Upstream>{};
}

QList<PluginUpstream> PluginHost::upstreams() const
{
    QList<PluginUpstream> out;
    for (const auto &e : m_entries) {
        if (find(e->record.info.id) != e.get())
            continue;
        for (const Upstream &u : upstreamsOf(*e))
            out << PluginUpstream{e->record.info.id, e->record.info.name, e->record.enabled, u};
    }
    return out;
}

QString PluginHost::cookieFor(const Entry &e, const QString &domain) const
{
    const QJsonObject s = effectiveSettings(e);
    const QString perDomain = s.value(QLatin1String("cookies")).toObject().value(domain).toString();
    return perDomain.isEmpty() ? s.value(QLatin1String("cookie")).toString() : perDomain;
}

void PluginHost::setProbeTimeout(std::chrono::milliseconds timeout)
{
    m_prober->setTimeout(timeout);
}

QFuture<UpstreamStatus> PluginHost::probeUpstream(const QString &pluginId, const QString &upstreamId)
{
    const auto answer = [](QString error) {
        UpstreamStatus s;
        s.error = std::move(error);
        return QtFuture::makeReadyValueFuture(s);
    };
    Entry *e = find(pluginId);
    if (!e)
        return answer(QStringLiteral("no plugin %1").arg(pluginId));
    const QList<Upstream> list = upstreamsOf(*e);
    const auto it = std::find_if(list.begin(), list.end(), [&](const Upstream &u) { return u.id == upstreamId; });
    if (it == list.end())
        return answer(QStringLiteral("no upstream %1").arg(upstreamId));
    if (!e->record.enabled || !e->instance)
        return answer(QStringLiteral("插件已停用"));

    if (auto custom = e->instance->probeUpstream(upstreamId)) {
        auto clock = std::make_shared<QElapsedTimer>();
        clock->start();
        return custom->then(this, [clock](UpstreamStatus s) {
            if (s.latencyMs < 0)
                s.latencyMs = int(clock->elapsed());
            return s;
        });
    }
    if (it->probe.url.isEmpty())
        return answer(QStringLiteral("没有健康检查"));
    return m_prober->run(it->probe, cookieFor(*e, it->probe.cookieDomain));
}

QString PluginHost::upstreamPluginFor(const QUrl &url) const
{
    for (const auto &e : m_entries) {
        if (!e->record.enabled || !e->instance || upstreamsOf(*e).isEmpty())
            continue;
        const QList<Resolver *> resolvers = e->instance->resolvers();
        const QList<Engine *> engines = e->instance->engines();   // a site plugin can be an engine (share -> job)
        TaskSpec spec;
        spec.source = url.toString();
        if (std::any_of(resolvers.begin(), resolvers.end(), [&](Resolver *r) { return r->matches(url); })
            || std::any_of(engines.begin(), engines.end(), [&](Engine *g) { return g->score(spec) > 0; }))
            return e->record.info.id;
    }
    return {};
}

} // namespace hxidm::plugin
