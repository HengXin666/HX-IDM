// The Qt plugin body shared by the Quark-family plugins: hx.quark (quarkplugin.h) and hx.uc (ucplugin.h) differ
// only in their Profile and their Q_PLUGIN_METADATA. Each owns one QuarkEngine (engine + hook) and its upstream.
#pragma once

#include "quarkengine.h"

#include <hxidm/plugin.h>

namespace hxidm::quark {

class FamilyPlugin : public QObject, public hxidm::Plugin {
public:
    explicit FamilyPlugin(const Profile &profile) : m_engine(profile) {}

    hxidm::PluginInfo info() const override;
    void configure(const QJsonObject &settings) override;
    QList<hxidm::Engine *> engines() override { return {&m_engine}; }
    QList<hxidm::Hook *> hooks() override { return {&m_engine}; }
    QList<hxidm::Upstream> upstreams() const override { return {QuarkEngine::driveUpstream(m_engine.profile())}; }
    std::optional<QFuture<hxidm::UpstreamStatus>> probeUpstream(const QString &upstreamId) override;

private:
    QuarkEngine m_engine;
};

} // namespace hxidm::quark
