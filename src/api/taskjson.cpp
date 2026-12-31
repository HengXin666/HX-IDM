#include "taskjson.h"

#include <array>
#include <utility>

namespace hxidm::api {

namespace {
constexpr std::array kStates{
    std::pair{TaskState::Queued, "queued"},       std::pair{TaskState::Resolving, "resolving"},
    std::pair{TaskState::Selecting, "selecting"}, std::pair{TaskState::Downloading, "downloading"},
    std::pair{TaskState::Paused, "paused"},       std::pair{TaskState::Seeding, "seeding"},
    std::pair{TaskState::Verifying, "verifying"}, std::pair{TaskState::Completed, "completed"},
    std::pair{TaskState::Failed, "failed"},
};

QString isoOrEmpty(const QDateTime &d) { return d.isValid() ? d.toUTC().toString(Qt::ISODate) : QString(); }
} // namespace

QString stateName(TaskState s)
{
    for (const auto &[state, name] : kStates)
        if (state == s)
            return QString::fromLatin1(name);
    return {};
}

std::optional<TaskState> parseStateName(const QString &name)
{
    for (const auto &[state, n] : kStates)
        if (name.compare(QLatin1StringView(n), Qt::CaseInsensitive) == 0)
            return state;
    return std::nullopt;
}

QString errorKindName(TaskError::Kind k)
{
    switch (k) {
    case TaskError::Kind::None: return QStringLiteral("none");
    case TaskError::Kind::Network: return QStringLiteral("network");
    case TaskError::Kind::Http: return QStringLiteral("http");
    case TaskError::Kind::Disk: return QStringLiteral("disk");
    case TaskError::Kind::Checksum: return QStringLiteral("checksum");
    case TaskError::Kind::Protocol: return QStringLiteral("protocol");
    case TaskError::Kind::Cancelled: return QStringLiteral("cancelled");
    case TaskError::Kind::Plugin: return QStringLiteral("plugin");
    }
    return {};
}

QString idString(TaskId id) { return QString::number(id.value); }

std::optional<TaskId> parseTaskId(const QString &s)
{
    bool ok = false;
    const auto v = s.trimmed().toULongLong(&ok, 10);
    if (ok && v != 0)
        return TaskId{v};
    if (s.size() == 16)
        return parseGid(s);
    return std::nullopt;
}

std::optional<TaskId> parseTaskId(const QJsonValue &v)
{
    if (v.isString())
        return parseTaskId(v.toString());
    if (v.isDouble()) {
        const double d = v.toDouble();
        if (d >= 1 && d == static_cast<double>(static_cast<std::uint64_t>(d)))
            return TaskId{static_cast<std::uint64_t>(d)};
    }
    return std::nullopt;
}

QString gidOf(TaskId id) { return QStringLiteral("%1").arg(id.value, 16, 16, QLatin1Char('0')); }

std::optional<TaskId> parseGid(const QString &gid)
{
    if (gid.size() != 16)
        return std::nullopt;
    bool ok = false;
    const auto v = gid.toULongLong(&ok, 16);
    if (!ok || v == 0)
        return std::nullopt;
    return TaskId{v};
}

QJsonObject fileJson(const FileEntry &f)
{
    return {{"index", f.index},
            {"path", f.path},
            {"size", double(f.size)},
            {"done", double(f.done)},
            {"wanted", f.wanted},
            {"priority", f.priority}};
}

QJsonObject taskJson(const TaskSnapshot &t)
{
    const auto &p = t.progress;
    QJsonArray files;
    for (const auto &f : t.files)
        files.append(fileJson(f));
    QJsonValue eta = QJsonValue::Null;
    if (p.total > 0 && p.downSpeed > 0)
        eta = double((p.total - p.done) / p.downSpeed);
    QJsonValue error = QJsonValue::Null;
    if (t.error.kind != TaskError::Kind::None)
        error = QJsonObject{{"kind", errorKindName(t.error.kind)},
                            {"message", t.error.message},
                            {"retryable", t.error.retryable}};
    return {
        {"id", idString(t.id)},
        {"gid", gidOf(t.id)},
        {"name", t.displayName},
        {"url", t.spec.source},
        {"mirrors", QJsonArray::fromStringList(t.spec.mirrors)},
        {"state", stateName(t.state)},
        {"engine", t.engine},
        {"queue", t.spec.queue},
        {"saveDir", t.spec.saveDir},
        {"fileName", t.spec.fileName},
        {"total", double(p.total)},
        {"done", double(p.done)},
        {"progress", p.total > 0 ? double(p.done) / double(p.total) : 0.0},
        {"downloadSpeed", double(p.downSpeed)},
        {"uploadSpeed", double(p.upSpeed)},
        {"connections", p.connections},
        {"seeds", p.seeds},
        {"eta", eta},
        {"error", error},
        {"files", files},
        {"createdAt", isoOrEmpty(t.createdAt)},
        {"finishedAt", isoOrEmpty(t.finishedAt)},
    };
}

QJsonValue pendingSelectionJson(const TaskSnapshot &t)
{
    if (t.state != TaskState::Selecting)
        return QJsonValue::Null;
    const bool bt = t.engine == QLatin1String("bt");
    QJsonArray items;
    for (const auto &f : t.files)
        items.append(fileJson(f));
    return QJsonObject{{"taskId", idString(t.id)},
                       {"requestId", bt ? QStringLiteral("files") : QStringLiteral("variant")},
                       {"kind", bt ? QStringLiteral("files") : QStringLiteral("options")},
                       {bt ? "files" : "options", items}};
}

std::optional<qint64> parseRate(const QString &raw)
{
    QString s = raw.trimmed();
    if (s.isEmpty())
        return std::nullopt;
    qint64 mul = 1;
    const QChar last = s.back().toUpper();
    if (last == u'K' || last == u'M' || last == u'G') {
        mul = last == u'K' ? 1024 : last == u'M' ? 1024 * 1024 : 1024LL * 1024 * 1024;
        s.chop(1);
    }
    bool ok = false;
    const double v = s.toDouble(&ok);
    if (!ok || v < 0)
        return std::nullopt;
    return static_cast<qint64>(v * double(mul));
}

} // namespace hxidm::api
