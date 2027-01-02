// Synthetic Firefox profiles for tests: profiles.ini, a mozLz4 sessionstore and a cookies.sqlite with Firefox's
// moz_cookies columns. Everything is made up here; no real profile data.
//   ProfileFixture fx(tmp.path());                       // <home>/.config/mozilla/firefox/ab12cd34.default-release
//   fx.writeSession(ProfileFixture::sessionJson({{"https://a.example/", "A"}}));
//   fx.addCookie({".example.com", "sid", "1"});  fx.writeCookies();
#pragma once

#include "firefox.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

struct FixtureCookie {
    QString host, name, value;
    QString path = QStringLiteral("/");
    qint64 expiry = QDateTime::currentSecsSinceEpoch() + 86400;   // raw, as stored (seconds or ms)
    bool secure = false;
    QString originAttributes;
    qint64 creation = 0;
};

struct FixtureTab {
    QString url, title;
    QStringList back;   // earlier history entries (the tab's index points past them)
};

class ProfileFixture {
public:
    explicit ProfileFixture(const QString &home, const QString &rootRel = QStringLiteral(".config/mozilla/firefox"),
                            const QString &name = QStringLiteral("ab12cd34.default-release"), bool install = true)
        : home(home), root(home + u'/' + rootRel), dir(root + u'/' + name)
    {
        QDir().mkpath(dir + QStringLiteral("/sessionstore-backups"));
        QFile prefs(dir + QStringLiteral("/prefs.js"));
        prefs.open(QIODevice::WriteOnly);
        QFile ini(root + QStringLiteral("/profiles.ini"));
        ini.open(QIODevice::WriteOnly);
        QByteArray text = "[Profile0]\nName=default-release\nIsRelative=1\nPath=" + name.toUtf8() + "\n\n";
        if (install)
            text += "[Install4F96D1932A9F858E]\nDefault=" + name.toUtf8() + "\nLocked=1\n\n";
        text += "[General]\nStartWithLastProfile=1\nVersion=2\n";
        ini.write(text);
    }

    static QByteArray sessionJson(const QList<QList<FixtureTab>> &windows, const QList<FixtureCookie> &sessionCookies = {},
                                  int padding = 0)
    {
        QJsonArray wins;
        for (const auto &w : windows) {
            QJsonArray tabs;
            for (const FixtureTab &t : w) {
                QJsonArray entries;
                for (const QString &b : t.back)
                    entries.append(QJsonObject{{QStringLiteral("url"), b}, {QStringLiteral("title"), QStringLiteral("old")}});
                QJsonObject e{{QStringLiteral("url"), t.url}, {QStringLiteral("title"), t.title}};
                if (padding > 0)   // real entries carry serialized page state; this makes the file realistic in size
                    e.insert(QStringLiteral("structuredCloneState"), QString(padding, u'x'));
                entries.append(e);
                tabs.append(QJsonObject{{QStringLiteral("entries"), entries}, {QStringLiteral("index"), int(entries.size())},
                                        {QStringLiteral("hidden"), false}});
            }
            wins.append(QJsonObject{{QStringLiteral("tabs"), tabs}, {QStringLiteral("selected"), 1}});
        }
        QJsonArray cookies;
        for (const FixtureCookie &c : sessionCookies) {
            QJsonObject oa{{QStringLiteral("userContextId"), c.originAttributes.isEmpty() ? 0 : 1},
                           {QStringLiteral("privateBrowsingId"), 0}, {QStringLiteral("firstPartyDomain"), QString()},
                           {QStringLiteral("partitionKey"), QString()}};
            cookies.append(QJsonObject{{QStringLiteral("host"), c.host}, {QStringLiteral("name"), c.name},
                                       {QStringLiteral("value"), c.value}, {QStringLiteral("path"), c.path},
                                       {QStringLiteral("secure"), c.secure}, {QStringLiteral("httponly"), true},
                                       {QStringLiteral("originAttributes"), oa}});
        }
        // a private window is never listed
        wins.append(QJsonObject{{QStringLiteral("isPrivate"), true},
                                {QStringLiteral("tabs"), QJsonArray{QJsonObject{
                                     {QStringLiteral("entries"), QJsonArray{QJsonObject{{QStringLiteral("url"), QStringLiteral("https://private.example/")}}}},
                                     {QStringLiteral("index"), 1}}}}});
        return QJsonDocument(QJsonObject{{QStringLiteral("version"), QJsonArray{QStringLiteral("sessionrestore"), 1}},
                                         {QStringLiteral("windows"), wins}, {QStringLiteral("selectedWindow"), 1},
                                         {QStringLiteral("cookies"), cookies}})
            .toJson(QJsonDocument::Compact);
    }

