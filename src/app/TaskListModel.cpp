#include "TaskListModel.h"

#include "TaskFormat.h"

#include <QTimer>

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
    if (role == WaitReasonRole)
        return waitReason(rows_.at(index.row()));
    if (role == CategoryRole && index.row() < cats_.size())
        return cats_.at(index.row());
    if (QVariant *slot = listSlot(index.row(), role)) {
        if (!slot->isValid())
            *slot = roleValue(rows_.at(index.row()), role);
        return *slot;
    }
    return roleValue(rows_.at(index.row()), role);
}

QVariant *TaskListModel::listSlot(int row, int role) const
{
    if (row < 0 || row >= lists_.size())
        return nullptr;
    ListRoles &l = lists_[row];
    switch (role) {
    case FilesRole: return &l.files;
    case SegmentsRole: return &l.segments;
    case SegmentsLevelsRole: return &l.levels;
    case MapPartsRole: return &l.parts;
    default: return nullptr;
    }
}

namespace {

bool sameFiles(const QList<FileEntry> &a, const QList<FileEntry> &b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i) {
        const auto &x = a[i], &y = b[i];
        if (x.index != y.index || x.path != y.path || x.size != y.size || x.done != y.done || x.wanted != y.wanted
            || x.priority != y.priority)
            return false;
    }
    return true;
}

bool sameSegments(const QList<Segment> &a, const QList<Segment> &b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i) {
        const auto &x = a[i], &y = b[i];
        if (x.begin != y.begin || x.end != y.end || x.done != y.done || x.worker != y.worker || x.state != y.state
            || x.speed != y.speed)
            return false;
    }
    return true;
}

// the file layout segmentsOf maps task offsets with
bool sameLayout(const QList<FileEntry> &a, const QList<FileEntry> &b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i)
        if (a[i].size != b[i].size || a[i].wanted != b[i].wanted)
            return false;
    return true;
}

// what displayNameOf / categoryOf read: the name, the source, the engine and the file layout (not the bytes done)
bool sameNameInputs(const TaskSnapshot &a, const TaskSnapshot &b)
{
    if (a.displayName != b.displayName || a.spec.source != b.spec.source || a.engine != b.engine
        || a.files.size() != b.files.size())
        return false;
    for (qsizetype i = 0; i < a.files.size(); ++i)
        if (a.files[i].path != b.files[i].path || a.files[i].size != b.files[i].size)
            return false;
    return true;
}

} // namespace

QList<int> TaskListModel::changedRoles(const TaskSnapshot &a, const TaskSnapshot &b)
{
    QList<int> out;
    const bool moved = isTransferring(a.state) != isTransferring(b.state);
    for (int role = IdRole; role <= SourceHostRole; ++role) {
        bool changed = false;
        switch (role) {
        case FilesRole: changed = moved || !sameFiles(a.files, b.files); break;
        case SegmentsRole:
            changed = !sameSegments(a.progress.segments, b.progress.segments) || !sameLayout(a.files, b.files)
                      || a.engine != b.engine;
            break;
        case SegmentsLevelsRole:
        case MapPartsRole:
            changed = a.progress.map.cells != b.progress.map.cells || a.progress.map.levels != b.progress.map.levels;
            break;
        case WaitReasonRole:
            changed = a.state != b.state || a.spec.queue != b.spec.queue;
            break;
        // stable roles: compare what they are made of, not two freshly built values (a progress tick changes none)
        case SourceRole:
        case SourceHostRole:
        case TrackersRole: changed = a.spec.source != b.spec.source; break;
        case MirrorsRole: changed = a.spec.mirrors != b.spec.mirrors; break;
        case SaveDirRole: changed = a.spec.saveDir != b.spec.saveDir; break;
        case CreatedRole: changed = a.createdAt != b.createdAt; break;
        case NameRole:
        case SeriesRole:
        case CategoryRole:
            changed = !sameNameInputs(a, b) && roleValue(a, role) != roleValue(b, role);
            break;
        default: changed = roleValue(a, role) != roleValue(b, role); break;
        }
        if (changed)
            out.append(role);
    }
    if (!out.isEmpty() && b.state == TaskState::Queued && !out.contains(int(WaitReasonRole)))
        out.append(WaitReasonRole);   // a queued row says why it waits; anything about it may change that
    return out;
}

// Per file: bytes on disk and a state from them: done | downloading | pending | skipped (unticked).
static QVariantList filesOf(const TaskSnapshot &t)
{
    QVariantList out;
    const bool moving = isTransferring(t.state);
    for (const auto &f : t.files) {
        const double progress = f.size > 0 ? qBound(0.0, double(f.done) / double(f.size), 1.0) : 0.0;
        const QString state = !f.wanted ? QStringLiteral("skipped")
            : (f.size > 0 && f.done >= f.size) ? QStringLiteral("done")
            : (moving && f.done > 0) ? QStringLiteral("downloading") : QStringLiteral("pending");
        out.append(QVariantMap{{QStringLiteral("index"), f.index}, {QStringLiteral("path"), f.path},
                               {QStringLiteral("size"), double(f.size)}, {QStringLiteral("done"), double(f.done)},
                               {QStringLiteral("wanted"), f.wanted}, {QStringLiteral("priority"), f.priority},
                               {QStringLiteral("progress"), progress}, {QStringLiteral("state"), state}});
    }
    return out;
}

