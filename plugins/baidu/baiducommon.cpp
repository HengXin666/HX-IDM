#include "baiducommon.h"

#include <credentials.h>

#include <QJsonArray>
#include <algorithm>
#include <QStandardPaths>
#include <QUrlQuery>

namespace hxidm::baidu {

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

QJsonObject secret(const QString &title, const QString &description)
{
    QJsonObject f = field("string", title, QString(), description);
    f.insert(QStringLiteral("secret"), true);
    f.insert(QStringLiteral("format"), QStringLiteral("password"));
    return f;
}

bool any(const QString &text, std::initializer_list<const char *> needles)
{
    for (const char *n : needles)
        if (text.contains(QString::fromUtf8(n), Qt::CaseInsensitive))
            return true;
    return false;
}

bool idChars(const QString &s)
{
    if (s.isEmpty())
        return false;
    for (QChar c : s)
        if (c.unicode() > 127 || !(c.isLetterOrNumber() || c == u'-' || c == u'_'))
            return false;
    return true;
}

const QString kDesktopUa = QStringLiteral("Mozilla/5.0 (X11; Linux x86_64; rv:133.0) Gecko/20100101 Firefox/133.0");
} // namespace

Settings Settings::fromJson(const QJsonObject &o)
{
    Settings s;
    s.cookieSource = str(o, "cookieSource") == QLatin1String("manual") ? CookieSource::Manual : CookieSource::Firefox;
    s.firefoxProfile = str(o, "firefoxProfile");
    s.cookie = str(o, "cookie");
    s.userAgent = str(o, "userAgent");
    s.accessToken = str(o, "accessToken");
    s.directLink = o.value(QLatin1String("directLink")).toBool(true);
    s.saveFolder = str(o, "saveFolder", QStringLiteral("/HX-IDM 临时"));
    if (!s.saveFolder.startsWith(u'/'))
        s.saveFolder.prepend(u'/');
    while (s.saveFolder.size() > 1 && s.saveFolder.endsWith(u'/'))
        s.saveFolder.chop(1);
    s.autoClean = o.value(QLatin1String("autoClean")).toBool(true);
    s.apiBase = str(o, "apiBase", QLatin1String(kApiBase));
    s.stateDir = str(o, "stateDir");
    s.maxFiles = qMax(1, o.value(QLatin1String("maxFiles")).toInt(500));
    s.pollMs = qBound(10, o.value(QLatin1String("pollMs")).toInt(1000), 10000);
    return s;
}

QString Settings::ledgerDir() const
{
    if (!stateDir.isEmpty())
        return quark::expandHome(stateDir);
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/baidu-tasks");
}

QJsonObject settingsSchema()
{
    const QJsonObject props{
        {QStringLiteral("cookieSource"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}, {QStringLiteral("title"), QStringLiteral("Cookie 来源")},
                     {QStringLiteral("enum"), QJsonArray{QStringLiteral("firefox"), QStringLiteral("manual")}},
                     {QStringLiteral("default"), QStringLiteral("firefox")},
                     {QStringLiteral("description"), QStringLiteral("firefox: 读火狐里 pan.baidu.com 的登录 (BDUSS / STOKEN), 读不到再用下面的 Cookie")}}},
        {QStringLiteral("firefoxProfile"), field("string", QStringLiteral("Firefox 配置目录"), QString(),
                                                 QStringLiteral("留空自动找默认配置 (~/.config/mozilla/firefox, ~/.mozilla/firefox)"))},
        {QStringLiteral("cookie"), secret(QStringLiteral("手动 Cookie"), QStringLiteral("BDUSS=…; STOKEN=…"))},
        {QStringLiteral("userAgent"), field("string", QStringLiteral("User-Agent (接口)"), QString(),
                                            QStringLiteral("留空用桌面火狐 UA; 下载固定用 pan.baidu.com"))},
        {QStringLiteral("accessToken"), secret(QStringLiteral("开放平台 access_token (可选)"),
                                               QStringLiteral("取 dlink 时附带; 留空只用登录 Cookie"))},
        {QStringLiteral("directLink"), field("boolean", QStringLiteral("先不转存直接下载"), true,
                                             QStringLiteral("用分享自己的下载接口; 被拒 (验证码, 文件过大) 时自动改走转存"))},
        {QStringLiteral("saveFolder"), field("string", QStringLiteral("临时转存目录"), QStringLiteral("/HX-IDM 临时"),
                                             QStringLiteral("每个任务在这下面建自己的临时目录, 下载完删除"))},
        {QStringLiteral("autoClean"), field("boolean", QStringLiteral("下载后删除本次转存"), true,
                                            QStringLiteral("只删本任务建的临时目录; 下载失败时保留"))},
        {QStringLiteral("maxFiles"), field("integer", QStringLiteral("单个分享最多文件数"), 500)},
    };
    const QJsonArray order{QStringLiteral("cookieSource"), QStringLiteral("firefoxProfile"), QStringLiteral("cookie"),
                           QStringLiteral("userAgent"), QStringLiteral("accessToken"), QStringLiteral("directLink"),
                           QStringLiteral("saveFolder"), QStringLiteral("autoClean"), QStringLiteral("maxFiles")};
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("object")}, {QStringLiteral("properties"), props},
                       {QStringLiteral("order"), order}};
}

