// Login of a Quark-family drive: the cookie and User-Agent every API call and direct-link download carries.
// Firefox source: copy cookies.sqlite (+ -wal/-shm) of the profile to a temp dir and read the rows of the profile's
// cookie domain there (quark.cn / uc.cn), so Firefox's own files are never opened for writing. Fallbacks: config.env
// (<PREFIX>_COOKIE / <PREFIX>_UA), then the manual cookie in the plugin settings. Values are never logged.
#pragma once

#include "quarkcommon.h"

#include <QHash>

namespace hxidm::quark {

struct Credentials {
    QString cookie;
    QString userAgent;
    QString source;          // "browser" | "firefox" | "config" | "manual" | "" (none found)
    bool valid() const { return !cookie.isEmpty(); }
};

Credentials loadCredentials(const Settings &s);
// For a job: the Cookie core put on the task from the browser login (CookieSource, #32) comes first unless the
// settings say manual; without one, loadCredentials(s). Read once per job start, never per request.
Credentials loadCredentials(const Settings &s, const QHash<QString, QString> &taskHeaders);
// The Cookie header of a header map, whatever its case ("" = none)
QString cookieHeader(const QHash<QString, QString> &headers);

// Exposed for tests.
QHash<QString, QString> parseConfigEnv(const QString &path);
QString firefoxProfileDir(const QString &configured);   // "" when none
// Cookie header of every unexpired row whose host is `domain` or under it; on a name clash `preferredHost` wins,
// then the bare domain, then any other subdomain.
QString firefoxCookie(const QString &profileDir, const QString &domain, const QString &preferredHost);

} // namespace hxidm::quark