static QVariantList segmentsOf(const TaskSnapshot &t)
{
    static const char *states[] = {"pending", "active", "slow", "done", "failed"};
    QVariantList out;
    for (const auto &s : t.progress.segments) {
        const qint64 len = s.end < 0 ? -1 : s.end - s.begin;
        // Multi-file: file = row in files, begin / end inside that file (taskBegin / taskEnd keep the task
        // offsets); file -1 and task offsets otherwise.
        qint64 base = 0;
        const int file = fileRowAtOffset(t, s.begin, &base);
        const qint64 shift = file >= 0 ? base : 0;
        out.append(QVariantMap{{QStringLiteral("begin"), double(s.begin - shift)},
                               {QStringLiteral("end"), double(s.end >= 0 ? s.end - shift : s.end)},
                               {QStringLiteral("taskBegin"), double(s.begin)}, {QStringLiteral("taskEnd"), double(s.end)},
                               {QStringLiteral("done"), double(s.done)}, {QStringLiteral("worker"), s.worker},
                               {QStringLiteral("state"), QString::fromLatin1(states[int(s.state)])},
                               {QStringLiteral("speed"), double(s.speed)},
                               {QStringLiteral("progress"), len > 0 ? double(s.done) / double(len) : 0.0},
                               {QStringLiteral("file"), file}});
    }
    return out;
}

QVariant TaskListModel::roleValue(const TaskSnapshot &t, int role)
{
    const auto &p = t.progress;
    switch (role) {
    case IdRole: return qulonglong(t.id.value);
    case NameRole: return displayNameOf(t);
    case StateRole: return stateKey(t.state);
    case TotalRole: return double(totalOf(t));
    case DoneRole: return double(p.done);
    case ProgressRole: {
        const qint64 total = totalOf(t);
        return total > 0 ? qBound(0.0, double(p.done) / double(total), 1.0)
                         : (t.state == TaskState::Completed ? 1.0 : 0.0);
    }
    case DownSpeedRole: return double(p.downSpeed);
    case UpSpeedRole: return double(p.upSpeed);
    case EtaRole: return double(etaSeconds(p));
    case ConnectionsRole: return p.connections;
    case SeedsRole: return p.seeds;
    case EngineRole: return t.engine;
    case QueueRole: return t.spec.queue;
    case SeriesRole: return seriesKey(displayNameOf(t));
    case ErrorRole: return t.error.message;
    case SegmentsLevelsRole: return levelsOf(p.map);
    case MapPartsRole: return mapParts(p.map);
    case FilesRole: return filesOf(t);
    case SegmentsRole: return segmentsOf(t);
    case CategoryRole: return categoryOf(t);
    case SourceRole: return t.spec.source;
    case SaveDirRole: return t.spec.saveDir;
    case MirrorsRole: return t.spec.mirrors;
    case TrackersRole: return trackersOf(t.spec.source);
    case CreatedRole: return t.createdAt;
    case StageRole: return p.stage;
    case StateLabelRole: return stateLabel(t);
    case FileCountRole: return fileCountOf(t);
    case TransferringRole: return isTransferring(t.state);
    case TotalExactRole: return totalExactOf(t);
    case WaitReasonRole: return waitReasonOf(t, {}, 0, QDateTime::currentDateTime());   // model: waitReason()
    case FinishedAtRole: return t.finishedAt;
    case SourceHostRole: return sourceHostOf(t.spec.source);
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
            {StageRole, "stage"},
            {StateLabelRole, "stateLabel"}, {FileCountRole, "fileCount"}, {TransferringRole, "transferring"},
            {TotalExactRole, "totalExact"}, {WaitReasonRole, "waitReason"}, {FinishedAtRole, "finishedAt"},
            {SourceHostRole, "sourceHost"}};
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
        out.insert(QString::fromLatin1(it.value()), data(index(row), it.key()));
    return out;
}

QStringList TaskListModel::statesOf(const QVariantList &ids) const
{
    QStringList out;
    out.reserve(ids.size());
    for (const auto &v : ids) {
        const int row = rowOf(TaskId{v.toULongLong()});
        out.append(row < 0 ? QString() : stateKey(rows_.at(row).state));
    }
    return out;
}

QString TaskListModel::waitReason(const TaskSnapshot &t) const
{
    if (t.state != TaskState::Queued || !tasks_)
        return {};
    return waitReasonOf(t, tasks_->queues(), slotsTaken_.value(t.spec.queue), QDateTime::currentDateTime());
}

void TaskListModel::refreshWaitReasons()
{
    touchQueued({});
}

