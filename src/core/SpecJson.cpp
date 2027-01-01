#include "SpecJson.h"

namespace hxidm::core {

namespace {
QJsonObject hashToJson(const QHash<QString, QString> &h)
{
    QJsonObject o;
    for (auto it = h.begin(); it != h.end(); ++it)
        o.insert(it.key(), it.value());
    return o;
}

QHash<QString, QString> hashFromJson(const QJsonObject &o)
{
    QHash<QString, QString> h;
    for (auto it = o.begin(); it != o.end(); ++it)
        h.insert(it.key(), it.value().toString());
    return h;
}
} // namespace

QJsonObject toJson(const TaskSpec &s)
{
    return {
        {"source", s.source},
        {"saveDir", s.saveDir},
        {"fileName", s.fileName},
        {"queue", s.queue},
        {"engine", s.engine},
        {"headers", hashToJson(s.headers)},
        {"mirrors", QJsonArray::fromStringList(s.mirrors)},
        {"options", QJsonObject::fromVariantMap(s.options)},
    };
}

TaskSpec specFromJson(const QJsonObject &o)
{
    TaskSpec s;
    s.source = o.value("source").toString();
    s.saveDir = o.value("saveDir").toString();
    s.fileName = o.value("fileName").toString();
    s.queue = o.value("queue").toString(QStringLiteral("default"));
    s.engine = o.value("engine").toString();
    s.headers = hashFromJson(o.value("headers").toObject());
    for (const auto &m : o.value("mirrors").toArray())
        s.mirrors.append(m.toString());
    s.options = o.value("options").toObject().toVariantMap();
    return s;
}

QJsonArray toJson(const QList<FileEntry> &files)
{
    QJsonArray a;
    for (const auto &f : files) {
        a.append(QJsonObject{{"index", f.index}, {"path", f.path}, {"size", f.size},
                             {"done", f.done}, {"wanted", f.wanted}, {"priority", f.priority}});
    }
    return a;
}

QList<FileEntry> filesFromJson(const QJsonArray &a)
{
    QList<FileEntry> out;
    for (const auto &v : a) {
        const auto o = v.toObject();
        FileEntry f;
        f.index = o.value("index").toInt();
        f.path = o.value("path").toString();
        f.size = o.value("size").toInteger(-1);
        f.done = o.value("done").toInteger();
        f.wanted = o.value("wanted").toBool(true);
        f.priority = o.value("priority").toInt(4);
        out.append(f);
    }
    return out;
}

QJsonObject toJson(const TaskError &e)
{
    return {{"kind", int(e.kind)}, {"message", e.message}, {"retryable", e.retryable}};
}

TaskError errorFromJson(const QJsonObject &o)
{
    TaskError e;
    e.kind = TaskError::Kind(o.value("kind").toInt());
    e.message = o.value("message").toString();
    e.retryable = o.value("retryable").toBool();
    return e;
}

QJsonObject toJson(const QueueConfig &q)
{
    return {{"name", q.name}, {"maxActive", q.maxActive}, {"speedLimit", q.speedLimit},
            {"scheduleCron", q.scheduleCron}, {"stopCron", q.stopCron}};
}

QueueConfig queueFromJson(const QJsonObject &o)
{
    QueueConfig q;
    q.name = o.value("name").toString();
    q.maxActive = o.value("maxActive").toInt(3);
    q.speedLimit = o.value("speedLimit").toInteger();
    q.scheduleCron = o.value("scheduleCron").toString();
    q.stopCron = o.value("stopCron").toString();
    return q;
}

std::optional<TaskState> taskStateFromString(const QString &s)
{
    for (int i = 0; i <= int(TaskState::Failed); ++i) {
        if (hxidm::stateName(TaskState(i)) == s)
            return TaskState(i);
    }
    return std::nullopt;
}

} // namespace hxidm::core
