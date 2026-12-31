#include "PluginListModel.h"

#include "AppSettings.h"

#include <QJsonArray>

namespace hxidm::app {

PluginListModel::PluginListModel(AppSettings *settings, QObject *parent)
    : QAbstractListModel(parent), settings_(settings) {}

void PluginListModel::setPlugins(const QList<PluginInfo> &plugins)
{
    beginResetModel();
    plugins_ = plugins;
    endResetModel();
    emit countChanged();
}

int PluginListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariantList PluginListModel::fieldsOf(const QJsonObject &schema,
                                       const std::function<QVariant(const QString &)> &stored)
{
    QVariantList out;
    const QJsonObject props = schema.value(QStringLiteral("properties")).toObject();
    const QJsonArray order = schema.value(QStringLiteral("order")).toArray();
    QStringList keys;
    for (const auto &k : order)
        keys.append(k.toString());
    for (const auto &k : props.keys())
        if (!keys.contains(k))
            keys.append(k);
    for (const QString &key : keys) {
        const QJsonObject p = props.value(key).toObject();
        const QString t = p.value(QStringLiteral("type")).toString();
        QString type = QStringLiteral("text");
        if (p.contains(QStringLiteral("enum")))
            type = QStringLiteral("choice");
        else if (t == QLatin1String("boolean"))
            type = QStringLiteral("bool");
        else if (t == QLatin1String("integer") || t == QLatin1String("number"))
            type = QStringLiteral("number");
        else if (p.value(QStringLiteral("format")).toString() == QLatin1String("password"))
            type = QStringLiteral("secret");
        const QVariant fallback = p.value(QStringLiteral("default")).toVariant();
        const QVariant v = stored(key);
        out.append(QVariantMap{{QStringLiteral("key"), key},
                               {QStringLiteral("title"), p.value(QStringLiteral("title")).toString(key)},
                               {QStringLiteral("hint"), p.value(QStringLiteral("description")).toString()},
                               {QStringLiteral("type"), type},
                               {QStringLiteral("value"), v.isValid() ? v : fallback},
                               {QStringLiteral("options"), p.value(QStringLiteral("enum")).toArray().toVariantList()}});
    }
    return out;
}

QVariant PluginListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= plugins_.size())
        return {};
    const PluginInfo &p = plugins_.at(index.row());
    const QString base = QStringLiteral("plugins/") + p.id + QLatin1Char('/');
    switch (role) {
    case IdRole: return p.id;
    case NameRole: return p.name;
    case VersionRole: return p.version;
    case DescriptionRole: return p.description;
    case EnabledRole: return settings_->value(base + QStringLiteral("enabled"), true);
    case FieldsRole:
        return fieldsOf(p.settingsSchema, [&](const QString &key) {
            return settings_->value(base + QStringLiteral("values/") + key, QVariant());
        });
    }
    return {};
}

QHash<int, QByteArray> PluginListModel::roleNames() const
{
    return {{IdRole, "pluginId"}, {NameRole, "name"}, {VersionRole, "version"},
            {DescriptionRole, "description"}, {EnabledRole, "enabled"}, {FieldsRole, "fields"}};
}

void PluginListModel::setEnabled(int row, bool enabled)
{
    if (row < 0 || row >= plugins_.size())
        return;
    settings_->setValue(QStringLiteral("plugins/") + plugins_.at(row).id + QStringLiteral("/enabled"), enabled);
    emit dataChanged(index(row), index(row), {EnabledRole});
    if (onEnabledChanged)
        onEnabledChanged(plugins_.at(row).id, enabled);
}

QJsonObject PluginListModel::settingsOf(int row) const
{
    QJsonObject out;
    for (const auto &f : data(index(row), FieldsRole).toList()) {
        const auto m = f.toMap();
        out.insert(m.value(QStringLiteral("key")).toString(), QJsonValue::fromVariant(m.value(QStringLiteral("value"))));
    }
    return out;
}

void PluginListModel::setField(int row, const QString &key, const QVariant &value)
{
    if (row < 0 || row >= plugins_.size())
        return;
    settings_->setValue(QStringLiteral("plugins/") + plugins_.at(row).id + QStringLiteral("/values/") + key, value);
    emit dataChanged(index(row), index(row), {FieldsRole});
    if (onConfigured)
        onConfigured(plugins_.at(row).id, settingsOf(row));
}

} // namespace hxidm::app
