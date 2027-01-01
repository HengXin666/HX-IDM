#include "TaskListModel.h"

#include "TaskFormat.h"

namespace hxidm::app {

TaskListModel::TaskListModel(TaskManager *tasks, QObject *parent)
    : QAbstractListModel(parent), tasks_(tasks)
{
    connect(tasks, &TaskManager::taskAdded, this, &TaskListModel::onAdded);
    connect(tasks, &TaskManager::taskChanged, this, &TaskListModel::onChanged);
    connect(tasks, &TaskManager::taskRemoved, this, &TaskListModel::onRemoved);
    reload();
}

int TaskListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(rows_.size());
}

QVariant TaskListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= rows_.size())
        return {};
    return roleValue(rows_.at(index.row()), role);
}

static QVariantList filesOf(const TaskSnapshot &t)
{
    QVariantList out;
    for (const auto &f : t.files)
        out.append(QVariantMap{{QStringLiteral("index"), f.index}, {QStringLiteral("path"), f.path},
                               {QStringLiteral("size"), double(f.size)}, {QStringLiteral("done"), double(f.done)},
                               {QStringLiteral("wanted"), f.wanted}, {QStringLiteral("priority"), f.priority}});
    return out;
}

static QVariantList segmentsOf(const TaskProgress &p)
{
    static const char *states[] = {"pending", "active", "slow", "done", "failed"};
    QVariantList out;
    for (const auto &s : p.segments) {
        const qint64 len = s.end < 0 ? -1 : s.end - s.begin;
        out.append(QVariantMap{{QStringLiteral("begin"), double(s.begin)}, {QStringLiteral("end"), double(s.end)},
                               {QStringLiteral("done"), double(s.done)}, {QStringLiteral("worker"), s.worker},
                               {QStringLiteral("state"), QString::fromLatin1(states[int(s.state)])},
                               {QStringLiteral("speed"), double(s.speed)},
                               {QStringLiteral("progress"), len > 0 ? double(s.done) / double(len) : 0.0}});
    }
    return out;
}

QVariant TaskListModel::roleValue(const TaskSnapshot &t, int role)
{
    const auto &p = t.progress;
    switch (role) {
    case IdRole: return qulonglong(t.id.value);
    case NameRole: return t.displayName.isEmpty() ? nameFromSource(t.spec.source) : t.displayName;
    case StateRole: return stateKey(t.state);
    case TotalRole: return double(p.total);
    case DoneRole: return double(p.done);
    case ProgressRole: return p.total > 0 ? qBound(0.0, double(p.done) / double(p.total), 1.0)
                                          : (t.state == TaskState::Completed ? 1.0 : 0.0);
    case DownSpeedRole: return double(p.downSpeed);
    case UpSpeedRole: return double(p.upSpeed);
    case EtaRole: return double(etaSeconds(p));
    case ConnectionsRole: return p.connections;
    case SeedsRole: return p.seeds;
    case EngineRole: return t.engine;
    case QueueRole: return t.spec.queue;
    case SeriesRole: return seriesKey(t.displayName.isEmpty() ? nameFromSource(t.spec.source) : t.displayName);
    case ErrorRole: return t.error.message;
    case SegmentsLevelsRole: return levelsOf(p.map);
    case MapPartsRole: return mapParts(p.map);
    case FilesRole: return filesOf(t);
    case SegmentsRole: return segmentsOf(p);
    case CategoryRole: return categoryOf(t);
    case SourceRole: return t.spec.source;
    case SaveDirRole: return t.spec.saveDir;
    case MirrorsRole: return t.spec.mirrors;
    case TrackersRole: return trackersOf(t.spec.source);
    case CreatedRole: return t.createdAt;
    case StageRole: return p.stage;
    }
    return {};
}

QHash<int, QByteArray> TaskListModel::roleNames() const
{
    return {{IdRole, "id"}, {NameRole, "name"}, {StateRole, "state"}, {TotalRole, "total"}, {DoneRole, "done"},
            {ProgressRole, "progress"}, {DownSpeedRole, "downSpeed"}, {UpSpeedRole, "upSpeed"}, {EtaRole, "eta"},
            {ConnectionsRole, "connections"}, {SeedsRole, "seeds"}, {EngineRole, "engine"}, {QueueRole, "queue"},
            {SeriesRole, "series"}, {ErrorRole, "error"}, {SegmentsLevelsRole, "segmentsLevels"},
            {MapPartsRole, "mapParts"}, {FilesRole, "files"}, {SegmentsRole, "segments"},
            {CategoryRole, "category"}, {SourceRole, "source"}, {SaveDirRole, "saveDir"},
            {MirrorsRole, "mirrors"}, {TrackersRole, "trackers"}, {CreatedRole, "createdAt"},
            {StageRole, "stage"}};
}

const TaskSnapshot *TaskListModel::snapshotAt(int row) const
{
    return row >= 0 && row < rows_.size() ? &rows_.at(row) : nullptr;
}

int TaskListModel::rowOf(TaskId id) const
{
    for (int i = 0; i < rows_.size(); ++i)
        if (rows_.at(i).id == id)
            return i;
    return -1;
}

QVariantMap TaskListModel::get(qulonglong id) const
{
    QVariantMap out;
    const int row = rowOf(TaskId{id});
    if (row < 0)
        return out;
    const auto names = roleNames();
    for (auto it = names.begin(); it != names.end(); ++it)
        out.insert(QString::fromLatin1(it.value()), roleValue(rows_.at(row), it.key()));
    return out;
}

qulonglong TaskListModel::idOfName(const QString &name) const
{
    for (const auto &t : rows_)
        if (roleValue(t, NameRole).toString() == name)
            return t.id.value;
    return 0;
}

void TaskListModel::reload()
{
    beginResetModel();
    rows_ = tasks_ ? tasks_->tasks() : QList<TaskSnapshot>{};
    endResetModel();
    recount();
}

void TaskListModel::onAdded(TaskId id)
{
    const auto snap = tasks_->task(id);
    if (!snap || rowOf(id) >= 0)
        return;
    beginInsertRows({}, int(rows_.size()), int(rows_.size()));
    rows_.append(*snap);
    endInsertRows();
    recount();
}

void TaskListModel::onChanged(TaskId id)
{
    const int row = rowOf(id);
    const auto snap = tasks_->task(id);
    if (row < 0 || !snap)
        return onAdded(id);
    const bool countsMove = rows_.at(row).state != snap->state || rows_.at(row).spec.queue != snap->spec.queue;
    rows_[row] = *snap;
    emit dataChanged(index(row), index(row));
    emit taskUpdated(id.value);
    if (countsMove)
        recount();
}

void TaskListModel::onRemoved(TaskId id)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    rows_.removeAt(row);
    endRemoveRows();
    recount();
}

void TaskListModel::recount()
{
    QVariantMap c;
    auto bump = [&c](const QString &k) { c[k] = c.value(k).toInt() + 1; };
    for (const auto &t : rows_) {
        bump(QStringLiteral("all"));
        if (isActive(t.state))
            bump(QStringLiteral("downloading"));
        if (t.state == TaskState::Completed || t.state == TaskState::Seeding)
            bump(QStringLiteral("completed"));
        if (t.state == TaskState::Paused || t.state == TaskState::Failed)
            bump(QStringLiteral("paused"));
        bump(QStringLiteral("cat:") + categoryOf(t));
        bump(QStringLiteral("queue:") + t.spec.queue);
    }
    if (c != counts_) {
        counts_ = c;
        emit countsChanged();
    }
}

} // namespace hxidm::app
