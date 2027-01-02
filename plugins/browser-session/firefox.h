// Reading a Firefox profile without touching it: which profile runs, its open tabs (sessionstore, mozLz4) and its
// cookies (a temp copy of cookies.sqlite + -wal, plus the session cookies kept in the sessionstore).
//   QString dir = findFirefoxProfile(firefoxRoots(QDir::homePath()));
//   auto session = readSessionFile(dir + "/sessionstore-backups/recovery.jsonlz4");   // pages + session cookies
//   QList<Cookie> c = readCookieDb(dir + "/cookies.sqlite");
#pragma once

#include "cookiejar.h"

#include <hxidm/plugin.h>

#include <QByteArray>
#include <QStringList>
#include <optional>

namespace hxidm::browser {

// "mozLz40\0" + uint32 LE decompressed size + one lz4 block. nullopt when the header or block is bad.
std::optional<QByteArray> decodeMozLz4(const QByteArray &file);
QByteArray encodeMozLz4(const QByteArray &plain);   // for test fixtures

// Profile roots under home: ~/.mozilla/firefox, ~/.config/mozilla/firefox (Firefox 147+), flatpak and snap.
QStringList firefoxRoots(const QString &home);

// The profile in use: an [Install…] Default= of profiles.ini (the newest session when several roots have one),
// else the profile with the newest sessionstore-backups/recovery.jsonlz4, else a [Profile…] Default=1. Empty when none.
QString findFirefoxProfile(const QStringList &roots);

// The session file of a profile: recovery.jsonlz4 while Firefox runs, else recovery.baklz4 / sessionstore.jsonlz4.
QString sessionFileOf(const QString &profileDir);

struct Session {
    QList<BrowserPage> pages;
    QList<Cookie> cookies;   // session cookies of the default container only
};

// Tabs in window order then tab order, each at its current history entry; about:/moz-extension:/file: skipped.
std::optional<Session> parseSession(const QByteArray &json);
std::optional<Session> readSessionFile(const QString &path);

// moz_cookies of the default container (empty originAttributes). Copies db + -wal to a temp dir first.
QList<Cookie> readCookieDb(const QString &cookiesSqlite);

} // namespace hxidm::browser