void TaskListModel::touchQueued(const QString &queue)
{
    if (queue.isEmpty())
        touchAll_ = true;
    else
        touchQueues_.insert(queue);
    if (touchPending_)
        return;
    touchPending_ = true;
    QTimer::singleShot(0, this, &TaskListModel::flushQueued);
}

void TaskListModel::flushQueued()
{
    const bool all = touchAll_;
    const QSet<QString> queues = std::exchange(touchQueues_, {});
    touchAll_ = touchPending_ = false;
    for (int r = 0; r < rows_.size(); ++r)
        if (rows_.at(r).state == TaskState::Queued && (all || queues.contains(rows_.at(r).spec.queue)))
            emit dataChanged(index(r), index(r), {WaitReasonRole});
}

void TaskListModel::bumpStateRev()
{
    ++stateRev_;
    emit stateRevChanged();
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
    lists_ = QList<ListRoles>(rows_.size());
    cats_.clear();
    for (const auto &t : std::as_const(rows_))
        cats_.append(categoryOf(t));
    endResetModel();
    recount();
    bumpStateRev();
}

void TaskListModel::onAdded(TaskId id)
{
    const auto snap = tasks_->task(id);
    if (!snap || rowOf(id) >= 0)
        return;
    beginInsertRows({}, int(rows_.size()), int(rows_.size()));
    rows_.append(*snap);
    lists_.append(ListRoles{});
    cats_.append(categoryOf(*snap));
    endInsertRows();
    recount();
    bumpStateRev();
    touchQueued(snap->spec.queue);
}

void TaskListModel::onChanged(TaskId id)
{
    const int row = rowOf(id);
    const auto snap = tasks_->task(id);
    if (row < 0 || !snap)
        return onAdded(id);
    const bool stateMoved = rows_.at(row).state != snap->state;
    const QString oldQueue = rows_.at(row).spec.queue;
    const bool queueMoved = oldQueue != snap->spec.queue;
    const bool nameMoved = !sameNameInputs(rows_.at(row), *snap);
    const QString category = nameMoved ? categoryOf(*snap) : cats_.at(row);
    const bool countsMove = stateMoved || queueMoved || category != cats_.at(row);
    QList<int> roles = changedRoles(rows_.at(row), *snap);
    rows_[row] = *snap;
    cats_[row] = category;
    for (int role : roles)
        if (QVariant *slot = listSlot(row, role))
            *slot = QVariant();
    if (!roles.isEmpty()) {
        // TaskFilterModel sorts / filters on DisplayRole changes: only when something it sorts or filters by moved,
        // so a progress tick under the time sort is a plain dataChanged, never a re-sort of the row
        if (std::any_of(roles.cbegin(), roles.cend(), [this](int r) { return sortFilterRoles_.contains(r); }))
            roles.append(Qt::DisplayRole);
        emit dataChanged(index(row), index(row), roles);
    }
    emit taskUpdated(id.value);
    if (countsMove)
        recount();
    if (stateMoved)
        bumpStateRev();
    if (stateMoved || queueMoved) {   // a slot freed or taken: the queue's waiting rows say so
        touchQueued(snap->spec.queue);
        if (queueMoved)
            touchQueued(oldQueue);
    }
}

void TaskListModel::onRemoved(TaskId id)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    const QString queue = rows_.at(row).spec.queue;
    rows_.removeAt(row);
    lists_.removeAt(row);
    cats_.removeAt(row);
    endRemoveRows();
    recount();
    bumpStateRev();
    touchQueued(queue);
}

void TaskListModel::recount()
{
    QHash<QString, int> n;
    QHash<QString, int> taken;
    auto bump = [&n](const QString &k) { ++n[k]; };
    for (qsizetype i = 0; i < rows_.size(); ++i) {
        const TaskSnapshot &t = rows_.at(i);
        bump(QStringLiteral("all"));
        if (isActive(t.state))
            bump(QStringLiteral("downloading"));
        if (t.state == TaskState::Queued)
            bump(QStringLiteral("queued"));
        if (isTransferring(t.state))
            bump(QStringLiteral("transferring"));
        if (holdsQueueSlot(t.state))
            ++taken[t.spec.queue];
        if (t.state == TaskState::Selecting)
            bump(QStringLiteral("selecting"));
        if (t.state == TaskState::Completed || t.state == TaskState::Seeding)
            bump(QStringLiteral("completed"));
        if (t.state == TaskState::Paused)
            bump(QStringLiteral("paused"));
        if (t.state == TaskState::Failed)
            bump(QStringLiteral("failed"));
        bump(QStringLiteral("cat:") + cats_.at(i));
        bump(QStringLiteral("queue:") + t.spec.queue);
    }
    QVariantMap c;
    for (auto it = n.cbegin(); it != n.cend(); ++it)
        c.insert(it.key(), it.value());
    slotsTaken_ = taken;
    if (c != counts_) {
        counts_ = c;
        emit countsChanged();
    }
}

} // namespace hxidm::app
