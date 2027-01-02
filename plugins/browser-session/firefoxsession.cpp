#include "firefoxsession.h"

#include "firefox.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

namespace hxidm::browser {

SessionSettings SessionSettings::fromJson(const QJsonObject &o)
{
    SessionSettings s;
    s.profileDir = o.value(QLatin1String("profile")).toString().trimmed();
    if (s.profileDir.startsWith(QLatin1String("~/")))
        s.profileDir = QDir::homePath() + s.profileDir.mid(1);
    thread_local const QRegularExpression sep(QStringLiteral("[\\s,;]+"));
    for (QString site : o.value(QLatin1String("excludedSites")).toString().split(sep, Qt::SkipEmptyParts)) {
        site = site.toLower();
        if (const auto scheme = site.indexOf(QLatin1String("://")); scheme >= 0)
            site = QUrl(site).host();
        while (site.startsWith(u'.') || site.startsWith(u'*'))
            site.remove(0, 1);
        if (!site.isEmpty())
            s.excludedSites.append(site);
    }
    return s;
}

QJsonObject sessionSettingsSchema()
{
    const auto field = [](const QString &title, const QString &description) {
        return QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}, {QStringLiteral("title"), title},
                           {QStringLiteral("default"), QString()}, {QStringLiteral("description"), description}};
    };
    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("object")},
        {QStringLiteral("properties"),
         QJsonObject{{QStringLiteral("profile"),
                      field(QStringLiteral("Firefox 配置目录"),
                            QStringLiteral("留空自动找正在用的配置 (~/.config/mozilla/firefox, ~/.mozilla/firefox, flatpak, snap)"))},
                     {QStringLiteral("excludedSites"),
                      field(QStringLiteral("不使用登录态的网站"),
                            QStringLiteral("每行或用逗号分隔一个域名, 含子域名; 这些网站不带 Firefox 的 Cookie"))}}}};
}

void FirefoxSession::setSettings(SessionSettings s)
{
    QMutexLocker lock(&m_lock);
    const bool profileChanged = s.profileDir != m_settings.profileDir || s.home != m_settings.home;
    m_settings = std::move(s);
    if (profileChanged) {
        m_profile.clear();
        m_dbStamp = m_walStamp = m_sessionStamp = {};
        m_dbCookies.clear();
        m_sessionCookies.clear();
        m_pages.clear();
        m_jar = {};
        m_checked = false;
    }
}

bool FirefoxSession::excluded(const QString &host) const
{
    QMutexLocker lock(&m_lock);
    const QString h = host.toLower();
    for (const QString &site : m_settings.excludedSites) {
        if (h == site || h.endsWith(u'.' + site))
            return true;
    }
    return false;
}

FirefoxSession::Stamp FirefoxSession::stampOf(const QString &path)
{
    const QFileInfo fi(path);
    if (path.isEmpty() || !fi.exists())
        return {};
    return {fi.lastModified(), fi.size()};
}

void FirefoxSession::refresh(bool force) const
{
    const auto now = std::chrono::steady_clock::now();
    if (!force && m_checked && now - m_checkedAt < kRecheck)
        return;
    m_checked = true;
    m_checkedAt = now;

    QString profile = m_settings.profileDir;
    if (profile.isEmpty())
        profile = findFirefoxProfile(firefoxRoots(m_settings.home.isEmpty() ? QDir::homePath() : m_settings.home));
    if (profile != m_profile) {
        m_profile = profile;
        m_dbStamp = m_walStamp = m_sessionStamp = {};
        m_dbCookies.clear();
        m_sessionCookies.clear();
        m_pages.clear();
    }
    bool changed = false;
    const QString db = m_profile.isEmpty() ? QString() : m_profile + QStringLiteral("/cookies.sqlite");
    const Stamp dbStamp = stampOf(db), walStamp = stampOf(db + QStringLiteral("-wal"));
    if (dbStamp != m_dbStamp || walStamp != m_walStamp) {
        m_dbStamp = dbStamp;
        m_walStamp = walStamp;
        m_dbCookies = dbStamp.size >= 0 ? readCookieDb(db) : QList<Cookie>{};
        changed = true;
    }
    const QString sessionPath = sessionFileOf(m_profile);
    const Stamp sessionStamp = stampOf(sessionPath);
    if (sessionPath != m_sessionPath || sessionStamp != m_sessionStamp) {
        m_sessionPath = sessionPath;
        m_sessionStamp = sessionStamp;
        // Firefox replaces the file by rename; a read that races it keeps what we had
        if (auto s = readSessionFile(sessionPath)) {
            m_pages = s->pages;
            m_sessionCookies = s->cookies;
        } else if (sessionPath.isEmpty()) {
            m_pages.clear();
            m_sessionCookies.clear();
        }
        changed = true;
    }
    if (changed)
        m_jar.setCookies(m_dbCookies + m_sessionCookies);   // the session's in-memory values win
}

QString FirefoxSession::cookieHeaderFor(const QUrl &url) const
{
    if (url.host().isEmpty() || excluded(url.host()))
        return {};
    QMutexLocker lock(&m_lock);
    refresh(false);
    return m_jar.headerFor(url);
}

QList<BrowserPage> FirefoxSession::openPages() const
{
    QMutexLocker lock(&m_lock);
    refresh(false);
    return m_pages;
}

QString FirefoxSession::profileDir() const
{
    QMutexLocker lock(&m_lock);
    refresh(false);
    return m_profile;
}

qsizetype FirefoxSession::cookieCount() const
{
    QMutexLocker lock(&m_lock);
    refresh(false);
    return m_jar.size();
}

void FirefoxSession::refreshNow() const
{
    QMutexLocker lock(&m_lock);
    refresh(true);
}

} // namespace hxidm::browser