std::optional<ShareLink> parseShareLink(const QUrl &url)
{
    const QString host = url.host().toLower();
    if (host != QLatin1String("pan.baidu.com") && host != QLatin1String("yun.baidu.com"))
        return std::nullopt;
    const QUrlQuery q(url);
    const QStringList parts = url.path().split(u'/', Qt::SkipEmptyParts);
    ShareLink link;
    if (parts.size() == 2 && parts[0] == QLatin1String("s") && parts[1].size() > 1 && parts[1].startsWith(u'1'))
        link.surl = parts[1].mid(1);
    else if (parts.size() == 2 && (parts[0] == QLatin1String("share") || parts[0] == QLatin1String("wap"))
             && parts[1] == QLatin1String("init"))
        link.surl = q.queryItemValue(QStringLiteral("surl"), QUrl::FullyDecoded);
    if (!idChars(link.surl))
        return std::nullopt;
    link.passcode = q.queryItemValue(QStringLiteral("pwd"), QUrl::FullyDecoded).trimmed();
    return link;
}

bool Credentials::loggedIn() const
{
    return cookie.startsWith(QLatin1String("BDUSS=")) || cookie.contains(QLatin1String("; BDUSS="));
}

QString keepLoginCookies(const QString &header)
{
    static const QStringList keep{QStringLiteral("BDUSS"), QStringLiteral("BDUSS_BFESS"), QStringLiteral("STOKEN"),
                                  QStringLiteral("BAIDUID"), QStringLiteral("BAIDUID_BFESS"), QStringLiteral("PANPSC")};
    QStringList out;
    for (const QString &pair : header.split(u';', Qt::SkipEmptyParts)) {
        const QString p = pair.trimmed();
        const qsizetype eq = p.indexOf(u'=');
        if (eq > 0 && eq + 1 < p.size() && keep.contains(p.left(eq)))
            out << p;
    }
    return out.join(QStringLiteral("; "));
}

Credentials loadCredentials(const Settings &s)
{
    Credentials c;
    c.userAgent = s.userAgent.isEmpty() ? kDesktopUa : s.userAgent;
    const auto manual = [&] {
        c.cookie = keepLoginCookies(s.cookie);
        c.source = c.cookie.isEmpty() ? QString() : QStringLiteral("manual");
    };
    if (s.cookieSource == CookieSource::Manual) {
        manual();
        return c;
    }
    // STOKEN lives on pan.baidu.com (passport.baidu.com has its own): the login host wins a name clash.
    c.cookie = keepLoginCookies(quark::firefoxCookie(quark::firefoxProfileDir(s.firefoxProfile),
                                                     QLatin1String(kCookieDomain), QLatin1String(kLoginHost)));
    if (!c.cookie.isEmpty()) {
        c.source = QStringLiteral("firefox");
        return c;
    }
    manual();
    return c;
}

Credentials loadCredentials(const Settings &s, const QHash<QString, QString> &taskHeaders)
{
    if (s.cookieSource != CookieSource::Manual) {
        Credentials c;
        c.userAgent = s.userAgent.isEmpty() ? kDesktopUa : s.userAgent;
        c.cookie = keepLoginCookies(quark::cookieHeader(taskHeaders));
        c.source = QStringLiteral("browser");
        if (c.loggedIn())
            return c;
    }
    return loadCredentials(s);
}

