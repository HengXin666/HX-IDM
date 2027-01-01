// TaskListModel: one row per task, built from TaskManager snapshots and kept current from its signals.
//   TaskListModel model(&taskManager);    // QML: roles id, name, state, progress, downSpeed, ... (roleNames())
// counts: { all, downloading, completed, paused, "cat:video", "queue:default", ... } for the sidebar.
#pragma once

#include <hxidm/services.h>

#include <QAbstractListModel>
#include <QPointer>

namespace hxidm::app {

class TaskListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QVariantMap counts READ counts NOTIFY countsChanged)
public:
    enum Role {
        IdRole = Qt::UserRole + 1, NameRole, StateRole, TotalRole, DoneRole, ProgressRole, DownSpeedRole,
        UpSpeedRole, EtaRole, ConnectionsRole, SeedsRole, EngineRole, QueueRole, SeriesRole, ErrorRole,
        SegmentsLevelsRole, MapPartsRole, FilesRole, SegmentsRole, CategoryRole, SourceRole, SaveDirRole,
        MirrorsRole, TrackersRole, CreatedRole, StageRole,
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
    QVariantMap counts() const { return counts_; }

    static QVariant roleValue(const TaskSnapshot &t, int role);

signals:
    void countsChanged();
    void taskUpdated(qulonglong id);

private:
    void reload();
    void onAdded(TaskId id);
    void onChanged(TaskId id);
    void onRemoved(TaskId id);
    void recount();

    QPointer<TaskManager> tasks_;
    QList<TaskSnapshot> rows_;
    QVariantMap counts_;
};

} // namespace hxidm::app
