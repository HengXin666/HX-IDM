#include "credentials.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <map>

namespace hxidm::quark {

QHash<QString, QString> parseConfigEnv(const QString &path)
{
    QHash<QString, QString> out;
    if (path.isEmpty())
        return out;
    QFile f(expandHome(path));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    while (!f.atEnd()) {
        QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(u'#'))
            continue;
        if (line.startsWith(QLatin1String("export ")))
            line = line.mid(7).trimmed();
        const qsizetype eq = line.indexOf(u'=');
        if (eq <= 0)
            continue;
        QString value = line.mid(eq + 1).trimmed();
        if (value.size() >= 2 && value.front() == value.back() && (value.front() == u'"' || value.front() == u'\''))
            value = value.mid(1, value.size() - 2);
        out.insert(line.left(eq).trimmed(), value);
    }
    return out;
}

namespace {
// profiles.ini: an [Install…] Default= wins, then a [Profile…] with Default=1, then the first profile.
QString defaultFromIni(const QString &root)
{
    const QString ini = root + QStringLiteral("/profiles.ini");
    if (!QFileInfo::exists(ini))
        return {};
    QSettings s(ini, QSettings::IniFormat);
    QString install, flagged, first;
    for (const QString &group : s.childGroups()) {
        s.beginGroup(group);
        if (group.startsWith(QLatin1String("Install")) && install.isEmpty())
            install = s.value(QStringLiteral("Default")).toString();
        if (group.startsWith(QLatin1String("Profile"))) {
            QString path = s.value(QStringLiteral("Path")).toString();
            if (s.value(QStringLiteral("IsRelative"), 1).toInt() == 1)
                path = root + u'/' + path;
            if (first.isEmpty())
                first = path;
            if (s.value(QStringLiteral("Default")).toInt() == 1)
                flagged = path;
        }
        s.endGroup();
    }
    if (!install.isEmpty())
        return QDir::isAbsolutePath(install) ? install : root + u'/' + install;
    return flagged.isEmpty() ? first : flagged;
}
} // namespace

QString firefoxProfileDir(const QString &configured)
{
    if (!configured.isEmpty())
        return QFileInfo::exists(expandHome(configured) + QStringLiteral("/cookies.sqlite")) ? expandHome(configured) : QString();
    // Firefox 147+ moved to $XDG_CONFIG_HOME/mozilla/firefox; older ones keep ~/.mozilla/firefox.
    const QStringList roots{QDir::homePath() + QStringLiteral("/.config/mozilla/firefox"),
                            QDir::homePath() + QStringLiteral("/.mozilla/firefox")};
    QString newest;
    QDateTime newestTime;
    for (const QString &root : roots) {
        const QString dir = defaultFromIni(root);
        if (!dir.isEmpty() && QFileInfo::exists(dir + QStringLiteral("/cookies.sqlite")))
            return dir;
        for (const QFileInfo &fi : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const QFileInfo db(fi.absoluteFilePath() + QStringLiteral("/cookies.sqlite"));
            if (db.exists() && (newest.isEmpty() || db.lastModified() > newestTime)) {
                newest = fi.absoluteFilePath();
                newestTime = db.lastModified();
            }
        }
    }
    return newest;
}

