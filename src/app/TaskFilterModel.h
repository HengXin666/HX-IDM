// TaskFilterModel: the task list as the sidebar and toolbar shape it.
//   filter: all | downloading | completed | paused | queue:<name> | cat:<category>
//   search: case-insensitive match on name or source;  groupBySeries: rows of one series sit together
//   (sorted by series title, then name), so a ListView can use section.property "series".
#pragma once

#include <QSortFilterProxyModel>

namespace hxidm::app {

class TaskFilterModel : public QSortFilterProxyModel {
    Q_OBJECT
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY searchChanged)
    Q_PROPERTY(bool groupBySeries READ groupBySeries WRITE setGroupBySeries NOTIFY groupBySeriesChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    explicit TaskFilterModel(QObject *parent = nullptr);

    QString filter() const { return filter_; }
    void setFilter(const QString &f);
    QString search() const { return search_; }
    void setSearch(const QString &s);
    bool groupBySeries() const { return group_; }
    void setGroupBySeries(bool on);
    int count() const { return rowCount(); }

    Q_INVOKABLE qulonglong idAt(int row) const;
    Q_INVOKABLE int rowOfId(qulonglong id) const;
    Q_INVOKABLE QVariantList idsOfRows(const QVariantList &rows) const;
    Q_INVOKABLE QVariantList allIds() const;

    static bool matches(const QString &filter, const QString &state, const QString &category, const QString &queue);

signals:
    void filterChanged();
    void searchChanged();
    void groupBySeriesChanged();
    void countChanged();

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    QString filter_ = QStringLiteral("all");
    QString search_;
    bool group_ = false;
};

} // namespace hxidm::app
