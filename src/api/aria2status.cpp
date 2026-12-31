#include "aria2rpc.h"
#include "taskjson.h"

#include <QDir>

namespace hxidm::api {

QString aria2Status(TaskState s)
{
    switch (s) {
    case TaskState::Queued:
    case TaskState::Selecting: return QStringLiteral("waiting");
    case TaskState::Paused: return QStringLiteral("paused");
    case TaskState::Resolving:
    case TaskState::Downloading:
    case TaskState::Verifying:
    case TaskState::Seeding: return QStringLiteral("active");
    case TaskState::Completed: return QStringLiteral("complete");
    case TaskState::Failed: return QStringLiteral("error");
    }
    return QStringLiteral("error");
}

namespace {
QString num(qint64 v) { return QString::number(qMax<qint64>(v, 0)); }

QJsonArray uris(const TaskSnapshot &t)
{
    QJsonArray out{QJsonObject{{"uri", t.spec.source}, {"status", "used"}}};
    for (const auto &m : t.spec.mirrors)
        out.append(QJsonObject{{"uri", m}, {"status", "waiting"}});
    return out;
}

QJsonArray filesOf(const TaskSnapshot &t)
{
    const QDir dir(t.spec.saveDir);
    QJsonArray out;
    if (t.files.isEmpty()) {
        const QString name = !t.spec.fileName.isEmpty() ? t.spec.fileName : t.displayName;
        out.append(QJsonObject{{"index", "1"},
                               {"path", name.isEmpty() ? QString() : dir.filePath(name)},
                               {"length", num(t.progress.total)},
                               {"completedLength", num(t.progress.done)},
                               {"selected", "true"},
                               {"uris", uris(t)}});
        return out;
    }
    for (const auto &f : t.files)
        out.append(QJsonObject{{"index", QString::number(f.index + 1)},
                               {"path", dir.filePath(f.path)},
                               {"length", num(f.size)},
                               {"completedLength", num(f.done)},
                               {"selected", f.wanted ? "true" : "false"},
                               {"uris", t.engine == QLatin1String("bt") ? QJsonArray{} : uris(t)}});
    return out;
}

QString errorCode(const TaskSnapshot &t)
{
    switch (t.error.kind) {
    case TaskError::Kind::None: return QStringLiteral("0");
    case TaskError::Kind::Network: return QStringLiteral("6");
    case TaskError::Kind::Http: return QStringLiteral("22");
    case TaskError::Kind::Disk: return QStringLiteral("15");
    case TaskError::Kind::Checksum: return QStringLiteral("32");
    case TaskError::Kind::Protocol: return QStringLiteral("1");
    case TaskError::Kind::Cancelled: return QStringLiteral("7");
    case TaskError::Kind::Plugin: return QStringLiteral("1");
    }
    return QStringLiteral("1");
}
} // namespace

QJsonObject aria2StatusJson(const TaskSnapshot &t, const QStringList &keys)
{
    const auto &p = t.progress;
    QJsonObject o{{"gid", gidOf(t.id)},
                  {"status", aria2Status(t.state)},
                  {"totalLength", num(p.total)},
                  {"completedLength", num(p.done)},
                  {"uploadLength", "0"},
                  {"downloadSpeed", num(p.downSpeed)},
                  {"uploadSpeed", num(p.upSpeed)},
                  {"connections", QString::number(p.connections)},
                  {"numSeeders", QString::number(p.seeds)},
                  {"pieceLength", "0"},
                  {"numPieces", QString::number(p.map.cells)},
                  {"dir", t.spec.saveDir},
                  {"files", filesOf(t)},
                  {"errorCode", errorCode(t)},
                  {"errorMessage", t.error.message}};
    if (t.engine == QLatin1String("bt")) {
        o.insert("bittorrent", QJsonObject{{"info", QJsonObject{{"name", t.displayName}}}});
        o.insert("seeder", t.state == TaskState::Seeding ? "true" : "false");
    }
    if (keys.isEmpty())
        return o;
    QJsonObject filtered;
    for (const auto &k : keys)
        if (o.contains(k))
            filtered.insert(k, o.value(k));
    return filtered;
}

QJsonObject Aria2Rpc::notificationFor(const TaskEvent &e)
{
    QString method;
    switch (e.kind) {
    case TaskEvent::Kind::Started: method = QStringLiteral("aria2.onDownloadStart"); break;
    case TaskEvent::Kind::Paused: method = QStringLiteral("aria2.onDownloadPause"); break;
    case TaskEvent::Kind::Removed: method = QStringLiteral("aria2.onDownloadStop"); break;
    case TaskEvent::Kind::Failed: method = QStringLiteral("aria2.onDownloadError"); break;
    case TaskEvent::Kind::Completed:
        method = e.task.engine == QLatin1String("bt") ? QStringLiteral("aria2.onBtDownloadComplete")
                                                       : QStringLiteral("aria2.onDownloadComplete");
        break;
    case TaskEvent::Kind::Added: return {};
    }
    return {{"jsonrpc", "2.0"},
            {"method", method},
            {"params", QJsonArray{QJsonObject{{"gid", gidOf(e.task.id)}}}}};
}

} // namespace hxidm::api
