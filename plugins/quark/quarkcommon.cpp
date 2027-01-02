#include "quarkcommon.h"

#include <QDir>
#include <QJsonArray>
#include <QStandardPaths>
#include <QUrlQuery>

namespace hxidm::quark {

namespace {
QString str(const QJsonObject &o, const char *key, const QString &fallback = {})
{
    const QJsonValue v = o.value(QLatin1String(key));
    return v.isString() && !v.toString().isEmpty() ? v.toString() : fallback;
}

QJsonObject field(const char *type, const QString &title, const QJsonValue &def, const QString &description = {})
{
    QJsonObject f{{QStringLiteral("type"), QLatin1String(type)}, {QStringLiteral("title"), title},
                  {QStringLiteral("default"), def}};
    if (!description.isEmpty())
        f.insert(QStringLiteral("description"), description);
    return f;
}

bool any(const QString &text, std::initializer_list<const char *> needles)
{
    for (const char *n : needles)
        if (text.contains(QString::fromUtf8(n), Qt::CaseInsensitive))
            return true;
    return false;
}
} // namespace

const Profile &Profile::quark()
{
    static const Profile p{
        QStringLiteral("quark"), QStringLiteral("夸克"), QStringLiteral("https://drive.quark.cn/1/clouddrive"),
        QStringLiteral("ucpro"),
        QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) quark-cloud-drive/2.5.20 "
                       "Chrome/100.0.4896.160 Electron/18.3.5.4-b478491100 Safari/537.36 Channel/pckk_other_ch"),
        QStringLiteral("https://pan.quark.cn"), QStringLiteral("quark.cn"), QStringLiteral("pan.quark.cn"),
        {QStringLiteral("pan.quark.cn")}, QStringLiteral("QUARK"), QStringLiteral("~/.config/quark-dl/config.env")};
    return p;
}

// UC网盘: drive.uc.cn is the web drive and its share pages; fast.uc.cn (文件传输助手) opens the same /s/<id> shares.
const Profile &Profile::uc()
{
    static const Profile p{
        QStringLiteral("uc"), QStringLiteral("UC网盘"), QStringLiteral("https://pc-api.uc.cn/1/clouddrive"),
        QStringLiteral("UCBrowser"),
        QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) uc-cloud-drive/2.5.20 "
                       "Chrome/100.0.4896.160 Electron/18.3.5.4-b478491100 Safari/537.36 Channel/pckk_other_ch"),
        QStringLiteral("https://drive.uc.cn"), QStringLiteral("uc.cn"), QStringLiteral("drive.uc.cn"),
        {QStringLiteral("drive.uc.cn"), QStringLiteral("fast.uc.cn")}, QStringLiteral("UC"), QString()};
    return p;
}

const Profile *Profile::forUrl(const QUrl &url)
{
    for (const Profile *p : {&quark(), &uc()})
        if (parseShareLink(url, *p))
            return p;
    return nullptr;
}

Settings Settings::fromJson(const QJsonObject &o, const Profile &profile)
{
    Settings s;
    s.profile = profile;
    s.cookieSource = str(o, "cookieSource") == QLatin1String("manual") ? CookieSource::Manual : CookieSource::Firefox;
    s.firefoxProfile = str(o, "firefoxProfile");
    s.cookie = str(o, "cookie");
    s.configEnv = str(o, "configEnv", profile.configEnv);
    s.userAgent = str(o, "userAgent");
    s.saveFolder = str(o, "saveFolder", QStringLiteral("来自：分享"));
    s.autoClean = o.value(QLatin1String("autoClean")).toBool(true);
    s.directLink = o.value(QLatin1String("directLink")).toBool(true);
    s.unpackScript = str(o, "unpackScript");
    s.unpackPassword = str(o, "unpackPassword");
    s.apiBase = str(o, "apiBase", profile.apiBase);
    s.stateDir = str(o, "stateDir");
    s.maxFiles = qMax(1, o.value(QLatin1String("maxFiles")).toInt(500));
    s.pollMs = qBound(10, o.value(QLatin1String("pollMs")).toInt(1000), 10000);
    return s;
}

QString Settings::ledgerDir() const
{
    if (!stateDir.isEmpty())
        return expandHome(stateDir);
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/%1-tasks").arg(profile.id);
}

