#include "Store.h"

#include "Log.h"
#include "SpecJson.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

#include <algorithm>

namespace hxidm::core {

namespace {
// Index i holds the statements that take the schema from version i to i + 1.
const QList<QStringList> &migrations()
{
    static const QList<QStringList> m{
        {
            QStringLiteral("CREATE TABLE tasks (id INTEGER PRIMARY KEY, spec TEXT NOT NULL, state TEXT NOT NULL,"
                           " display_name TEXT, engine TEXT, created_at INTEGER, finished_at INTEGER,"
                           " resume BLOB, files TEXT, error TEXT, total INTEGER DEFAULT -1, done INTEGER DEFAULT 0,"
                           " stage INTEGER DEFAULT 0, retries INTEGER DEFAULT 0)"),
            QStringLiteral("CREATE TABLE queues (name TEXT PRIMARY KEY, config TEXT NOT NULL)"),
            QStringLiteral("CREATE TABLE settings (key TEXT PRIMARY KEY, value TEXT NOT NULL)"),
            QStringLiteral("CREATE TABLE plugin_settings (plugin_id TEXT PRIMARY KEY, settings TEXT NOT NULL"
                           " DEFAULT '{}', enabled INTEGER NOT NULL DEFAULT 1)"),
        },
    };
    return m;
}

QString compact(const QJsonObject &o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }
QString compact(const QJsonArray &a) { return QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact)); }
QJsonObject objectOf(const QString &s) { return QJsonDocument::fromJson(s.toUtf8()).object(); }
QJsonArray arrayOf(const QString &s) { return QJsonDocument::fromJson(s.toUtf8()).array(); }
qint64 msOf(const QDateTime &d) { return d.isValid() ? d.toMSecsSinceEpoch() : 0; }
QDateTime dateOf(qint64 ms) { return ms ? QDateTime::fromMSecsSinceEpoch(ms) : QDateTime(); }

bool run(QSqlQuery &q)
{
    if (q.exec())
        return true;
    qCWarning(lcCore) << "sql failed:" << q.lastError().text() << q.lastQuery();
    return false;
}
} // namespace

Store::Store() : m_connection(QStringLiteral("hxidm-store-") + QUuid::createUuid().toString(QUuid::WithoutBraces)) {}

Store::~Store()
{
    if (m_db.isValid()) {
        m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(m_connection);
    }
}

bool Store::exec(const QString &sql) const
{
    QSqlQuery q(m_db);
    if (q.exec(sql))
        return true;
    qCWarning(lcCore) << "sql failed:" << q.lastError().text() << sql;
    return false;
}

bool Store::open(const QString &path)
{
    m_error.clear();
    QDir().mkpath(QFileInfo(path).absolutePath());
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    m_db.setDatabaseName(path);
    if (!m_db.open())
        return fail(QStringLiteral("cannot open %1: %2").arg(path, m_db.lastError().text()));
    const int found = schemaVersion();
    const int latest = int(migrations().size());
    if (found > latest)
        return fail(QStringLiteral("%1 has schema v%2, newer than this build (v%3)").arg(path).arg(found).arg(latest));
    if (!exec(QStringLiteral("PRAGMA journal_mode=WAL")) || !exec(QStringLiteral("PRAGMA synchronous=NORMAL"))
        || !migrate())
        return fail(QStringLiteral("cannot migrate %1 from schema v%2 to v%3").arg(path).arg(found).arg(latest));
    return true;
}

bool Store::fail(const QString &why)
{
    qCWarning(lcCore).noquote() << why;
    m_error = why;
    m_db.close();
    return false;
}

bool Store::isOpen() const { return m_db.isValid() && m_db.isOpen(); }

QString Store::journalMode() const
{
    QSqlQuery q(m_db);
    return q.exec(QStringLiteral("PRAGMA journal_mode")) && q.next() ? q.value(0).toString() : QString();
}

int Store::schemaVersion() const
{
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT version FROM schema_version")) || !q.next())
        return 0;
    return q.value(0).toInt();
}

bool Store::migrate()
{
    if (!exec(QStringLiteral("CREATE TABLE IF NOT EXISTS schema_version (version INTEGER NOT NULL)")))
        return false;
    int version = schemaVersion();
    if (version == 0 && !exec(QStringLiteral("INSERT INTO schema_version (version) VALUES (0)")))
        return false;
    const auto &steps = migrations();
    for (; version < steps.size(); ++version) {
        m_db.transaction();
        bool ok = true;
        for (const auto &sql : steps[version])
            ok = ok && exec(sql);
        ok = ok && exec(QStringLiteral("UPDATE schema_version SET version = %1").arg(version + 1));
        if (!ok) {
            m_db.rollback();
            return false;
        }
        m_db.commit();
    }
    return true;
}

