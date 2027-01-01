// Qt plugin wrapper of the Quark share engine (plugins/quark). Loaded by PluginHost from <app>/plugins.
#pragma once

#include "quarkengine.h"

#include <hxidm/plugin.h>

class QuarkPlugin : public QObject, public hxidm::Plugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID HxIdmPlugin_iid FILE "quark.json")
    Q_INTERFACES(hxidm::Plugin)
public:
    hxidm::PluginInfo info() const override;
    void configure(const QJsonObject &settings) override;
    QList<hxidm::Engine *> engines() override { return {&m_engine}; }
    QList<hxidm::Hook *> hooks() override { return {&m_engine}; }
    QList<hxidm::Upstream> upstreams() const override { return {hxidm::quark::QuarkEngine::driveUpstream()}; }
    std::optional<QFuture<hxidm::UpstreamStatus>> probeUpstream(const QString &upstreamId) override;

private:
    hxidm::quark::QuarkEngine m_engine;
};
