#include "plugin/jsplugin.h"

#include "plugin/jsconvert.h"
#include "plugin/upstreamjson.h"

namespace hxidm::plugin {

namespace {

class JsResolver final : public Resolver {
public:
    JsResolver(const JsManifest &m, std::shared_ptr<JsRuntime> rt) : m_manifest(m), m_runtime(std::move(rt)) {}
    QString id() const override { return m_manifest.info.id; }
    QString name() const override { return m_manifest.info.name; }
    bool matches(const QUrl &url) const override { return m_manifest.matchesUrl(url.toString()); }
    int priority() const override { return m_manifest.priority; }
    QFuture<ResolveResult> resolve(const QUrl &url, const QHash<QString, QString> &headers) override
    {
        return m_runtime->call(QStringLiteral("resolve"), {url.toString(), headersToJson(headers)})
            .then([](const CallResult &r) { return resolveResultFrom(r); });
    }

private:
    const JsManifest &m_manifest;
    std::shared_ptr<JsRuntime> m_runtime;
};

class JsAccelerator final : public Accelerator {
public:
    JsAccelerator(const JsManifest &m, std::shared_ptr<JsRuntime> rt, LogFn log)
        : m_manifest(m), m_runtime(std::move(rt)), m_log(std::move(log))
    {
    }
    QString id() const override { return m_manifest.info.id; }
    int priority() const override { return m_manifest.priority; }
    bool applies(const TaskSpec &spec) const override { return m_manifest.matchesUrl(spec.source); }
    QFuture<TaskSpec> accelerate(TaskSpec spec) override
    {
        return m_runtime->call(QStringLiteral("accelerate"), {specToJson(spec)})
            .then([spec, log = m_log](const CallResult &r) {
                if (!r.ok) {
                    log(QStringLiteral("accelerate failed, spec unchanged: %1").arg(r.error));
                    return spec;
                }
                return r.value.isObject() ? specFromJson(r.value, spec) : spec;
            });
    }

private:
    const JsManifest &m_manifest;
    std::shared_ptr<JsRuntime> m_runtime;
    LogFn m_log;
};

class JsHook final : public Hook {
public:
    JsHook(const JsManifest &m, std::shared_ptr<JsRuntime> rt, LogFn log)
        : m_manifest(m), m_runtime(std::move(rt)), m_log(std::move(log))
    {
    }
    QString id() const override { return m_manifest.info.id; }
    void onEvent(const TaskEvent &event) override
    {
        m_runtime->call(QStringLiteral("onEvent"), {eventToJson(event)}).then([log = m_log](const CallResult &r) {
            if (!r.ok)
                log(QStringLiteral("onEvent failed: %1").arg(r.error));
        });
    }

private:
    const JsManifest &m_manifest;
    std::shared_ptr<JsRuntime> m_runtime;
    LogFn m_log;
};

} // namespace

JsPlugin::JsPlugin(JsManifest manifest, std::chrono::milliseconds timeout, LogFn log)
    : m_manifest(std::move(manifest)), m_timeout(timeout), m_log(std::move(log))
{
}

JsPlugin::~JsPlugin() = default;

QString JsPlugin::start(const QJsonObject &settings)
{
    m_runtime = std::make_shared<JsRuntime>(m_manifest.mainScript, m_timeout, m_log);
    if (QString error = m_runtime->load(settings); !error.isEmpty()) {
        m_runtime.reset();
        return error;
    }
    struct Need {
        JsKind kind;
        const char *fn;
    };
    for (const Need need : {Need{JsKind::Resolver, "resolve"}, Need{JsKind::Accelerator, "accelerate"},
                            Need{JsKind::Hook, "onEvent"}}) {
        if (m_manifest.has(need.kind) && !m_runtime->exports(QLatin1String(need.fn))) {
            m_runtime.reset();
            return QStringLiteral("main.js does not export %1()").arg(QLatin1String(need.fn));
        }
    }
    if (m_manifest.has(JsKind::Resolver))
        m_resolver = std::make_unique<JsResolver>(m_manifest, m_runtime);
    if (m_manifest.has(JsKind::Accelerator))
        m_accelerator = std::make_unique<JsAccelerator>(m_manifest, m_runtime, m_log);
    if (m_manifest.has(JsKind::Hook))
        m_hook = std::make_unique<JsHook>(m_manifest, m_runtime, m_log);
    return {};
}

void JsPlugin::configure(const QJsonObject &settings)
{
    if (m_runtime)
        m_runtime->setSettings(settings);
}

QList<Resolver *> JsPlugin::resolvers()
{
    return m_resolver ? QList<Resolver *>{m_resolver.get()} : QList<Resolver *>{};
}

QList<Accelerator *> JsPlugin::accelerators()
{
    return m_accelerator ? QList<Accelerator *>{m_accelerator.get()} : QList<Accelerator *>{};
}

std::optional<QFuture<UpstreamStatus>> JsPlugin::probeUpstream(const QString &upstreamId)
{
    if (!m_runtime || !m_runtime->exports(QStringLiteral("probe")))
        return std::nullopt;
    return m_runtime->call(QStringLiteral("probe"), {upstreamId}).then([](const CallResult &r) {
        if (r.ok)
            return upstreamStatusFromJson(r.value);
        UpstreamStatus s;
        s.error = QStringLiteral("probe() failed: %1").arg(r.error);
        return s;
    });
}

QList<Hook *> JsPlugin::hooks()
{
    return m_hook ? QList<Hook *>{m_hook.get()} : QList<Hook *>{};
}

} // namespace hxidm::plugin
