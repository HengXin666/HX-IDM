#include "TaskFilterModel.h"

#include "TaskListModel.h"

namespace hxidm::app {

TaskFilterModel::TaskFilterModel(QObject *parent) : QSortFilterProxyModel(parent)
{
    setDynamicSortFilter(true);
    for (auto sig : {&QSortFilterProxyModel::rowsInserted, &QSortFilterProxyModel::rowsRemoved})
        connect(this, sig, this, &TaskFilterModel::countChanged);
    connect(this, &QSortFilterProxyModel::modelReset, this, &TaskFilterModel::countChanged);
    connect(this, &QSortFilterProxyModel::layoutChanged, this, &TaskFilterModel::countChanged);
    sort(0);
}

void TaskFilterModel::setSourceModel(QAbstractItemModel *model)
{
    QSortFilterProxyModel::setSourceModel(model);
    tellSortFilterRoles();
}

void TaskFilterModel::tellSortFilterRoles()
{
    auto *list = qobject_cast<TaskListModel *>(sourceModel());
    if (!list)
        return;
    using R = TaskListModel;
    QList<int> roles{R::StateRole, R::CategoryRole, R::QueueRole, R::NameRole, R::SourceRole};   // filterAcceptsRow
    if (group_)
        roles.append(R::SeriesRole);
    roles.append(sortKey_ == QLatin1String("size")       ? R::TotalRole
                 : sortKey_ == QLatin1String("progress") ? R::ProgressRole
                 : sortKey_ == QLatin1String("name")     ? R::NameRole
                                                         : R::CreatedRole);
    list->setSortFilterRoles(roles);
}

void TaskFilterModel::setFilter(const QString &f)
{
    if (f == filter_)
        return;
    filter_ = f;
    invalidateRowsFilter();
    emit filterChanged();
}

void TaskFilterModel::setSearch(const QString &s)
{
    if (s == search_)
        return;
    search_ = s;
    invalidateRowsFilter();
    emit searchChanged();
}

void TaskFilterModel::setGroupBySeries(bool on)
{
    if (on == group_)
        return;
    group_ = on;
    tellSortFilterRoles();
    invalidate();
    emit groupBySeriesChanged();
}

void TaskFilterModel::setSortKey(const QString &key)
{
    static const QStringList keys = {QStringLiteral("time"), QStringLiteral("name"), QStringLiteral("size"),
                                     QStringLiteral("progress")};
    const QString k = keys.contains(key) ? key : QStringLiteral("time");
    if (k == sortKey_)
        return;
    sortKey_ = k;
    tellSortFilterRoles();
    invalidate();
    emit sortKeyChanged();
}

void TaskFilterModel::setSortDescending(bool on)
{
    if (on == descending_)
        return;
    descending_ = on;
    invalidate();
    emit sortDescendingChanged();
}

bool TaskFilterModel::matches(const QString &filter, const QString &state, const QString &category,
                              const QString &queue)
{
    if (filter.isEmpty() || filter == QLatin1String("all"))
        return true;
    if (filter == QLatin1String("downloading"))
        return state == QLatin1String("downloading") || state == QLatin1String("resolving")
            || state == QLatin1String("verifying") || state == QLatin1String("queued");
    if (filter == QLatin1String("queued"))
        return state == QLatin1String("queued");
    if (filter == QLatin1String("transferring"))
        return state == QLatin1String("downloading") || state == QLatin1String("seeding");
    if (filter == QLatin1String("selecting"))
        return state == QLatin1String("selecting");
    if (filter == QLatin1String("completed"))
        return state == QLatin1String("completed") || state == QLatin1String("seeding");
    if (filter == QLatin1String("paused"))
        return state == QLatin1String("paused");
    if (filter == QLatin1String("failed"))
        return state == QLatin1String("failed");
    if (filter.startsWith(QLatin1String("cat:")))
        return category == filter.mid(4);
    if (filter.startsWith(QLatin1String("queue:")))
        return queue == filter.mid(6);
    return true;
}

bool TaskFilterModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    const QModelIndex i = sourceModel()->index(sourceRow, 0, sourceParent);
    auto s = [&](int role) { return i.data(role).toString(); };
    if (!matches(filter_, s(TaskListModel::StateRole), s(TaskListModel::CategoryRole), s(TaskListModel::QueueRole)))
        return false;
    if (search_.isEmpty())
        return true;
    return s(TaskListModel::NameRole).contains(search_, Qt::CaseInsensitive)
        || s(TaskListModel::SourceRole).contains(search_, Qt::CaseInsensitive);
}

bool TaskFilterModel::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    if (group_) {
        const QString a = left.data(TaskListModel::SeriesRole).toString();
        const QString b = right.data(TaskListModel::SeriesRole).toString();
        if (a != b) {
            if (a.isEmpty() != b.isEmpty())
                return b.isEmpty();      // series first, loose tasks after
            return a.localeAwareCompare(b) < 0;
        }
    }
    int c = 0;
    if (sortKey_ == QLatin1String("name")) {
        c = left.data(TaskListModel::NameRole).toString().localeAwareCompare(
            right.data(TaskListModel::NameRole).toString());
    } else if (sortKey_ != QLatin1String("time")) {
        const int role = sortKey_ == QLatin1String("size") ? TaskListModel::TotalRole : TaskListModel::ProgressRole;
        const double a = left.data(role).toDouble(), b = right.data(role).toDouble();
        c = a < b ? -1 : a > b ? 1 : 0;
    } else {
        const QDateTime a = left.data(TaskListModel::CreatedRole).toDateTime();
        const QDateTime b = right.data(TaskListModel::CreatedRole).toDateTime();
        c = a < b ? -1 : a > b ? 1 : 0;
    }
    if (c == 0)
        c = left.row() < right.row() ? -1 : left.row() > right.row() ? 1 : 0;   // arrival order
    return descending_ ? c > 0 : c < 0;
}

qulonglong TaskFilterModel::idAt(int row) const
{
    return index(row, 0).data(TaskListModel::IdRole).toULongLong();
}

int TaskFilterModel::rowOfId(qulonglong id) const
{
    for (int r = 0; r < rowCount(); ++r)
        if (idAt(r) == id)
            return r;
    return -1;
}

QVariantList TaskFilterModel::idsOfRows(const QVariantList &rows) const
{
    QVariantList out;
    for (const auto &r : rows)
        if (const qulonglong id = idAt(r.toInt()))
            out.append(id);
    return out;
}

QVariantList TaskFilterModel::allIds() const
{
    QVariantList out;
    for (int r = 0; r < rowCount(); ++r)
        out.append(idAt(r));
    return out;
}

} // namespace hxidm::app
