// TaskListModel: one row per task, built from TaskManager snapshots and kept current from its signals.
//   TaskListModel model(&taskManager);    // QML: roles id, name, state, progress, downSpeed, ... (roleNames())
//   stateLabel: the badge text (等待选择文件, 出错: <原因>, ...); fileCount: files of a multi-file task, else 0;
//   transferring: bytes may be moving (no fake progress while resolving / selecting / queued);
//   totalExact: false while total is an estimate (HLS/DASH extrapolation, files of unknown size).
//   files[]: { index, path, size, done (live), wanted, priority, progress, state: done|downloading|pending|skipped }
//   segments[]: { file (row in files, -1 for one file), begin, end (inside that file), taskBegin, taskEnd, done,
//                 worker, state, speed, progress }; core lays wanted files end to end in index order.
//   waitReason: why a queued task waits (等待计划 02:00 开始, 等待空位（3/3）, 即将开始), empty otherwise;
//   finishedAt: when it completed (invalid date until then); sourceHost: releases.ubuntu.com, empty for magnet.
// counts: { all, downloading, queued, transferring, selecting, completed, paused, failed, "cat:video",
// "queue:default", ... } for the sidebar. downloading = in progress incl. queued (not selecting); queued = waiting
// for a slot / schedule; transferring = Downloading + Seeding (the same number as app.activeCount).
// Progress ticks (4 Hz per running task) emit dataChanged with only the roles whose value changed (plus
// Qt::DisplayRole, the proxy's sort / filter trigger). The list roles (files, segments, segmentsLevels, mapParts)
// are built once per change and handed out as the same shared QVariantList: QML reads the whole role again on every
// element access (files[i]), which made a multi-file row O(segments²) per tick (#26).
// category is cached per row and computed again only when the name or the file layout moves; recount (the sidebar)
// reads the cache, and the queued rows' waitReason notices are sent once per event-loop turn, so a burst of added
// tasks costs O(n) instead of O(n²).
// statesOf(ids) → state keys in id order ("" for a gone id); stateRev bumps when a task's state changes or a task is
// added / removed, never for progress, so bindings over a selection re-run only then.
#pragma once

#include <hxidm/services.h>

#include <QAbstractListModel>
#include <QPointer>
#include <QSet>

namespace hxidm::app {

class TaskListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QVariantMap counts READ counts NOTIFY countsChanged)
    Q_PROPERTY(int stateRev READ stateRev NOTIFY stateRevChanged)
public:
    enum Role {
        IdRole = Qt::UserRole + 1, NameRole, StateRole, TotalRole, DoneRole, ProgressRole, DownSpeedRole,
        UpSpeedRole, EtaRole, ConnectionsRole, SeedsRole, EngineRole, QueueRole, SeriesRole, ErrorRole,
        SegmentsLevelsRole, MapPartsRole, FilesRole, SegmentsRole, CategoryRole, SourceRole, SaveDirRole,
        MirrorsRole, TrackersRole, CreatedRole, StageRole, StateLabelRole, FileCountRole, TransferringRole, TotalExactRole,
        WaitReasonRole, FinishedAtRole, SourceHostRole,
    };
    Q_ENUM(Role)

    explicit TaskListModel(TaskManager *tasks, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    const TaskSnapshot *snapshotAt(int row) const;
    int rowOf(TaskId id) const;
    Q_INVOKABLE QVariantMap get(qulonglong id) const;     // every role by name, for the details pane
    Q_INVOKABLE qulonglong idOfName(const QString &name) const;   // first task with this display name, 0 if none
    Q_INVOKABLE QStringList statesOf(const QVariantList &ids) const;
    QVariantMap counts() const { return counts_; }
    int stateRev() const { return stateRev_; }
    // The roles TaskFilterModel sorts and filters by: a change to one of them carries Qt::DisplayRole (its trigger).
    void setSortFilterRoles(QList<int> roles) { sortFilterRoles_ = std::move(roles); }
    // Queue limits / schedules changed: queued rows get their waitReason again.
    void refreshWaitReasons();
    QString waitReason(const TaskSnapshot &t) const;

    static QVariant roleValue(const TaskSnapshot &t, int role);
    // Roles whose value differs between two snapshots of one task (WaitReasonRole when queue / state moved).
    static QList<int> changedRoles(const TaskSnapshot &a, const TaskSnapshot &b);

signals:
    void countsChanged();
    void stateRevChanged();
    void taskUpdated(qulonglong id);

private:
    void reload();
    void onAdded(TaskId id);
    void onChanged(TaskId id);
    void onRemoved(TaskId id);
    void recount();
    void bumpStateRev();
    void touchQueued(const QString &queue);   // waitReason of that queue's queued rows (all queues when empty), batched
    void flushQueued();

    // the list roles of one row, built on first read after a change
    struct ListRoles {
        QVariant files, segments, levels, parts;
    };
    QVariant *listSlot(int row, int role) const;

    QPointer<TaskManager> tasks_;
    QList<TaskSnapshot> rows_;
    mutable QList<ListRoles> lists_;   // parallel to rows_
    QStringList cats_;                 // parallel to rows_: categoryOf(row)
    QSet<QString> touchQueues_;        // queues whose queued rows get a waitReason notice on the next turn
    bool touchAll_ = false;
    bool touchPending_ = false;
    QList<int> sortFilterRoles_{StateRole, CategoryRole, QueueRole, NameRole, SourceRole, SeriesRole, CreatedRole,
                                TotalRole, ProgressRole};
    QVariantMap counts_;
    QHash<QString, int> slotsTaken_;   // per queue: tasks holding a slot
    int stateRev_ = 0;
};

} // namespace hxidm::app
