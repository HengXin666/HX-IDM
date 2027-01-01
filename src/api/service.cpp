#include "service.h"

#include "taskjson.h"

#include <QSet>
#include <algorithm>

namespace hxidm::api {

namespace {
ApiError notFound(const QJsonValue &id)
{
    return {ApiError::Kind::NotFound, QStringLiteral("task not found: %1").arg(id.toVariant().toString())};
}

bool isStopped(TaskState s) { return s == TaskState::Completed || s == TaskState::Failed; }
bool isWaiting(TaskState s)
{
    return s == TaskState::Queued || s == TaskState::Paused || s == TaskState::Selecting;
}

QJsonObject queueJson(const QueueConfig &q)
{
    return {{"name", q.name},
            {"maxActive", q.maxActive},
            {"speedLimit", double(q.speedLimit)},
            {"scheduleCron", q.scheduleCron},
            {"stopCron", q.stopCron}};
}
} // namespace

QString ApiError::code() const
{
    switch (kind) {
    case Kind::BadRequest: return QStringLiteral("bad_request");
    case Kind::NotFound: return QStringLiteral("not_found");
    case Kind::Conflict: return QStringLiteral("conflict");
    }
    return {};
}

TaskSpec specFromJson(const QString &source, const QJsonObject &body)
{
    TaskSpec spec;
    spec.source = source.trimmed();
    spec.saveDir = body.value("saveDir").toString(body.value("dir").toString());
    spec.fileName = body.value("fileName").toString(body.value("out").toString());
    if (const auto q = body.value("queue").toString(); !q.isEmpty())
        spec.queue = q;
    spec.engine = body.value("engine").toString();
    const auto headers = body.value("headers").toObject();
    for (auto it = headers.begin(); it != headers.end(); ++it)
        spec.headers.insert(it.key(), it.value().toString());
    const auto addHeader = [&](const char *field, const char *header) {
        if (const auto v = body.value(QLatin1String(field)).toString(); !v.isEmpty())
            spec.headers.insert(QString::fromLatin1(header), v);
    };
    addHeader("referer", "Referer");
    addHeader("cookie", "Cookie");
    addHeader("userAgent", "User-Agent");
    for (const auto &m : body.value("mirrors").toArray())
        if (!m.toString().isEmpty())
            spec.mirrors.append(m.toString());
    spec.options = body.value("options").toObject().toVariantMap();
    if (const auto a = body.value("autoSelect"); a.isBool())   // explicit false makes core ask (Selecting)
        spec.options.insert(QStringLiteral("autoSelect"), a.toBool());
    return spec;
}

ApiService::ApiService(TaskManager &tasks, PluginLister plugins)
    : m_tasks(tasks), m_plugins(std::move(plugins))
{
}

std::optional<TaskSnapshot> ApiService::find(const QJsonValue &id) const
{
    const auto tid = parseTaskId(id);
    return tid ? m_tasks.task(*tid) : std::nullopt;
}

Outcome ApiService::withTask(const QJsonValue &id, const std::function<QJsonValue(const TaskSnapshot &)> &fn) const
{
    const auto t = find(id);
    if (!t)
        return notFound(id);
    return fn(*t);
}

QJsonArray ApiService::listTasks(std::optional<TaskState> filter) const
{
    QJsonArray out;
    for (const auto &t : m_tasks.tasks())
        if (!filter || t.state == *filter)
            out.append(taskJson(t));
    return out;
}

Outcome ApiService::getTask(const QJsonValue &id) const
{
    return withTask(id, [](const TaskSnapshot &t) {
        auto o = taskJson(t);
        o.insert("pendingSelection", pendingSelectionJson(t));
        return QJsonValue(o);
    });
}

Outcome ApiService::addTasks(const QJsonObject &body)
{
    QStringList sources;
    if (body.value("url").isString())
        sources.append(body.value("url").toString());
    for (const auto &u : body.value("urls").toArray())
        sources.append(u.toString());
    sources.removeIf([](const QString &s) { return s.trimmed().isEmpty(); });
    if (sources.isEmpty())
        return ApiError{ApiError::Kind::BadRequest, QStringLiteral("url or urls is required")};
    QJsonArray created;
    for (const auto &src : sources) {
        const TaskId id = m_tasks.add(specFromJson(src, body));
        if (!id.valid())
            return ApiError{ApiError::Kind::BadRequest, QStringLiteral("rejected source: %1").arg(src)};
        created.append(QJsonObject{{"id", idString(id)}, {"gid", gidOf(id)}});
    }
    return QJsonObject{{"tasks", created}};
}

Outcome ApiService::pause(const QJsonValue &id)
{
    return withTask(id, [this](const TaskSnapshot &t) {
        m_tasks.pause(t.id);
        return QJsonValue(QJsonObject{{"id", idString(t.id)}});
    });
}

Outcome ApiService::resume(const QJsonValue &id)
{
    return withTask(id, [this](const TaskSnapshot &t) {
        m_tasks.start(t.id);
        return QJsonValue(QJsonObject{{"id", idString(t.id)}});
    });
}

Outcome ApiService::remove(const QJsonValue &id, bool deleteFiles)
{
    return withTask(id, [this, deleteFiles](const TaskSnapshot &t) {
        m_tasks.remove(t.id, deleteFiles);
        return QJsonValue(QJsonObject{{"id", idString(t.id)}, {"deleteFiles", deleteFiles}});
    });
}

QJsonObject ApiService::pauseAll()
{
    m_tasks.pauseAll();
    return {{"ok", true}};
}

QJsonObject ApiService::resumeAll()
{
    m_tasks.startAll();
    return {{"ok", true}};
}

QJsonArray ApiService::selections(std::optional<TaskId> only) const
{
    QJsonArray out;
    for (const auto &t : m_tasks.tasks())
        if (t.state == TaskState::Selecting && (!only || t.id == *only))
            out.append(pendingSelectionJson(t));
    return out;
}

Outcome ApiService::resolveSelection(const QJsonObject &args)
{
    const auto t = find(args.value("taskId"));
    if (!t)
        return notFound(args.value("taskId"));
    if (t->state != TaskState::Selecting)
        return ApiError{ApiError::Kind::Conflict, QStringLiteral("task has no pending selection")};
    const auto pending = pendingSelectionJson(*t).toObject();
    const auto requestId = args.value("requestId").toString();
    if (!requestId.isEmpty() && requestId != pending.value("requestId").toString())
        return ApiError{ApiError::Kind::Conflict, QStringLiteral("stale requestId: %1").arg(requestId)};

    QSet<qint32> known;
    for (const auto &f : t->files)
        known.insert(f.index);
    QList<qint32> wanted;
    const bool files = pending.value("kind").toString() == QLatin1String("files");
    if (files) {
        if (args.contains("optionIndex"))
            return ApiError{ApiError::Kind::BadRequest, QStringLiteral("use fileIndices for file selections")};
        for (const auto &v : args.value("fileIndices").toArray()) {
            const int i = v.toInt(-1);
            if (!known.contains(i) || wanted.contains(i))
                return ApiError{ApiError::Kind::BadRequest, QStringLiteral("invalid file index: %1").arg(i)};
            wanted.append(i);
        }
        if (wanted.isEmpty())
            wanted = QList<qint32>(known.begin(), known.end());
    } else {
        const int i = args.value("optionIndex").toInt(-1);
        if (!known.contains(i))
            return ApiError{ApiError::Kind::BadRequest, QStringLiteral("optionIndex is required and must be listed")};
        wanted.append(i);
    }
    std::sort(wanted.begin(), wanted.end());
    m_tasks.resolveSelection(t->id, wanted);
    return QJsonObject{{"resolved", pending.value("requestId")}, {"taskId", idString(t->id)}};
}

QJsonArray ApiService::queues() const
{
    QJsonArray out;
    for (const auto &q : m_tasks.queues())
        out.append(queueJson(q));
    return out;
}

Outcome ApiService::updateQueue(const QString &name, const QJsonObject &body)
{
    if (name.trimmed().isEmpty())
        return ApiError{ApiError::Kind::BadRequest, QStringLiteral("queue name is required")};
    QueueConfig q;
    q.name = name;
    for (const auto &existing : m_tasks.queues())
        if (existing.name == name)
            q = existing;
    if (body.contains("maxActive")) {
        const int n = body.value("maxActive").toInt(-1);
        if (n < 1)
            return ApiError{ApiError::Kind::BadRequest, QStringLiteral("maxActive must be >= 1")};
        q.maxActive = n;
    }
    if (body.contains("speedLimit")) {
        const double v = body.value("speedLimit").toDouble(-1);
        if (v < 0)
            return ApiError{ApiError::Kind::BadRequest, QStringLiteral("speedLimit must be >= 0")};
        q.speedLimit = qint64(v);
    }
    if (body.contains("scheduleCron"))
        q.scheduleCron = body.value("scheduleCron").toString();
    if (body.contains("stopCron"))
        q.stopCron = body.value("stopCron").toString();
    m_tasks.setQueue(q);
    return queueJson(q);
}

QJsonObject ApiService::stats() const
{
    qint64 down = 0, up = 0;
    int active = 0, waiting = 0, stopped = 0;
    const auto all = m_tasks.tasks();
    for (const auto &t : all) {
        down += t.progress.downSpeed;
        up += t.progress.upSpeed;
        if (isStopped(t.state))
            ++stopped;
        else if (isWaiting(t.state))
            ++waiting;
        else
            ++active;
    }
    return {{"downloadSpeed", double(down)},
            {"uploadSpeed", double(up)},
            {"numActive", active},
            {"numWaiting", waiting},
            {"numStopped", stopped},
            {"numTotal", int(all.size())},
            {"downloadLimit", double(m_downLimit)},
            {"uploadLimit", double(m_upLimit)}};
}

void ApiService::setGlobalLimit(std::optional<qint64> down, std::optional<qint64> up)
{
    m_downLimit = down.value_or(m_downLimit);
    m_upLimit = up.value_or(m_upLimit);
    m_tasks.bandwidth().setGlobalLimit(m_downLimit, m_upLimit);
}

QJsonArray ApiService::engines() const
{
    QJsonArray out;
    for (const Engine *e : m_tasks.registry().engines())
        out.append(QJsonObject{{"id", e->id()}, {"schemes", QJsonArray::fromStringList(e->schemes())}});
    return out;
}

QJsonArray ApiService::plugins() const
{
    if (m_plugins)
        return m_plugins();
    QJsonArray out;
    for (const Hook *h : m_tasks.registry().hooks())
        out.append(QJsonObject{{"id", h->id()}, {"kind", "hook"}});
    return out;
}

} // namespace hxidm::api