QJsonObject settingsSchema(const Profile &p)
{
    const QString env = p.envPrefix;
    QJsonObject props{
        {QStringLiteral("cookieSource"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}, {QStringLiteral("title"), QStringLiteral("Cookie 来源")},
                     {QStringLiteral("enum"), QJsonArray{QStringLiteral("firefox"), QStringLiteral("manual")}},
                     {QStringLiteral("default"), QStringLiteral("firefox")},
                     {QStringLiteral("description"), QStringLiteral("firefox: 读 Firefox 登录态, 读不到再用 config.env 与下面的 Cookie")}}},
        {QStringLiteral("firefoxProfile"), field("string", QStringLiteral("Firefox 配置目录"), QString(),
                                                 QStringLiteral("留空自动找默认配置 (~/.mozilla/firefox, ~/.config/mozilla/firefox)"))},
        {QStringLiteral("cookie"), [] {
             QJsonObject f = field("string", QStringLiteral("手动 Cookie"), QString());
             f.insert(QStringLiteral("secret"), true);
             f.insert(QStringLiteral("format"), QStringLiteral("password"));
             return f;
         }()},
        {QStringLiteral("configEnv"), field("string", QStringLiteral("config.env 配置文件"), p.configEnv,
                                            QStringLiteral("%1_COOKIE / %1_UA 的回退来源").arg(env))},
        {QStringLiteral("userAgent"), field("string", QStringLiteral("User-Agent"), QString(),
                                            QStringLiteral("留空用 %1_UA 或%2 PC 客户端 UA").arg(env, p.name))},
        {QStringLiteral("directLink"), field("boolean", QStringLiteral("先不转存直接下载"), true,
                                             QStringLiteral("用分享自己的下载接口取直链, 不占网盘容量; 超出游客大小限制或被拒时自动改走转存"))},
        {QStringLiteral("saveFolder"), field("string", QStringLiteral("转存目录"), QStringLiteral("来自：分享"))},
        {QStringLiteral("autoClean"), field("boolean", QStringLiteral("下载后删除本次转存"), true,
                                            QStringLiteral("只删本任务转存出来的条目; 下载失败的部分保留在网盘"))},
        {QStringLiteral("unpackScript"), field("string", QStringLiteral("解压脚本 quark-unpack.py"), QString(),
                                               QStringLiteral("留空或不存在时用内置的同算法版本"))},
        {QStringLiteral("unpackPassword"), [] {
             QJsonObject f = field("string", QStringLiteral("默认解压密码"), QString());
             f.insert(QStringLiteral("secret"), true);
             f.insert(QStringLiteral("format"), QStringLiteral("password"));
             return f;
         }()},
        {QStringLiteral("maxFiles"), field("integer", QStringLiteral("单个分享最多文件数"), 500)},
    };
    const QJsonArray order{QStringLiteral("cookieSource"), QStringLiteral("firefoxProfile"), QStringLiteral("cookie"),
                           QStringLiteral("configEnv"), QStringLiteral("userAgent"), QStringLiteral("saveFolder"),
                           QStringLiteral("directLink"), QStringLiteral("autoClean"), QStringLiteral("unpackScript"), QStringLiteral("unpackPassword"),
                           QStringLiteral("maxFiles")};
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("object")}, {QStringLiteral("properties"), props},
                       {QStringLiteral("order"), order}};
}

std::optional<ShareLink> parseShareLink(const QUrl &url, const Profile &profile)
{
    if (!profile.shareHosts.contains(url.host().toLower()))
        return std::nullopt;
    const QStringList parts = url.path().split(u'/', Qt::SkipEmptyParts);
    if (parts.size() < 2 || (parts[0] != QLatin1String("s") && parts[0] != QLatin1String("share")) || parts[1].isEmpty())
        return std::nullopt;
    for (QChar c : parts[1])
        if (!c.isLetterOrNumber() || c.unicode() > 127)
            return std::nullopt;
    const QUrlQuery q(url);
    ShareLink link{parts[1], q.queryItemValue(QStringLiteral("pwd"), QUrl::FullyDecoded)};
    if (link.passcode.isEmpty())
        link.passcode = q.queryItemValue(QStringLiteral("passcode"), QUrl::FullyDecoded);
    return link;
}

QString kindKey(ErrorKind k)
{
    switch (k) {
    case ErrorKind::None: return {};
    case ErrorKind::Login: return QStringLiteral("login");
    case ErrorKind::Passcode: return QStringLiteral("passcode");
    case ErrorKind::ShareGone: return QStringLiteral("gone");
    case ErrorKind::NoSpace: return QStringLiteral("space");
    case ErrorKind::Network: return QStringLiteral("network");
    case ErrorKind::Api: return QStringLiteral("api");
    case ErrorKind::Download: return QStringLiteral("download");
    case ErrorKind::Disk: return QStringLiteral("disk");
    }
    return {};
}

