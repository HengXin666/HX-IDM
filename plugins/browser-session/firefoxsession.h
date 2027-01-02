// The Firefox profile in use as a CookieSource: its open tabs and its login cookies, read from copies and
// re-read only when the profile's files change (mtime / size), checked at most every kRecheck.
//   FirefoxSession s; s.setSettings({.profileDir = "", .excludedSites = {"bank.example"}});
//   s.cookieHeaderFor(QUrl("https://www.mikuclub.uk/3925146"));   s.openPages();
#pragma once

#include "cookiejar.h"

#include <hxidm/plugin.h>

#include <QDateTime>
#include <QMutex>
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

    void setSettings(SessionSettings s);
    QString id() const override { return QStringLiteral("firefox"); }
    QString name() const override { return QStringLiteral("Firefox"); }
    QString cookieHeaderFor(const QUrl &url) const override;
    QList<BrowserPage> openPages() const override;

    bool excluded(const QString &host) const;
    QString profileDir() const;            // the profile read last (after a refresh)
    qsizetype cookieCount() const;
    void refreshNow() const;               // drop the recheck throttle and read what changed

private:
    struct Stamp {
        QDateTime modified;
        qint64 size = -1;
        bool operator==(const Stamp &) const = default;
    };
    static Stamp stampOf(const QString &path);
    void refresh(bool force) const;        // holds m_lock

    mutable QMutex m_lock;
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
