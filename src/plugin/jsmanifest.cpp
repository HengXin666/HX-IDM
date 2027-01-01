#include "plugin/jsmanifest.h"

#include "plugin/upstreamjson.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>

namespace hxidm::plugin {

namespace {

QStringList stringOrArray(const QJsonValue &v)
{
    if (v.isString())
        return {v.toString()};
    QStringList out;
    for (const QJsonValue &e : v.toArray())
        out << e.toString();
    return out;
}

std::optional<JsKind> kindFromString(const QString &s)
{
    if (s == QLatin1String("resolver"))
        return JsKind::Resolver;
    if (s == QLatin1String("accelerator"))
        return JsKind::Accelerator;
    if (s == QLatin1String("hook"))
        return JsKind::Hook;
    return std::nullopt;
}

} // namespace

bool JsManifest::matchesUrl(const QString &url) const
{
    if (matches.isEmpty())
        return true;
    for (const QRegularExpression &re : matches) {
        if (re.match(url).hasMatch())
            return true;
    }
    return false;
}

std::variant<JsManifest, QString> parseJsManifest(const QString &pluginDir)
{
    const QDir dir(pluginDir);
    QFile file(dir.filePath(QStringLiteral("manifest.json")));
    if (!file.open(QIODevice::ReadOnly))
        return QStringLiteral("cannot read manifest.json");
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!doc.isObject())
        return QStringLiteral("manifest.json: %1").arg(parseError.errorString());
    const QJsonObject o = doc.object();

    JsManifest m;
    m.dir = dir.absolutePath();
    m.info.id = o.value(QLatin1String("id")).toString().trimmed();
    m.info.name = o.value(QLatin1String("name")).toString(m.info.id);
    m.info.version = o.value(QLatin1String("version")).toString();
    m.info.description = o.value(QLatin1String("description")).toString();
    m.info.settingsSchema = o.value(QLatin1String("settings")).toObject();
    m.priority = o.value(QLatin1String("priority")).toInt(0);
    if (m.info.id.isEmpty())
        return QStringLiteral("manifest.json: missing id");

    for (const QString &k : stringOrArray(o.value(QLatin1String("kind")))) {
        const auto kind = kindFromString(k);
        if (!kind)
            return QStringLiteral("manifest.json: unknown kind \"%1\"").arg(k);
        m.kinds |= unsigned(*kind);
    }
    if (m.kinds == 0)
        return QStringLiteral("manifest.json: kind must list resolver, accelerator or hook");

    for (const QString &pattern : stringOrArray(o.value(QLatin1String("matches")))) {
        QRegularExpression re(pattern);
        if (!re.isValid())
            return QStringLiteral("manifest.json: bad match regex \"%1\": %2").arg(pattern, re.errorString());
        m.matches << re;
    }

    auto upstreams = parseUpstreams(o.value(QLatin1String("upstreams")));
    if (auto *error = std::get_if<QString>(&upstreams))
        return QStringLiteral("manifest.json: %1").arg(*error);
    m.upstreams = std::get<QList<Upstream>>(std::move(upstreams));

    const QString main = o.value(QLatin1String("main")).toString(QStringLiteral("main.js"));
    m.mainScript = QFileInfo(dir.filePath(main)).absoluteFilePath();
    if (!m.mainScript.startsWith(m.dir + QLatin1Char('/')) || !QFileInfo::exists(m.mainScript))
        return QStringLiteral("missing script %1").arg(main);
    return m;
}

} // namespace hxidm::plugin