    QString sessionPath() const { return dir + QStringLiteral("/sessionstore-backups/recovery.jsonlz4"); }
    void writeSession(const QByteArray &json) const
    {
        QFile f(sessionPath() + QStringLiteral(".tmp"));   // Firefox writes a temp file and renames it
        f.open(QIODevice::WriteOnly);
        f.write(hxidm::browser::encodeMozLz4(json));
        f.close();
        QFile::remove(sessionPath());
        QFile::rename(f.fileName(), sessionPath());
    }

    // cookies.sqlite with Firefox's schema. wal: journal in WAL mode and leave the rows in -wal (connection kept open).
    void writeCookies(const QList<FixtureCookie> &cookies, bool wal = false)
    {
        closeWal();
        const QString path = dir + QStringLiteral("/cookies.sqlite");
        for (const char *s : {"", "-wal", "-shm"})
            QFile::remove(path + QLatin1String(s));
        m_conn = QStringLiteral("fixture-%1").arg(QUuid::createUuid().toString(QUuid::Id128));
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_conn);
            db.setDatabaseName(path);
            db.open();
            QSqlQuery q(db);
            if (wal) {
                q.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
                q.exec(QStringLiteral("PRAGMA wal_autocheckpoint=0"));
            }
            q.exec(QStringLiteral(
                "CREATE TABLE moz_cookies (id INTEGER PRIMARY KEY, originAttributes TEXT NOT NULL DEFAULT '', name TEXT, "
                "value TEXT, host TEXT, path TEXT, expiry INTEGER, lastAccessed INTEGER, creationTime INTEGER, "
                "isSecure INTEGER, isHttpOnly INTEGER, inBrowserElement INTEGER DEFAULT 0, sameSite INTEGER DEFAULT 0, "
                "rawSameSite INTEGER DEFAULT 0, schemeMap INTEGER DEFAULT 0, isPartitionedAttributeSet INTEGER DEFAULT 0)"));
            for (const FixtureCookie &c : cookies) {
                q.prepare(QStringLiteral("INSERT INTO moz_cookies (originAttributes, name, value, host, path, expiry, "
                                         "lastAccessed, creationTime, isSecure, isHttpOnly) VALUES (?,?,?,?,?,?,0,?,?,1)"));
                for (const QVariant &v : {QVariant(c.originAttributes.isEmpty() ? QStringLiteral("") : c.originAttributes), QVariant(c.name), QVariant(c.value), QVariant(c.host),
                                          QVariant(c.path), QVariant(c.expiry), QVariant(c.creation), QVariant(c.secure ? 1 : 0)})
                    q.addBindValue(v);
                q.exec();
            }
            if (!wal)
                db.close();
        }
        if (!wal) {
            QSqlDatabase::removeDatabase(m_conn);
            m_conn.clear();
        }
    }
    void closeWal()
    {
        if (m_conn.isEmpty())
            return;
        QSqlDatabase::database(m_conn, false).close();
        QSqlDatabase::removeDatabase(m_conn);
        m_conn.clear();
    }
    ~ProfileFixture() { closeWal(); }

    // mtime can be equal within a second on some file systems: move it on explicitly
    void touch(const QString &file, int secondsAhead) const
    {
        QFile f(file);
        f.open(QIODevice::ReadWrite);
        f.setFileTime(QDateTime::currentDateTime().addSecs(secondsAhead), QFileDevice::FileModificationTime);
    }

    QString home, root, dir;

private:
    QString m_conn;
};
