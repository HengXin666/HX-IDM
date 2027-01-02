#include "firefox.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QTemporaryDir>
#include <QUuid>
#include <QtEndian>

#include <algorithm>
#include <cstring>

#include <lz4.h>

namespace hxidm::browser {

namespace {
constexpr char kMagic[] = "mozLz40";   // + its NUL: 8 bytes
constexpr qsizetype kHeader = 12;
constexpr quint32 kMaxPlain = 512u * 1024 * 1024;

QDateTime mtime(const QString &path)
{
    const QFileInfo fi(path);
    return fi.exists() ? fi.lastModified() : QDateTime();
}

QString recoveryOf(const QString &profile)
{
    return profile + QStringLiteral("/sessionstore-backups/recovery.jsonlz4");
}

struct IniProfiles {
    QStringList installs;   // [Install…] Default=, absolute
    QStringList all;        // every [Profile…], absolute
    QString flagged;        // [Profile…] Default=1
};

IniProfiles readIni(const QString &root)
{
    IniProfiles out;
    const QString ini = root + QStringLiteral("/profiles.ini");
    if (!QFileInfo::exists(ini))
        return out;
    const auto absolute = [&](const QString &p, bool relative) {
        return QDir::cleanPath(relative && !QDir::isAbsolutePath(p) ? root + u'/' + p : p);
    };
    QSettings s(ini, QSettings::IniFormat);
    for (const QString &group : s.childGroups()) {
        s.beginGroup(group);
        if (group.startsWith(QLatin1String("Install"))) {
            const QString d = s.value(QStringLiteral("Default")).toString();
            if (!d.isEmpty())
                out.installs.append(absolute(d, true));
        } else if (group.startsWith(QLatin1String("Profile"))) {
            const QString p = absolute(s.value(QStringLiteral("Path")).toString(),
                                       s.value(QStringLiteral("IsRelative"), 1).toInt() == 1);
            out.all.append(p);
            if (s.value(QStringLiteral("Default")).toInt() == 1)
                out.flagged = p;
        }
        s.endGroup();
    }
    return out;
}

// The one with the newest session file; empty when none of them has one.
QString newestSession(const QStringList &profiles)
{
    QString best;
    QDateTime bestTime;
    for (const QString &p : profiles) {
        const QDateTime t = mtime(sessionFileOf(p));
        if (t.isValid() && (best.isEmpty() || t > bestTime)) {
            best = p;
            bestTime = t;
        }
    }
    return best;
}

bool defaultContainer(const QJsonObject &oa)
{
    return oa.value(QLatin1String("userContextId")).toInt() == 0
        && oa.value(QLatin1String("privateBrowsingId")).toInt() == 0
        && oa.value(QLatin1String("firstPartyDomain")).toString().isEmpty()
        && oa.value(QLatin1String("partitionKey")).toString().isEmpty();
}

void addSessionCookies(const QJsonArray &arr, QList<Cookie> &out)
{
    for (const auto &v : arr) {
        const QJsonObject o = v.toObject();
        if (!defaultContainer(o.value(QLatin1String("originAttributes")).toObject()))
            continue;
        Cookie c;
        c.host = o.value(QLatin1String("host")).toString();
        c.name = o.value(QLatin1String("name")).toString();
        c.value = o.value(QLatin1String("value")).toString();
        c.path = o.value(QLatin1String("path")).toString(QStringLiteral("/"));
        c.secure = o.value(QLatin1String("secure")).toBool();
        c.expiry = normalizeExpiry(qint64(o.value(QLatin1String("expiry")).toDouble()));
        if (!c.host.isEmpty())
            out.append(c);
    }
}

bool skippedScheme(const QString &url)
{
    static const char *const skip[] = {"about:", "moz-extension:", "chrome:", "resource:", "view-source:", "file:", "data:", "blob:"};
    for (const char *s : skip) {
        if (url.startsWith(QLatin1String(s)))
            return true;
    }
    return false;
}
} // namespace

std::optional<QByteArray> decodeMozLz4(const QByteArray &file)
{
    if (file.size() < kHeader || std::memcmp(file.constData(), kMagic, 8) != 0)
        return std::nullopt;
    const quint32 plain = qFromLittleEndian<quint32>(file.constData() + 8);
    if (plain > kMaxPlain)
        return std::nullopt;
    QByteArray out(qsizetype(plain), Qt::Uninitialized);
    const int n = LZ4_decompress_safe(file.constData() + kHeader, out.data(), int(file.size() - kHeader), int(plain));
    if (n < 0 || quint32(n) != plain)
        return std::nullopt;
    return out;
}

QByteArray encodeMozLz4(const QByteArray &plain)
{
    QByteArray out(kHeader + LZ4_compressBound(int(plain.size())), Qt::Uninitialized);
    std::memcpy(out.data(), kMagic, 8);
    qToLittleEndian<quint32>(quint32(plain.size()), out.data() + 8);
    const int n = LZ4_compress_default(plain.constData(), out.data() + kHeader, int(plain.size()),
                                       int(out.size() - kHeader));
    out.resize(kHeader + std::max(n, 0));
    return out;
}

QStringList firefoxRoots(const QString &home)
{
    return {home + QStringLiteral("/.config/mozilla/firefox"), home + QStringLiteral("/.mozilla/firefox"),
            home + QStringLiteral("/.var/app/org.mozilla.firefox/config/mozilla/firefox"),
            home + QStringLiteral("/.var/app/org.mozilla.firefox/.mozilla/firefox"),
            home + QStringLiteral("/snap/firefox/common/.mozilla/firefox")};
}

QString findFirefoxProfile(const QStringList &roots)
{
    QStringList installs, all, flagged;
    for (const QString &root : roots) {
        if (!QFileInfo(root).isDir())
            continue;
        IniProfiles ini = readIni(root);
        for (const QString &p : std::as_const(ini.installs)) {
            if (QFileInfo(p).isDir())
                installs.append(p);
        }
        all += ini.all;
        if (!ini.flagged.isEmpty())
            flagged.append(ini.flagged);
        // profiles profiles.ini does not list (a copied folder) still count for the newest session
        for (const QFileInfo &fi : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const QString p = QDir::cleanPath(fi.absoluteFilePath());
            if (!all.contains(p) && QFileInfo::exists(p + QStringLiteral("/prefs.js")))
                all.append(p);
        }
    }
    if (installs.size() == 1)
        return installs.first();
    if (installs.size() > 1) {
        const QString n = newestSession(installs);
        return n.isEmpty() ? installs.first() : n;
    }
    if (const QString n = newestSession(all); !n.isEmpty())
        return n;
    for (const QString &p : std::as_const(flagged)) {
        if (QFileInfo(p).isDir())
            return p;
    }
    return {};
}

QString sessionFileOf(const QString &profileDir)
{
    if (profileDir.isEmpty())
        return {};
    const QStringList files{recoveryOf(profileDir),
                            profileDir + QStringLiteral("/sessionstore-backups/recovery.baklz4"),
                            profileDir + QStringLiteral("/sessionstore.jsonlz4")};
    for (const QString &f : files) {
        if (QFileInfo::exists(f))
            return f;
    }
    return {};
}

std::optional<Session> parseSession(const QByteArray &json)
{
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return std::nullopt;
    const QJsonObject root = doc.object();
    Session s;
    const QJsonArray windows = root.value(QLatin1String("windows")).toArray();
    for (qsizetype w = 0; w < windows.size(); ++w) {
        const QJsonObject win = windows[w].toObject();
        if (win.value(QLatin1String("isPrivate")).toBool())
            continue;
        const int selected = win.value(QLatin1String("selected")).toInt(1) - 1;
        const QJsonArray tabs = win.value(QLatin1String("tabs")).toArray();
        int order = 0;
        for (qsizetype t = 0; t < tabs.size(); ++t) {
            const QJsonObject tab = tabs[t].toObject();
            const QJsonArray entries = tab.value(QLatin1String("entries")).toArray();
            if (entries.isEmpty())
                continue;
            const qsizetype at = std::clamp<qsizetype>(tab.value(QLatin1String("index")).toInt(int(entries.size())) - 1,
                                                        0, entries.size() - 1);
            const QJsonObject e = entries[at].toObject();
            const QString url = e.value(QLatin1String("url")).toString();
            if (url.isEmpty() || skippedScheme(url))
                continue;
            BrowserPage p;
            p.url = url;
            p.title = e.value(QLatin1String("title")).toString();
            p.window = int(w);
            p.index = order++;
            p.active = t == selected;
            s.pages.append(p);
        }
        addSessionCookies(win.value(QLatin1String("cookies")).toArray(), s.cookies);   // older layout
    }
    addSessionCookies(root.value(QLatin1String("cookies")).toArray(), s.cookies);
    return s;
}

std::optional<Session> readSessionFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return std::nullopt;
    const auto plain = decodeMozLz4(f.readAll());
    if (!plain)
        return std::nullopt;
    return parseSession(*plain);
}

