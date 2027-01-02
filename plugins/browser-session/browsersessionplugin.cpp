#include "browsersessionplugin.h"

hxidm::PluginInfo BrowserSessionPlugin::info() const
{
    return {QStringLiteral("hx.browser-session"), QStringLiteral("浏览器会话 (Firefox)"), QStringLiteral("1.0.0"),
            QStringLiteral("读本机 Firefox 正在用的配置: 打开的标签页给「浏览器」页, 登录 Cookie 给解析和下载 (只读副本, 不写日志)"),
            hxidm::browser::sessionSettingsSchema()};
}

void BrowserSessionPlugin::configure(const QJsonObject &settings)
{
    m_session.setSettings(hxidm::browser::SessionSettings::fromJson(settings));
}
