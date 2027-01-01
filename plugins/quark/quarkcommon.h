// Shared shapes of the Quark (夸克网盘) plugin: settings, the share link, and the error kinds the flow reports.
// Flow and API: docs/plugins/quark.md.
#pragma once

#include <QJsonObject>
#include <QString>
#include <QUrl>
#include <optional>

namespace hxidm::quark {

inline constexpr auto kEngineId = "plugin.quark";
inline constexpr auto kDefaultApi = "https://drive.quark.cn/1/clouddrive";
inline constexpr auto kDefaultUa =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) quark-cloud-drive/2.5.20 "
    "Chrome/100.0.4896.160 Electron/18.3.5.4-b478491100 Safari/537.36 Channel/pckk_other_ch";

enum class CookieSource : std::uint8_t { Firefox, Manual };

struct Settings {
    CookieSource cookieSource = CookieSource::Firefox;
    QString firefoxProfile;          // empty = find the default profile under ~/.mozilla and ~/.config/mozilla
    QString cookie;                  // manual cookie, also the last fallback of the Firefox source
    QString configEnv;               // quark-dl config.env (QUARK_COOKIE / QUARK_UA), fallback after Firefox
    QString userAgent;               // empty = config.env QUARK_UA, else kDefaultUa
    QString saveFolder;              // drive folder the share is saved into
    bool autoClean = true;           // delete this task's saved items once their files are downloaded
    QString unpackScript;            // quark-unpack.py to call; empty or missing = the bundled port
    QString unpackPassword;          // default password for 命名并解压
    QString apiBase;
    QString stateDir;                // per-task ledgers; empty = <AppData>/quark-tasks
    int maxFiles = 500;
    int pollMs = 1000;               // /task and /file/info polling interval

    static Settings fromJson(const QJsonObject &o);
    QString ledgerDir() const;
};

QJsonObject settingsSchema();

// https://pan.quark.cn/s/<pwd_id>[?pwd=|passcode=<code>]
struct ShareLink {
    QString pwdId;
    QString passcode;
};
std::optional<ShareLink> parseShareLink(const QUrl &url);

enum class ErrorKind : std::uint8_t { None, Login, Passcode, ShareGone, NoSpace, Network, Api, Download, Disk };

struct Error {
    ErrorKind kind = ErrorKind::None;
    QString message;
    explicit operator bool() const { return kind != ErrorKind::None; }
};

QString kindKey(ErrorKind k);
ErrorKind kindFromKey(const QString &key);

// What a step of the flow was doing when Quark said no: decides how an unknown code reads.
enum class ApiStep : std::uint8_t { Token, Detail, Folder, Save, Task, List, Info, Link, Delete };
QString stepTitle(ApiStep step);
// httpStatus 0 = transport error; code/message from the JSON body when there is one.
Error classify(ApiStep step, int httpStatus, int code, const QString &message, bool hadPasscode);

QString expandHome(const QString &path);
QString safePart(const QString &part);   // one path segment from a remote name, never "" / "." / ".."

} // namespace hxidm::quark
