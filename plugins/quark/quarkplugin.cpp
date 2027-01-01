#include "quarkplugin.h"

hxidm::PluginInfo QuarkPlugin::info() const
{
    return {QStringLiteral("hx.quark"), QStringLiteral("夸克网盘分享"), QStringLiteral("1.0.0"),
            QStringLiteral("粘贴 pan.quark.cn/s/… 链接: 转存到「来自：分享」, 取直链分片下载, 下载完只删本次转存; 可命名并解压"),
            hxidm::quark::settingsSchema()};
}

void QuarkPlugin::configure(const QJsonObject &settings)
{
    m_engine.setSettings(hxidm::quark::Settings::fromJson(settings));
}

std::optional<QFuture<hxidm::UpstreamStatus>> QuarkPlugin::probeUpstream(const QString &upstreamId)
{
    if (upstreamId != hxidm::quark::QuarkEngine::driveUpstream().id)
        return std::nullopt;
    return m_engine.probeDrive();
}
