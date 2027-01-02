// The Firefox profile in use as a CookieSource: its open tabs and its login cookies, read from copies and
// re-read only when the profile's files change (mtime / size), checked at most every kRecheck.
// Reading (copying cookies.sqlite + WAL, parsing the session) never runs on the GUI thread: cookieHeaderFor serves
// the last snapshot and refreshes it in a worker; only a cold first lookup off the GUI thread waits (<= kColdWait).
//   FirefoxSession s; s.setSettings({.profileDir = "", .excludedSites = {"bank.example"}});
//   s.cookieHeaderFor(QUrl("https://www.mikuclub.uk/3925146"));   s.openPages();
#pragma once

#include "cookiejar.h"

#include <hxidm/plugin.h>

#include <QDateTime>
#include <QMutex>
#include <QThreadPool>
#include <QWaitCondition>
#include <chrono>

namespace hxidm::browser {

struct SessionSettings {
    QString profileDir;            // empty = findFirefoxProfile(firefoxRoots(home))
    QStringList excludedSites;     // "example.com" also covers its subdomains
    QString home;                  // empty = QDir::homePath(); tests point it at a fixture
    static SessionSettings fromJson(const QJsonObject &o);
};
QJsonObject sessionSettingsSchema();

class FirefoxSession final : public CookieSource {
public:
    static constexpr auto kRecheck = std::chrono::milliseconds(1500);
    static constexpr auto kColdWait = std::chrono::milliseconds(3000);

    FirefoxSession();
    ~FirefoxSession() override;

    void setSettings(SessionSettings s);
    QString id() const override { return QStringLiteral("firefox"); }
    QString name() const override { return QStringLiteral("Firefox"); }
    QString cookieHeaderFor(const QUrl &url) const override;
    QList<BrowserPage> openPages() const override;

    bool excluded(const QString &host) const;
    QString profileDir() const;            // the profile read last (after a refresh)
    qsizetype cookieCount() const;
    void refreshNow() const;               // drop the recheck throttle and read what changed (queued on the GUI thread)

private:
    struct Stamp {
        QDateTime modified;
        qint64 size = -1;
        bool operator==(const Stamp &) const = default;
    };
    static Stamp stampOf(const QString &path);
    static bool onGuiThread();
    bool staleLocked() const;
    void kickLocked(bool force) const;     // queue a worker refresh (one at a time)
    void ensureFresh(bool force) const;    // off the GUI thread: read now; on it: kickLocked
    void refresh(bool force) const;        // reads without m_lock (serialized by m_ioLock), then swaps the snapshot in

    mutable QMutex m_lock;                 // the snapshot below; never held while reading files
    mutable QMutex m_ioLock;
    mutable QWaitCondition m_ready;
    mutable QThreadPool m_pool;
    mutable bool m_queued = false, m_forceNext = false;
    quint64 m_generation = 0;              // bumped when the profile setting changes; a read of an older one is dropped
    SessionSettings m_settings;
    mutable QString m_profile;
    mutable QString m_sessionPath;
    mutable Stamp m_dbStamp, m_walStamp, m_sessionStamp;
    mutable QList<Cookie> m_dbCookies, m_sessionCookies;
    mutable CookieJar m_jar;
    mutable QList<BrowserPage> m_pages;
    mutable std::chrono::steady_clock::time_point m_checkedAt{};
    mutable bool m_checked = false;
};

} // namespace hxidm::browser