bool Store::saveTask(const TaskRecord &r)
{
    const auto &s = r.snapshot;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO tasks (id, spec, state, display_name, engine, created_at, finished_at, resume,"
        " files, error, total, done, stage, retries) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
    q.addBindValue(qint64(s.id.value));
    q.addBindValue(compact(toJson(s.spec)));
    q.addBindValue(hxidm::stateName(s.state));
    q.addBindValue(s.displayName);
    q.addBindValue(s.engine);
    q.addBindValue(msOf(s.createdAt));
    q.addBindValue(msOf(s.finishedAt));
    q.addBindValue(r.resume);
    q.addBindValue(compact(toJson(s.files)));
    q.addBindValue(compact(toJson(s.error)));
    q.addBindValue(s.progress.total);
    q.addBindValue(s.progress.done);
    q.addBindValue(int(r.stage));
    q.addBindValue(r.retries);
    return run(q);
}

bool Store::saveResume(TaskId id, const QByteArray &resume, qint64 done, qint64 total)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE tasks SET resume = ?, done = ?, total = ? WHERE id = ?"));
    q.addBindValue(resume);
    q.addBindValue(done);
    q.addBindValue(total);
    q.addBindValue(qint64(id.value));
    return run(q);
}

bool Store::removeTask(TaskId id)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("DELETE FROM tasks WHERE id = ?"));
    q.addBindValue(qint64(id.value));
    return run(q);
}

QList<TaskRecord> Store::loadTasks() const
{
    QList<TaskRecord> out;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT id, spec, state, display_name, engine, created_at, finished_at, resume,"
                               " files, error, total, done, stage, retries FROM tasks ORDER BY id")))
        return out;
    while (q.next()) {
        TaskRecord r;
        auto &s = r.snapshot;
        s.id = TaskId{quint64(q.value(0).toLongLong())};
        s.spec = specFromJson(objectOf(q.value(1).toString()));
        auto state = taskStateFromString(q.value(2).toString());
        if (!state) {
            qCWarning(lcCore) << "task" << s.id.value << "has unknown state" << q.value(2).toString();
            state = TaskState::Paused;
        }
        s.state = *state;
        s.displayName = q.value(3).toString();
        s.engine = q.value(4).toString();
        s.createdAt = dateOf(q.value(5).toLongLong());
        s.finishedAt = dateOf(q.value(6).toLongLong());
        r.resume = q.value(7).toByteArray();
        s.files = filesFromJson(arrayOf(q.value(8).toString()));
        s.error = errorFromJson(objectOf(q.value(9).toString()));
        s.progress.total = q.value(10).toLongLong();
        s.progress.done = q.value(11).toLongLong();
        r.stage = PipelineStage(std::clamp(q.value(12).toInt(), 0, 2));
        r.retries = q.value(13).toInt();
        out.append(r);
    }
    return out;
}

quint64 Store::maxTaskId() const
{
    QSqlQuery q(m_db);
    return q.exec(QStringLiteral("SELECT MAX(id) FROM tasks")) && q.next() ? q.value(0).toULongLong() : 0;
}

bool Store::saveQueue(const QueueConfig &cfg)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO queues (name, config) VALUES (?, ?)"));
    q.addBindValue(cfg.name);
    q.addBindValue(compact(toJson(cfg)));
    return run(q);
}

bool Store::removeQueue(const QString &name)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("DELETE FROM queues WHERE name = ?"));
    q.addBindValue(name);
    return run(q);
}

QList<QueueConfig> Store::loadQueues() const
{
    QList<QueueConfig> out;
    QSqlQuery q(m_db);
    if (q.exec(QStringLiteral("SELECT config FROM queues ORDER BY name"))) {
        while (q.next())
            out.append(queueFromJson(objectOf(q.value(0).toString())));
    }
    return out;
}

QJsonValue Store::setting(const QString &key, const QJsonValue &fallback) const
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT value FROM settings WHERE key = ?"));
    q.addBindValue(key);
    if (!q.exec() || !q.next())
        return fallback;
    // Stored as a one-element array so scalars round-trip through QJsonDocument.
    const auto a = arrayOf(q.value(0).toString());
    return a.isEmpty() ? fallback : a.first();
}

bool Store::setSetting(const QString &key, const QJsonValue &value)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO settings (key, value) VALUES (?, ?)"));
    q.addBindValue(key);
    q.addBindValue(compact(QJsonArray{value}));
    return run(q);
}

QJsonObject Store::pluginSettings(const QString &pluginId) const
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT settings FROM plugin_settings WHERE plugin_id = ?"));
    q.addBindValue(pluginId);
    return q.exec() && q.next() ? objectOf(q.value(0).toString()) : QJsonObject();
}

bool Store::setPluginSettings(const QString &pluginId, const QJsonObject &settings)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT INTO plugin_settings (plugin_id, settings) VALUES (?, ?)"
                             " ON CONFLICT(plugin_id) DO UPDATE SET settings = excluded.settings"));
    q.addBindValue(pluginId);
    q.addBindValue(compact(settings));
    return run(q);
}

bool Store::pluginEnabled(const QString &pluginId, bool fallback) const
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT enabled FROM plugin_settings WHERE plugin_id = ?"));
    q.addBindValue(pluginId);
    return q.exec() && q.next() ? q.value(0).toBool() : fallback;
}

bool Store::setPluginEnabled(const QString &pluginId, bool enabled)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT INTO plugin_settings (plugin_id, enabled) VALUES (?, ?)"
                             " ON CONFLICT(plugin_id) DO UPDATE SET enabled = excluded.enabled"));
    q.addBindValue(pluginId);
    q.addBindValue(enabled ? 1 : 0);
    return run(q);
}

} // namespace hxidm::core
