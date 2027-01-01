// A script plugin (manifest.json + main.js) presented as a hxidm::Plugin, so the host treats
// C++ and JS plugins the same way.
#pragma once

#include "plugin/jsmanifest.h"
#include "plugin/jsruntime.h"

#include <memory>

namespace hxidm::plugin {

class JsPlugin final : public Plugin {
public:
    JsPlugin(JsManifest manifest, std::chrono::milliseconds timeout, LogFn log);
    ~JsPlugin() override;

    // Starts the runtime and evaluates main.js. Returns an error or empty.
    QString start(const QJsonObject &settings);

    PluginInfo info() const override { return m_manifest.info; }
    void configure(const QJsonObject &settings) override;
    QList<Resolver *> resolvers() override;
    QList<Accelerator *> accelerators() override;
    QList<Hook *> hooks() override;
    QList<Upstream> upstreams() const override { return m_manifest.upstreams; }
    std::optional<QFuture<UpstreamStatus>> probeUpstream(const QString &upstreamId) override;   // main.js probe(id), if exported
    int priority() const { return m_manifest.priority; }

private:
    JsManifest m_manifest;
    std::chrono::milliseconds m_timeout;
    LogFn m_log;
    std::shared_ptr<JsRuntime> m_runtime;
    std::unique_ptr<Resolver> m_resolver;
    std::unique_ptr<Accelerator> m_accelerator;
    std::unique_ptr<Hook> m_hook;
};

} // namespace hxidm::plugin
