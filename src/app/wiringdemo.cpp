#include "wiringparts.h"

#include <QJsonDocument>

namespace hxidm::app {

namespace {
QJsonObject schema(const char *json)
{
    return QJsonDocument::fromJson(QByteArray(json)).object();
}
} // namespace

// --demo: a fixed plugin list so the 插件 page has something to render; switches only persist in AppSettings.
AppPluginHost demoPluginHost()
{
    AppPluginHost host;
    host.plugins = {
        {QStringLiteral("hx.example-resolver"), QStringLiteral("网页媒体嗅探"), QStringLiteral("1.0.0"),
         QStringLiteral("从普通网页里找出视频、音频和 m3u8 地址"),
         schema(R"J({"order":["minSize","types","cookies"],"properties":{
            "minSize":{"type":"integer","title":"最小文件 (KB)","default":512,"description":"更小的资源不列出"},
            "types":{"type":"string","title":"类型","enum":["全部","仅视频","仅音频"],"default":"全部"},
            "cookies":{"type":"boolean","title":"带上浏览器 Cookie","default":true}}})J")},
        {QStringLiteral("hx.example-accelerator"), QStringLiteral("镜像加速"), QStringLiteral("0.3.1"),
         QStringLiteral("为常见开源下载加入就近镜像, 多源并发"),
         schema(R"J({"properties":{"region":{"type":"string","title":"地区","enum":["自动","中国大陆","日本","欧洲"],
            "default":"自动"},"maxMirrors":{"type":"integer","title":"最多镜像数","default":4}}})J")},
        {QStringLiteral("hx.example-cpp"), QStringLiteral("完成后处理"), QStringLiteral("0.1.0"),
         QStringLiteral("下载完成后解压、移动或调用命令 (C++ 钩子)"),
         schema(R"J({"properties":{"unzip":{"type":"boolean","title":"自动解压","default":false},
            "command":{"type":"string","title":"完成后执行","default":"","description":"%f 为文件路径"}}})J")},
        {QStringLiteral("hx.netdisk"), QStringLiteral("网盘解析"), QStringLiteral("0.2.0"),
         QStringLiteral("解析分享链接为直链 (需登录)"),
         schema(R"J({"properties":{"token":{"type":"string","format":"password","title":"访问令牌","default":""}}})J")},
    };
    return host;
}

// --demo: one upstream in each state, fixed times so screenshots stay the same; 检查 does nothing.
AppUpstreams demoUpstreams()
{
    const auto row = [](const char *plugin, const char *pluginName, const char *id, const char *name, const char *url,
                        UpstreamKind kind, UpstreamHealth health, int minute, int ms, const char *error) {
        AppUpstreamRow r{QString::fromUtf8(plugin), QString::fromUtf8(pluginName), true, {}, {}, false};
        r.upstream.id = QString::fromUtf8(id);
        r.upstream.name = QString::fromUtf8(name);
        r.upstream.url = QUrl(QString::fromUtf8(url));
        r.upstream.kind = kind;
        r.status.health = health;
        r.status.error = QString::fromUtf8(error);
        r.status.latencyMs = ms;
        if (minute >= 0)
            r.status.checkedAt = QDateTime(QDate(2027, 1, 1), QTime(14, minute));
        return r;
    };
    using K = UpstreamKind;
    using H = UpstreamHealth;
    const QList<AppUpstreamRow> rows = {
        row("hx.netdisk", "网盘解析", "api", "网盘官方 API", "https://pan.example.com", K::NeedsLogin, H::Ok, 5, 182, ""),
        row("hx.netdisk", "网盘解析", "share", "分享页", "https://pan.example.com/s/", K::OfficialApi, H::NeedsLogin, 5,
            96, "cookie 失效"),
        row("hx.netdisk", "网盘解析", "parse", "第三方解析站", "https://parse.example.net", K::ThirdPartyParse, H::Unknown,
            -1, -1, ""),
        row("hx.example-accelerator", "镜像加速", "list", "镜像列表", "https://mirrors.example.org", K::OfficialApi,
            H::RateLimited, 2, 410, "HTTP 429"),
        row("hx.example-accelerator", "镜像加速", "backup", "备用镜像", "https://mirror2.example.org", K::OfficialApi,
            H::Down, 2, -1, "Connection refused"),
    };
    AppUpstreams out;
    out.rows = [rows] { return rows; };
    out.check = [](const QString &) {};
    out.pluginFor = [](const QUrl &url) {
        return url.host() == QLatin1String("pan.example.com") ? QStringLiteral("hx.netdisk") : QString();
    };
    return out;
}

} // namespace hxidm::app
