// SQLite (QtSql, WAL) persistence: tasks with resume blobs, queues, settings, plugin settings.
// Schema versioned with ordered migrations. Use from one thread (the TaskManager's).
#pragma once

#include <hxidm/services.h>

#include <QJsonObject>
#include <QSqlDatabase>

namespace hxidm::core {

// How far the add() pipeline got; persisted so a restart does not re-run resolvers.
enum class PipelineStage : int { Resolve = 0, Accelerate = 1, Ready = 2 };

struct TaskRecord {
    TaskSnapshot snapshot;
    QByteArray resume;
    PipelineStage stage = PipelineStage::Resolve;
    int retries = 0;
};

class Store {
public:
    static constexpr int kSchemaVersion = 1;

    Store();
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;

    bool open(const QString &path);
    bool isOpen() const;
    int schemaVersion() const;
    QString journalMode() const;

    bool saveTask(const TaskRecord &r);
    bool saveResume(TaskId id, const QByteArray &resume, qint64 done, qint64 total);
    bool removeTask(TaskId id);
    QList<TaskRecord> loadTasks() const;
    quint64 maxTaskId() const;

    bool saveQueue(const QueueConfig &q);
    bool removeQueue(const QString &name);
    QList<QueueConfig> loadQueues() const;

    QJsonValue setting(const QString &key, const QJsonValue &fallback = {}) const;
    bool setSetting(const QString &key, const QJsonValue &value);

    QJsonObject pluginSettings(const QString &pluginId) const;
    bool setPluginSettings(const QString &pluginId, const QJsonObject &settings);
    bool pluginEnabled(const QString &pluginId, bool fallback = true) const;
    bool setPluginEnabled(const QString &pluginId, bool enabled);

private:
    bool migrate();
    bool exec(const QString &sql) const;

    QString m_connection;
    QSqlDatabase m_db;
};

} // namespace hxidm::core
