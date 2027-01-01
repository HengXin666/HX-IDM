#include "PluginListModel.h"

#include "AppSettings.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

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
        else if (p.value(QStringLiteral("format")).toString() == QLatin1String("password")
                 || p.value(QStringLiteral("secret")).toBool())
            type = QStringLiteral("secret");
        else if (t == QLatin1String("array") || t == QLatin1String("object"))
            type = QStringLiteral("json");
        const QVariant fallback = p.value(QStringLiteral("default")).toVariant();
        QVariant v = stored(key);
        if (!v.isValid())
            v = fallback;
        if (type == QLatin1String("json")) {   // the form edits text; the plugin gets the structure
            if (v.typeId() == QMetaType::QString) {   // older builds stored the text itself
                const QJsonDocument doc = QJsonDocument::fromJson(v.toString().toUtf8());
                v = doc.isNull() ? QVariant() : doc.toVariant();
            }
            const QJsonDocument doc = QJsonDocument::fromVariant(v);
            const QByteArray compact = doc.isNull() ? QByteArray() : doc.toJson(QJsonDocument::Compact);
            // one short line stays one line; a real list of rules gets one item per line
            v = QString::fromUtf8(compact.size() <= 60 ? compact : doc.toJson(QJsonDocument::Indented)).trimmed();
            if (v.toString().isEmpty() || v.toString() == QLatin1String("null"))
                v = t == QLatin1String("array") ? QStringLiteral("[]") : QStringLiteral("{}");
        }
        out.append(QVariantMap{{QStringLiteral("key"), key},
                               {QStringLiteral("title"), p.value(QStringLiteral("title")).toString(key)},
                               {QStringLiteral("hint"), p.value(QStringLiteral("description")).toString()},
                               {QStringLiteral("type"), type},
                               {QStringLiteral("value"), v},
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
    case EnabledRole: {   // ini files hand back "true" / "false" strings
        const QVariant v = settings_->value(base + QStringLiteral("enabled"), true);
        return v.typeId() == QMetaType::QString ? v.toString() != QLatin1String("false") && v.toString() != QLatin1String("0")
                                                : v.toBool();
    }
    case KindRole:
    case MatchesRole: {   // a single string is a one-item list
        const QString key = role == KindRole ? QStringLiteral("kind") : QStringLiteral("matches");
        const QVariantMap manifest = manifestOf(index.row());
        if (role == MatchesRole && !manifest.contains(key))
            return {};   // unknown, not "every link" (that is an empty list)
        const QVariant k = manifest.value(key);
        if (k.typeId() == QMetaType::QString)
            return k.toString().isEmpty() ? QVariantList{} : QVariantList{k};
        return k.toList();
    }
    case IconRole: return manifestOf(index.row()).value(QStringLiteral("icon")).toString();
    case ErrorRole: return details_.value(p.id).value(QStringLiteral("error")).toString();
    case RuntimeRole: return details_.value(p.id).value(QStringLiteral("runtime")).toString();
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
            {DescriptionRole, "description"}, {EnabledRole, "enabled"}, {FieldsRole, "fields"},
            {KindRole, "kind"}, {MatchesRole, "matches"}, {IconRole, "icon"}, {ErrorRole, "error"},
            {RuntimeRole, "runtime"}};
}

void PluginListModel::setDetails(const QString &id, const QVariantMap &details)
{
    details_.insert(id, details);
    manifests_.insert(id, readManifest(details.value(QStringLiteral("path")).toString()));
    for (int r = 0; r < plugins_.size(); ++r)
        if (plugins_.at(r).id == id)
            emit dataChanged(index(r), index(r));
}

QVariantMap PluginListModel::readManifest(const QString &dir)
{
    if (dir.isEmpty())
        return {};
    QFile f(QDir(dir).filePath(QStringLiteral("manifest.json")));
    if (!f.open(QIODevice::ReadOnly) || f.size() > kManifestMax)
        return {};
    return QJsonDocument::fromJson(f.read(kManifestMax)).object().toVariantMap();
}

QVariantMap PluginListModel::manifestOf(int row) const
{
    return manifests_.value(plugins_.at(row).id);
}

bool PluginListModel::reload(int row)
{
    if (row < 0 || row >= plugins_.size() || !onReload)
        return false;
    return onReload(plugins_.at(row).id);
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
        QJsonValue v = QJsonValue::fromVariant(m.value(QStringLiteral("value")));
        if (m.value(QStringLiteral("type")) == QLatin1String("json")) {   // the plugin gets the structure
            const QJsonDocument doc = QJsonDocument::fromJson(v.toString().toUtf8());
            v = doc.isArray() ? QJsonValue(doc.array()) : doc.isObject() ? QJsonValue(doc.object()) : QJsonValue();
        }
        out.insert(m.value(QStringLiteral("key")).toString(), v);
    }
    return out;
}

void PluginListModel::setField(int row, const QString &key, const QVariant &value)
{
    if (row < 0 || row >= plugins_.size())
        return;
    QVariant stored = value;
    for (const auto &f : data(index(row), FieldsRole).toList()) {   // json text goes back to its structure
        const auto m = f.toMap();
        if (m.value(QStringLiteral("key")).toString() != key || m.value(QStringLiteral("type")) != QLatin1String("json"))
            continue;
        const int id = value.typeId();
        if (id == QMetaType::QVariantList || id == QMetaType::QVariantMap || id == QMetaType::QStringList)
            break;   // already the structure (a form that parsed it itself)
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(value.toString().toUtf8(), &err);
        if (err.error != QJsonParseError::NoError || doc.isNull())
            return;   // not JSON yet: keep the last good value
        stored = doc.isArray() ? QVariant(doc.array().toVariantList()) : QVariant(doc.object().toVariantMap());
    }
    settings_->setValue(QStringLiteral("plugins/") + plugins_.at(row).id + QStringLiteral("/values/") + key, stored);
    emit dataChanged(index(row), index(row), {FieldsRole});
    if (onConfigured)
        onConfigured(plugins_.at(row).id, settingsOf(row));
}

} // namespace hxidm::app
