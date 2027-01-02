#include "firefoxsession.h"

#include "firefox.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QThread>

#include <utility>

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

FirefoxSession::FirefoxSession()
{
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(30000);
}

FirefoxSession::~FirefoxSession()
{
    m_pool.waitForDone();
}

void FirefoxSession::setSettings(SessionSettings s)
{
    QMutexLocker lock(&m_lock);
    const bool profileChanged = s.profileDir != m_settings.profileDir || s.home != m_settings.home;
    m_settings = std::move(s);
    if (profileChanged) {
        ++m_generation;
        m_profile.clear();
        m_sessionPath.clear();
        m_dbStamp = m_walStamp = m_sessionStamp = {};
        m_dbCookies.clear();
        m_sessionCookies.clear();
        m_pages.clear();
        m_jar = {};
        m_checked = false;
    }
    kickLocked(profileChanged);   // warm the snapshot before the first task needs it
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

bool FirefoxSession::onGuiThread()
{
    const QCoreApplication *app = QCoreApplication::instance();
    return app && app->inherits("QGuiApplication") && QThread::currentThread() == app->thread();
}

bool FirefoxSession::staleLocked() const
{
    return !m_checked || std::chrono::steady_clock::now() - m_checkedAt >= kRecheck;
}

void FirefoxSession::kickLocked(bool force) const
{
    m_forceNext = m_forceNext || force;
    if (m_queued)
        return;
    m_queued = true;
    m_pool.start([this] {
        bool force = false;
        {
            QMutexLocker lock(&m_lock);
            force = std::exchange(m_forceNext, false);
        }
        refresh(force);
        QMutexLocker lock(&m_lock);
        m_queued = false;
        if (!m_checked || m_forceNext)   // the settings changed under the read: read the new profile
            kickLocked(false);
    });
}

void FirefoxSession::ensureFresh(bool force) const
{
    if (onGuiThread()) {
        QMutexLocker lock(&m_lock);
        if (force || staleLocked())
            kickLocked(force);
        return;
    }
    refresh(force);
}

void FirefoxSession::refresh(bool force) const
{
    QMutexLocker io(&m_ioLock);
    const auto now = std::chrono::steady_clock::now();
    quint64 generation = 0;
    SessionSettings settings;
    QString profile, sessionPath;
    Stamp oldDb, oldWal, oldSession;
    QList<Cookie> dbCookies, sessionCookies;
    QList<BrowserPage> pages;
    {
        QMutexLocker lock(&m_lock);
        if (!force && m_checked && now - m_checkedAt < kRecheck)
            return;
        generation = m_generation;
        settings = m_settings;
        profile = m_profile;
        sessionPath = m_sessionPath;
        oldDb = m_dbStamp;
        oldWal = m_walStamp;
        oldSession = m_sessionStamp;
        dbCookies = m_dbCookies;
        sessionCookies = m_sessionCookies;
        pages = m_pages;
    }

    QString newProfile = settings.profileDir;
    if (newProfile.isEmpty())
        newProfile = findFirefoxProfile(firefoxRoots(settings.home.isEmpty() ? QDir::homePath() : settings.home));
    bool changed = false;
    if (newProfile != profile) {
        profile = newProfile;
        oldDb = oldWal = oldSession = {};
        dbCookies.clear();
        sessionCookies.clear();
        pages.clear();
        changed = true;
    }
    const QString db = profile.isEmpty() ? QString() : profile + QStringLiteral("/cookies.sqlite");
    const Stamp dbStamp = stampOf(db), walStamp = stampOf(db + QStringLiteral("-wal"));
    if (dbStamp != oldDb || walStamp != oldWal) {
        dbCookies = dbStamp.size >= 0 ? readCookieDb(db) : QList<Cookie>{};
        changed = true;
    }
    const QString newSessionPath = sessionFileOf(profile);
    const Stamp sessionStamp = stampOf(newSessionPath);
    if (newSessionPath != sessionPath || sessionStamp != oldSession) {
        // Firefox replaces the file by rename; a read that races it keeps what we had
        if (auto s = readSessionFile(newSessionPath)) {
            pages = s->pages;
            sessionCookies = s->cookies;
        } else if (newSessionPath.isEmpty()) {
            pages.clear();
            sessionCookies.clear();
        }
        changed = true;
    }
    CookieJar jar;
    if (changed)
        jar.setCookies(dbCookies + sessionCookies);   // the session's in-memory values win

    QMutexLocker lock(&m_lock);
    if (generation != m_generation)
        return;                                       // the profile setting changed meanwhile: drop this read
    m_checked = true;
    m_checkedAt = now;
    m_profile = profile;
    m_sessionPath = newSessionPath;
    m_dbStamp = dbStamp;
    m_walStamp = walStamp;
    m_sessionStamp = sessionStamp;
    if (changed) {
        m_dbCookies = std::move(dbCookies);
        m_sessionCookies = std::move(sessionCookies);
        m_pages = std::move(pages);
        m_jar = std::move(jar);
    }
    m_ready.wakeAll();
}

QString FirefoxSession::cookieHeaderFor(const QUrl &url) const
{
    if (url.host().isEmpty() || excluded(url.host()))
        return {};
    QMutexLocker lock(&m_lock);
    if (staleLocked())
        kickLocked(false);
    if (!m_checked && !onGuiThread()) {
        const QDeadlineTimer deadline(kColdWait);
        while (!m_checked && m_ready.wait(&m_lock, deadline)) {
        }
    }
    return m_jar.headerFor(url);
}

QList<BrowserPage> FirefoxSession::openPages() const
{
    ensureFresh(false);
    QMutexLocker lock(&m_lock);
    return m_pages;
}

QString FirefoxSession::profileDir() const
{
    ensureFresh(false);
    QMutexLocker lock(&m_lock);
    return m_profile;
}

qsizetype FirefoxSession::cookieCount() const
{
    ensureFresh(false);
    QMutexLocker lock(&m_lock);
    return m_jar.size();
}

void FirefoxSession::refreshNow() const
{
    ensureFresh(true);
}

} // namespace hxidm::browser