QString firefoxCookie(const QString &profileDir, const QString &domain, const QString &preferredHost)
{
    const QString db = profileDir + QStringLiteral("/cookies.sqlite");
    if (profileDir.isEmpty() || !QFileInfo::exists(db))
        return {};
    QTemporaryDir tmp;
    if (!tmp.isValid())
        return {};
    for (const char *suffix : {"", "-wal", "-shm"}) {
        const QString src = db + QLatin1String(suffix);
        if (QFileInfo::exists(src))
            QFile::copy(src, tmp.filePath(QStringLiteral("cookies.sqlite") + QLatin1String(suffix)));
    }
    struct Row { QString value; int rank; };
    std::map<QString, Row> best;
    const QString conn = QStringLiteral("hxidm-quark-%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    {
        QSqlDatabase sql = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        sql.setDatabaseName(tmp.filePath(QStringLiteral("cookies.sqlite")));
        if (sql.open()) {
            QSqlQuery q(sql);
            q.prepare(QStringLiteral("SELECT name, value, host, expiry FROM moz_cookies WHERE host LIKE ?"));
            q.addBindValue(u'%' + domain);
            q.exec();
            const double now = double(QDateTime::currentSecsSinceEpoch());
            while (q.next()) {
                const QString name = q.value(0).toString(), value = q.value(1).toString(), host = q.value(2).toString();
                double expiry = q.value(3).toDouble();
                if (expiry > 1e11)
                    expiry /= 1000.0;   // newer Firefox stores milliseconds
                const QString bare = host.startsWith(u'.') ? host.mid(1) : host;
                if (bare != domain && !bare.endsWith(u'.' + domain))
                    continue;   // LIKE '%uc.cn' also matches someotheruc.cn
                if (name.isEmpty() || value.isEmpty() || (expiry > 0 && expiry < now))
                    continue;
                const int rank = bare == preferredHost ? 3 : bare == domain ? 2 : 1;
                auto it = best.find(name);
                if (it == best.end() || rank >= it->second.rank)
                    best[name] = Row{value, rank};
            }
            sql.close();
        }
    }
    QSqlDatabase::removeDatabase(conn);
    QStringList pairs;
    for (const auto &[name, row] : best)
        pairs << name + u'=' + row.value;
    return pairs.join(QStringLiteral("; "));
}

Credentials loadCredentials(const Settings &s)
{
    const auto env = parseConfigEnv(s.configEnv);
    Credentials c;
    const QString prefix = s.profile.envPrefix;
    c.userAgent = !s.userAgent.isEmpty() ? s.userAgent : env.value(prefix + QStringLiteral("_UA"), s.profile.userAgent);
    const auto useConfig = [&] {
        c.cookie = env.value(prefix + QStringLiteral("_COOKIE"));
        c.source = c.cookie.isEmpty() ? QString() : QStringLiteral("config");
        return !c.cookie.isEmpty();
    };
    const auto useManual = [&] {
        c.cookie = s.cookie;
        c.source = c.cookie.isEmpty() ? QString() : QStringLiteral("manual");
        return !c.cookie.isEmpty();
    };
    if (s.cookieSource == CookieSource::Manual) {
        if (!useManual())
            useConfig();
        return c;
    }
    c.cookie = firefoxCookie(firefoxProfileDir(s.firefoxProfile), s.profile.cookieDomain, s.profile.loginHost);
    if (!c.cookie.isEmpty()) {
        c.source = QStringLiteral("firefox");
        return c;
    }
    if (!useConfig())
        useManual();
    return c;
}

} // namespace hxidm::quark

namespace hxidm::quark {

QString cookieHeader(const QHash<QString, QString> &headers)
{
    for (auto it = headers.begin(); it != headers.end(); ++it)
        if (it.key().compare(QLatin1String("Cookie"), Qt::CaseInsensitive) == 0)
            return it.value().trimmed();
    return {};
}

Credentials loadCredentials(const Settings &s, const QHash<QString, QString> &taskHeaders)
{
    const QString browser = s.cookieSource == CookieSource::Manual ? QString() : cookieHeader(taskHeaders);
    if (browser.isEmpty())
        return loadCredentials(s);
    Credentials c;
    const auto env = parseConfigEnv(s.configEnv);
    c.userAgent = !s.userAgent.isEmpty() ? s.userAgent : env.value(s.profile.envPrefix + QStringLiteral("_UA"), s.profile.userAgent);
    c.cookie = browser;
    c.source = QStringLiteral("browser");
    return c;
}

} // namespace hxidm::quark
