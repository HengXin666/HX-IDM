// Shared shapes of the Quark-family share plugins (夸克网盘, UC网盘: one drive API, two hosts): the provider profile,
// settings, the share link, and the error kinds the flow reports. Flow and API: docs/plugins/quark.md.
#pragma once

#include <QJsonObject>
#include <QStringList>
#include <QString>
#include <QUrl>
#include <optional>

namespace hxidm::quark {

// What differs between Quark and UC: hosts, the `pr` every API call carries, the PC client UA, where the login
// cookie lives. Everything else (paths, fields, error codes) is the same API.
struct Profile {
    QString id;              // "quark" | "uc": plugin hx.<id>, engine plugin.<id>, ledger dir <id>-tasks
    QString name;            // 夸克 / UC网盘, in messages ("未登录夸克")
    QString apiBase;         // default Settings::apiBase
    QString pr;              // pr=<pr>&fr=pc on every API call
    QString userAgent;       // default UA (the PC client's)
    QString web;             // https://pan.quark.cn: Referer (with a trailing /) and Origin
    QString cookieDomain;    // Firefox rows whose host is this domain or under it
    QString loginHost;       // the page to log in at; its cookies win over the domain's
    QStringList shareHosts;  // hosts of /s/<id> share links
    QString envPrefix;       // config.env keys <prefix>_COOKIE / <prefix>_UA
    QString configEnv;       // default config.env path, "" = none

    QString engineId() const { return QStringLiteral("plugin.") + id; }
    QString referer() const { return web + u'/'; }
    static const Profile &quark();
    static const Profile &uc();
    static const Profile *forUrl(const QUrl &url);   // the profile whose share host this is
};

enum class CookieSource : std::uint8_t { Firefox, Manual };

struct Settings {
    Profile profile = Profile::quark();
    CookieSource cookieSource = CookieSource::Firefox;
    QString firefoxProfile;          // empty = find the default profile under ~/.mozilla and ~/.config/mozilla
    QString cookie;                  // manual cookie, also the last fallback of the Firefox source
    QString configEnv;               // quark-dl config.env (<PREFIX>_COOKIE / <PREFIX>_UA), fallback after Firefox
    QString userAgent;               // empty = config.env <PREFIX>_UA, else the profile's
    QString saveFolder;              // drive folder the share is saved into
    bool autoClean = true;           // delete this task's saved items once their files are downloaded
    bool directLink = true;          // try the share's own download link first (no save); fall back to saving
    QString unpackScript;            // quark-unpack.py to call; empty or missing = the bundled port
    QString unpackPassword;          // default password for 命名并解压
    QString apiBase;
    QString stateDir;                // per-task ledgers; empty = <AppData>/quark-tasks
    int maxFiles = 500;
    int pollMs = 1000;               // /task and /file/info polling interval

    static Settings fromJson(const QJsonObject &o, const Profile &profile = Profile::quark());
    QString ledgerDir() const;
};

QJsonObject settingsSchema(const Profile &profile = Profile::quark());

// https://<share host>/s/<pwd_id>[?pwd=|passcode=<code>] (also /share/<pwd_id>) of the given profile
struct ShareLink {
    QString pwdId;
    QString passcode;
};
std::optional<ShareLink> parseShareLink(const QUrl &url, const Profile &profile = Profile::quark());

enum class ErrorKind : std::uint8_t { None, Login, Passcode, ShareGone, NoSpace, Network, Api, Download, Disk };

struct Error {
    ErrorKind kind = ErrorKind::None;
    QString message;
    explicit operator bool() const { return kind != ErrorKind::None; }
};

QString kindKey(ErrorKind k);
ErrorKind kindFromKey(const QString &key);

// What a step of the flow was doing when Quark said no: decides how an unknown code reads.
enum class ApiStep : std::uint8_t { Token, Detail, Folder, Save, Task, List, Info, Link, Direct, Delete };
QString stepTitle(ApiStep step);
// httpStatus 0 = transport error; code/message from the JSON body when there is one.
Error classify(ApiStep step, int httpStatus, int code, const QString &message, bool hadPasscode,
               const Profile &profile = Profile::quark());
// A Direct (no-save) link refused for a reason saving can get around: guest size limit 23018, no login, or any
// other refusal that is not about the share itself or the network.
bool fallsBackToSave(const Error &error);

QString expandHome(const QString &path);
QString safePart(const QString &part);   // one path segment from a remote name, never "" / "." / ".."

} // namespace hxidm::quark
