// Shared shapes of the 百度网盘 share plugin (hx.baidu): settings, the share link, the login cookie and how Baidu's
// errno values read. The ledger, the Firefox cookie reader and the error kinds come from the Quark family
// (plugins/quark); the protocol is Baidu's own. Flow and API: docs/plugins/baidu.md.
#pragma once

#include <quarkcommon.h>

#include <QJsonObject>
#include <QString>
#include <QUrl>
#include <optional>

namespace hxidm::baidu {

using quark::Error;
using quark::ErrorKind;

inline constexpr auto kApiBase = "https://pan.baidu.com";
inline constexpr auto kCookieDomain = "baidu.com";
inline constexpr auto kLoginHost = "pan.baidu.com";
// Baidu's download servers refuse any other UA on files over ~50 MB (errno 31326, 官方文档「下载」).
inline constexpr auto kDownloadUa = "pan.baidu.com";
inline constexpr auto kLoginHint = "在火狐里登录百度网盘后重试";

enum class CookieSource : std::uint8_t { Firefox, Manual };

struct Settings {
    CookieSource cookieSource = CookieSource::Firefox;
    QString firefoxProfile;          // empty = the default profile (~/.config/mozilla/firefox, ~/.mozilla/firefox)
    QString cookie;                  // manual cookie; the last fallback of the Firefox source
    QString userAgent;               // API calls; empty = a desktop Firefox UA
    QString accessToken;             // optional 开放平台 access_token, appended to file-API calls and dlinks
    bool directLink = true;          // try the share's own download (no save) first; fall back to saving
    QString saveFolder;              // drive folder the temporary save folders go under
    bool autoClean = true;           // delete this task's temporary save folder once its files are downloaded
    QString apiBase;
    QString stateDir;                // per-task ledgers; empty = <AppData>/baidu-tasks
    int maxFiles = 500;
    int pollMs = 1000;

    static Settings fromJson(const QJsonObject &o);
    QString ledgerDir() const;
};

QJsonObject settingsSchema();

// https://pan.baidu.com/s/1<surl>[?pwd=] or /share/init?surl=<surl>[&pwd=] (also yun.baidu.com).
struct ShareLink {
    QString surl;                    // the id without its leading "1"
    QString passcode;
    QString shortUrl() const { return u'1' + surl; }
};
std::optional<ShareLink> parseShareLink(const QUrl &url);

// The cookie the flow sends: only the login / session names below, from whatever source. Empty = none.
struct Credentials {
    QString cookie;
    QString userAgent;
    QString source;                  // "browser" | "firefox" | "manual" | ""
    bool loggedIn() const;           // carries BDUSS
};
QString keepLoginCookies(const QString &header);   // BDUSS, STOKEN, BAIDUID (+ _BFESS), PANPSC
Credentials loadCredentials(const Settings &s);
// For a job: the Cookie core put on the task from the browser login (CookieSource, #32) first, when it carries
// BDUSS and the settings are not manual; else loadCredentials(s). Once per job start.
Credentials loadCredentials(const Settings &s, const QHash<QString, QString> &taskHeaders);

enum class ApiStep : std::uint8_t { Account, Verify, List, Sign, Direct, Folder, Save, Task, DriveList, Link, Delete };
QString stepTitle(ApiStep step);
// httpStatus 0 = transport error; errnum/message from the JSON body when there is one.
Error classify(ApiStep step, int httpStatus, int errnum, const QString &message, bool hadPasscode);
// A no-save link refused for a reason saving gets around (-20 验证码 / too large, or anything not about the
// login, the share, the code or the network).
bool fallsBackToSave(const Error &error);
Error notLoggedIn(const QString &why);

QString rateLimitNote();             // 非超级会员 speed note shown in the stage and docs

} // namespace hxidm::baidu
