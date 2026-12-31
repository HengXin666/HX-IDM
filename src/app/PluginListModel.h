// PluginListModel: installed plugins for the 插件 page, with an enable switch and a settings form generated
// from each plugin's settingsSchema. Enabled flags and values persist in AppSettings under plugins/<id>/.
//   roles: pluginId, name, version, description, enabled, fields ([{ key, title, hint, type, value, options }])
//   type: text | secret | number | bool | choice (an "enum" in the schema)
// The host (wiring) is told through onEnabledChanged / onConfigured; the list itself never loads plugins.
#pragma once

#include <hxidm/plugin.h>

#include <QAbstractListModel>
#include <functional>

namespace hxidm::app {

class AppSettings;

class PluginListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Role { IdRole = Qt::UserRole + 1, NameRole, VersionRole, DescriptionRole, EnabledRole, FieldsRole };

    PluginListModel(AppSettings *settings, QObject *parent = nullptr);
    void setPlugins(const QList<PluginInfo> &plugins);

    std::function<void(const QString &id, bool enabled)> onEnabledChanged;
    std::function<void(const QString &id, const QJsonObject &settings)> onConfigured;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(plugins_.size()); }

    Q_INVOKABLE void setEnabled(int row, bool enabled);
    Q_INVOKABLE void setField(int row, const QString &key, const QVariant &value);

    static QVariantList fieldsOf(const QJsonObject &schema, const std::function<QVariant(const QString &)> &stored);

signals:
    void countChanged();

private:
    QJsonObject settingsOf(int row) const;
    AppSettings *settings_;
    QList<PluginInfo> plugins_;
};

} // namespace hxidm::app
