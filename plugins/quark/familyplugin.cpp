#include "familyplugin.h"

namespace hxidm::quark {

hxidm::PluginInfo FamilyPlugin::info() const
{
    const Profile &p = m_engine.profile();
    const bool quark = p.id == QLatin1String("quark");
    return {QStringLiteral("hx.") + p.id, quark ? QStringLiteral("夸克网盘分享") : QStringLiteral("UC网盘分享"),
            QStringLiteral("1.1.0"),
            QStringLiteral("粘贴 %1/s/… 链接: 先不转存直接取直链分片下载; 游客超限或被拒时转存到「来自：分享」, 下载完只删本次转存; "
                           "可命名并解压").arg(p.loginHost),
            settingsSchema(p)};
}

void FamilyPlugin::configure(const QJsonObject &settings)
{
    m_engine.setSettings(Settings::fromJson(settings, m_engine.profile()));
}

std::optional<QFuture<hxidm::UpstreamStatus>> FamilyPlugin::probeUpstream(const QString &upstreamId)
{
    if (upstreamId != QuarkEngine::driveUpstream(m_engine.profile()).id)
        return std::nullopt;
    return m_engine.probeDrive();
}

} // namespace hxidm::quark