ErrorKind kindFromKey(const QString &key)
{
    for (auto k : {ErrorKind::Login, ErrorKind::Passcode, ErrorKind::ShareGone, ErrorKind::NoSpace, ErrorKind::Network,
                   ErrorKind::Api, ErrorKind::Download, ErrorKind::Disk})
        if (kindKey(k) == key)
            return k;
    return ErrorKind::None;
}

QString stepTitle(ApiStep step)
{
    switch (step) {
    case ApiStep::Token: return QStringLiteral("获取分享令牌");
    case ApiStep::Detail: return QStringLiteral("读取分享内容");
    case ApiStep::Folder: return QStringLiteral("准备转存目录");
    case ApiStep::Save: return QStringLiteral("转存");
    case ApiStep::Task: return QStringLiteral("等待转存");
    case ApiStep::List: return QStringLiteral("列出网盘目录");
    case ApiStep::Info: return QStringLiteral("读取转存文件");
    case ApiStep::Link: return QStringLiteral("获取下载直链");
    case ApiStep::Direct: return QStringLiteral("直接获取分享直链");
    case ApiStep::Delete: return QStringLiteral("删除网盘文件");
    }
    return {};
}

// Codes seen from drive(-pc).quark.cn: 31001/31004/20002 login, 41008 passcode missing, 41007/41009/24000 wrong
// passcode, 41004/41006/41010/41011/41012/41031/24001/40401 share gone, 32003/23017 (and 23018 on save) no space.
// Quark often wraps these in HTTP 4xx, so the body decides before the status.
Error classify(ApiStep step, int httpStatus, int code, const QString &message, bool hadPasscode, const Profile &p)
{
    const QString detail = message.isEmpty() ? QStringLiteral("code %1").arg(code) : message;
    const auto in = [code](std::initializer_list<int> codes) { return std::find(codes.begin(), codes.end(), code) != codes.end(); };
    if (in({31001, 31004, 20002}) || httpStatus == 401 || any(message, {"require login", "登录"}))
        return {ErrorKind::Login, QStringLiteral("未登录%1: %2 (在 Firefox 登录 %3 或在插件设置填 Cookie)").arg(p.name, detail, p.loginHost)};
    if (step == ApiStep::Token && (in({41007, 41008, 41009, 24000}) || any(message, {"提取码", "passcode"}))) {
        return {ErrorKind::Passcode, hadPasscode && code != 41008 ? QStringLiteral("提取码错误")
                                                                   : QStringLiteral("需要提取码")};
    }
    if (in({41004, 41006, 41010, 41011, 41012, 41031, 24001, 40401})
        || any(message, {"失效", "过期", "取消", "不存在", "违规", "share expired", "not exist"}))
        return {ErrorKind::ShareGone, QStringLiteral("分享失效: %1").arg(detail)};
    if (step == ApiStep::Direct && code == 23018)
        return {ErrorKind::Login, QStringLiteral("未登录%1: 超出游客可直接下载的大小 (%2)").arg(p.name, detail)};
    if (in({32003, 23017}) || (step == ApiStep::Save && code == 23018) || any(message, {"capacity", "容量", "空间不足"}))
        return {ErrorKind::NoSpace, QStringLiteral("网盘容量不足: %1").arg(detail)};
    if (step == ApiStep::Link && code == 23018)
        return {ErrorKind::Login, QStringLiteral("未登录%1: 游客不能取直链 (%2)").arg(p.name, detail)};
    if (httpStatus == 0)
        return {ErrorKind::Network, QStringLiteral("%1失败: 网络错误 %2").arg(stepTitle(step), detail)};
    return {ErrorKind::Api, QStringLiteral("%1失败: %2").arg(stepTitle(step), detail)};
}

bool fallsBackToSave(const Error &error)
{
    return error.kind == ErrorKind::Login || error.kind == ErrorKind::NoSpace || error.kind == ErrorKind::Api;
}

QString expandHome(const QString &path)
{
    if (path == QLatin1String("~") || path.startsWith(QLatin1String("~/")))
        return QDir::homePath() + path.mid(1);
    return path;
}

QString safePart(const QString &part)
{
    QString s = part;
    s.replace(u'/', u'_').replace(u'\\', u'_').remove(QChar(0));
    s = s.trimmed();
    while (s.startsWith(u'.'))
        s.remove(0, 1);
    if (s.isEmpty())
        s = QStringLiteral("file");
    return s.left(240);
}

} // namespace hxidm::quark
