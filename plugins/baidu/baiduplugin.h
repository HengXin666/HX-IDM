// Qt plugin hx.baidu: 百度网盘 share links (plugins/baidu). Loaded by PluginHost from <app>/plugins.
#pragma once

#include "baiduengine.h"

#include <hxidm/plugin.h>

class BaiduPlugin : public QObject, public hxidm::Plugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID HxIdmPlugin_iid FILE "baidu.json")
    Q_INTERFACES(hxidm::Plugin)
public:
    hxidm::PluginInfo info() const override
    {
        return {QStringLiteral("hx.baidu"), QStringLiteral("百度网盘分享"), QStringLiteral("1.0.0"),
                QStringLiteral("粘贴 pan.baidu.com/s/… 链接: 用火狐里的百度登录验证提取码、列出文件; 先试不转存直接下载, 被拒时转存到临时目录, "
                               "取直链 (UA pan.baidu.com) 分片下载, 下完删除临时目录. 非超级会员受百度限速"),
                hxidm::baidu::settingsSchema()};
    }
    void configure(const QJsonObject &settings) override { m_engine.setSettings(hxidm::baidu::Settings::fromJson(settings)); }
    QList<hxidm::Engine *> engines() override { return {&m_engine}; }
    QList<hxidm::Hook *> hooks() override { return {&m_engine}; }
    QList<hxidm::Upstream> upstreams() const override { return {hxidm::baidu::BaiduEngine::panUpstream()}; }
    std::optional<QFuture<hxidm::UpstreamStatus>> probeUpstream(const QString &upstreamId) override
    {
        if (upstreamId != hxidm::baidu::BaiduEngine::panUpstream().id)
            return std::nullopt;
        return m_engine.probePan();
    }

private:
    hxidm::baidu::BaiduEngine m_engine;
};