QString stepTitle(ApiStep step)
{
    switch (step) {
    case ApiStep::Account: return QStringLiteral("读取账号信息");
    case ApiStep::Verify: return QStringLiteral("验证提取码");
    case ApiStep::List: return QStringLiteral("读取分享内容");
    case ApiStep::Sign: return QStringLiteral("读取分享签名");
    case ApiStep::Direct: return QStringLiteral("直接获取分享直链");
    case ApiStep::Folder: return QStringLiteral("建临时转存目录");
    case ApiStep::Save: return QStringLiteral("转存");
    case ApiStep::Task: return QStringLiteral("等待转存");
    case ApiStep::DriveList: return QStringLiteral("列出转存目录");
    case ApiStep::Link: return QStringLiteral("获取下载直链");
    case ApiStep::Delete: return QStringLiteral("删除临时转存");
    }
    return {};
}

Error notLoggedIn(const QString &why)
{
    return {ErrorKind::Login, QStringLiteral("未登录百度网盘 (%1): %2").arg(why, QString::fromUtf8(kLoginHint))};
}

// errno values seen from pan.baidu.com (web API) and xpan: -6 / -4 / 9019 / 111 / 31045 login or token;
// -9 wrong code (share/verify) or code missing (share/list), -12 code missing, -62 too many tries (captcha);
// -21 / -70 / 105 / 115 / 117 / 140 / 145 share cancelled, banned, expired or not found; -10 / -32 / 31112 no space;
// 12 / -33 transfer limits; 9013 account barred from direct links; -20 sharedownload wants a captcha / file too big.
Error classify(ApiStep step, int httpStatus, int errnum, const QString &message, bool hadPasscode)
{
    const QString detail = message.isEmpty() ? QStringLiteral("errno %1").arg(errnum) : QStringLiteral("%1 (errno %2)").arg(message).arg(errnum);
    const auto in = [errnum](std::initializer_list<int> codes) { return std::find(codes.begin(), codes.end(), errnum) != codes.end(); };
    if (in({-6, -4, 9019, 111, 31045}) || httpStatus == 401)
        return notLoggedIn(detail);
    if (errnum == -62)
        return {ErrorKind::Passcode, QStringLiteral("提取码错误次数过多, 百度要求验证码: 在浏览器打开分享页输入一次提取码后重试")};
    if ((step == ApiStep::Verify || step == ApiStep::List) && in({-9, -12}))
        return {ErrorKind::Passcode, hadPasscode ? QStringLiteral("提取码错误") : QStringLiteral("需要提取码")};
    if (in({-21, -70, 105, 115, 117, 140, 145}) || any(message, {"失效", "过期", "取消", "不存在", "链接错误", "违规"}))
        return {ErrorKind::ShareGone, QStringLiteral("分享失效: %1").arg(detail)};
    if (in({-10, -32, 31112}) || any(message, {"空间不足", "容量"}))
        return {ErrorKind::NoSpace, QStringLiteral("网盘容量不足: %1").arg(detail)};
    if (errnum == 9013)
        return {ErrorKind::Api, QStringLiteral("百度限制了这个账号获取直链 (errno 9013, 一般几小时后解除); 别频繁重试")};
    if (step == ApiStep::Save && errnum == -33)
        return {ErrorKind::Api, QStringLiteral("转存失败: 超过非会员单次转存文件数上限 (errno -33)")};
    if (step == ApiStep::Save && errnum == 12)
        return {ErrorKind::Api, QStringLiteral("转存失败: 文件数超过上限或目录里已有同名文件 (errno 12)")};
    if (step == ApiStep::Direct && errnum == -20)
        return {ErrorKind::Api, QStringLiteral("分享不给直链: 需要验证码或文件过大 (errno -20)")};
    if (httpStatus == 0)
        return {ErrorKind::Network, QStringLiteral("%1失败: 网络错误 %2").arg(stepTitle(step), message)};
    return {ErrorKind::Api, QStringLiteral("%1失败: %2").arg(stepTitle(step), detail)};
}

bool fallsBackToSave(const Error &error)
{
    return error.kind == ErrorKind::Api;
}

QString rateLimitNote()
{
    return QStringLiteral("非超级会员: 百度按普通账号限速 (实测约 100–200 KB/s), 多连接也快不了多少");
}

} // namespace hxidm::baidu
