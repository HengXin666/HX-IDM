// PluginListModel: installed plugins for the 插件 page, with an enable switch and a settings form generated
// from each plugin's settingsSchema. Enabled flags and values persist in AppSettings under plugins/<id>/.
//   roles: pluginId, name, version, description, enabled, fields ([{ key, title, hint, type, value, options }]),
//          kind (["resolver", ...]), matches (URL regexes), icon (Lucide name or image URL), error, runtime (js|cpp)
//   type: text | secret (format password or "secret": true) | number | bool | choice (an "enum") | json (array /
//         object; value is always JSON text (indented when long); setField takes that text, or a list / map, and stores the
//         structure; text that does not parse is ignored)
// kind / matches (lists; matches is undefined when the manifest does not say, [] = every link) / icon come from
// <path>/manifest.json, read once per setDetails (at most
// kManifestMax bytes); runtime / path / error from setDetails (the host's record).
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
    enum Role {
        IdRole = Qt::UserRole + 1, NameRole, VersionRole, DescriptionRole, EnabledRole, FieldsRole, KindRole,
        MatchesRole, IconRole, ErrorRole, RuntimeRole,
    };

    PluginListModel(AppSettings *settings, QObject *parent = nullptr);
    void setPlugins(const QList<PluginInfo> &plugins);

    std::function<void(const QString &id, bool enabled)> onEnabledChanged;
    std::function<void(const QString &id, const QJsonObject &settings)> onConfigured;
    std::function<bool(const QString &id)> onReload;
    // What the host knows beyond PluginInfo: { runtime: "js"|"cpp", path, error }. Kept across setPlugins.
    void setDetails(const QString &id, const QVariantMap &details);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(plugins_.size()); }

    Q_INVOKABLE void setEnabled(int row, bool enabled);
    Q_INVOKABLE void setField(int row, const QString &key, const QVariant &value);
    Q_INVOKABLE bool reload(int row);
    Q_INVOKABLE bool canReload() const { return bool(onReload); }   // the host can reload plugins

    static constexpr qint64 kManifestMax = 256 * 1024;   // a bigger manifest.json is not read
    static QVariantList fieldsOf(const QJsonObject &schema, const std::function<QVariant(const QString &)> &stored);

signals:
    void countChanged();

private:
    QJsonObject settingsOf(int row) const;
    QVariantMap manifestOf(int row) const;
    static QVariantMap readManifest(const QString &dir);
    AppSettings *settings_;
    QHash<QString, QVariantMap> details_;
    QHash<QString, QVariantMap> manifests_;   // per id, parsed in setDetails
    QList<PluginInfo> plugins_;
};

} // namespace hxidm::app