QList<Cookie> readCookieDb(const QString &cookiesSqlite)
{
    QList<Cookie> out;
    if (!QFileInfo::exists(cookiesSqlite))
        return out;
    QTemporaryDir tmp;   // Firefox holds the db locked while it runs: read a copy, never the file itself
    if (!tmp.isValid())
        return out;
    const QString copy = tmp.filePath(QStringLiteral("cookies.sqlite"));
    for (const char *suffix : {"", "-wal"}) {
        const QString src = cookiesSqlite + QLatin1String(suffix);
        if (QFileInfo::exists(src) && !QFile::copy(src, copy + QLatin1String(suffix)) && !*suffix)
            return out;
    }
    const QString conn = QStringLiteral("hxidm-browser-%1").arg(QUuid::createUuid().toString(QUuid::Id128));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        db.setDatabaseName(copy);
        if (db.open()) {
            const QSqlRecord cols = db.record(QStringLiteral("moz_cookies"));
            const bool hasOa = cols.contains(QStringLiteral("originAttributes"));
            const bool hasCreation = cols.contains(QStringLiteral("creationTime"));
            QSqlQuery q(db);
            q.setForwardOnly(true);
            const QString sql = QStringLiteral("SELECT host, name, value, path, expiry, isSecure, %1, %2 FROM moz_cookies")
                                    .arg(hasCreation ? QStringLiteral("creationTime") : QStringLiteral("0"),
                                         hasOa ? QStringLiteral("originAttributes") : QStringLiteral("''"));
            if (q.exec(sql)) {
                while (q.next()) {
                    if (!q.value(7).toString().isEmpty())
                        continue;   // a container, private window or partitioned (third-party) cookie
                    Cookie c;
                    c.host = q.value(0).toString();
                    c.name = q.value(1).toString();
                    c.value = q.value(2).toString();
                    c.path = q.value(3).toString();
                    c.expiry = normalizeExpiry(q.value(4).toLongLong());
                    c.secure = q.value(5).toInt() != 0;
                    c.creation = q.value(6).toLongLong();
                    out.append(c);
                }
            }
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(conn);
    return out;
}

} // namespace hxidm::browser
