#include "plugin/jsconvert.h"

#include <QJsonArray>

namespace hxidm::plugin {

namespace {

QStringList stringList(const QJsonValue &v)
{
    QStringList out;
    for (const QJsonValue &e : v.toArray()) {
        if (e.isString() && !e.toString().isEmpty())
            out << e.toString();
    }
    return out;
}

QString eventKindName(TaskEvent::Kind k)
{
    switch (k) {
    case TaskEvent::Kind::Added: return QStringLiteral("added");
    case TaskEvent::Kind::Started: return QStringLiteral("started");
    case TaskEvent::Kind::Paused: return QStringLiteral("paused");
    case TaskEvent::Kind::Completed: return QStringLiteral("completed");
    case TaskEvent::Kind::Failed: return QStringLiteral("failed");
    case TaskEvent::Kind::Removed: return QStringLiteral("removed");
    }
    return {};
}

std::optional<ResolvedItem> itemFrom(const QJsonValue &v)
{
    const QJsonObject o = v.toObject();
    ResolvedItem item;
    item.url = o.value(QLatin1String("url")).toString();
    if (item.url.isEmpty())
        return std::nullopt;
    item.title = o.value(QLatin1String("title")).toString();
    item.size = o.value(QLatin1String("size")).isDouble() ? qint64(o.value(QLatin1String("size")).toDouble()) : -1;
    item.headers = headersFromJson(o.value(QLatin1String("headers")));
    item.mirrors = stringList(o.value(QLatin1String("mirrors")));
    item.mime = o.value(QLatin1String("mime")).toString();
    item.extra = o.value(QLatin1String("extra")).toObject().toVariantMap();
    return item;
}

} // namespace

QJsonObject headersToJson(const QHash<QString, QString> &headers)
{
    QJsonObject o;
    for (auto it = headers.begin(); it != headers.end(); ++it)
        o.insert(it.key(), it.value());
    return o;
}

QHash<QString, QString> headersFromJson(const QJsonValue &v)
{
    QHash<QString, QString> out;
    const QJsonObject o = v.toObject();
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (it.value().isString())
            out.insert(it.key(), it.value().toString());
    }
    return out;
}

QJsonObject specToJson(const TaskSpec &spec)
{
    return {
        {QStringLiteral("source"), spec.source},
        {QStringLiteral("saveDir"), spec.saveDir},
        {QStringLiteral("fileName"), spec.fileName},
        {QStringLiteral("queue"), spec.queue},
        {QStringLiteral("engine"), spec.engine},
        {QStringLiteral("headers"), headersToJson(spec.headers)},
        {QStringLiteral("mirrors"), QJsonArray::fromStringList(spec.mirrors)},
        {QStringLiteral("options"), QJsonObject::fromVariantMap(spec.options)},
    };
}

TaskSpec specFromJson(const QJsonValue &json, TaskSpec base)
{
    const QJsonObject o = json.toObject();
    const auto str = [&](const char *key, QString &field) {
        const QJsonValue v = o.value(QLatin1String(key));
        if (v.isString())
            field = v.toString();
    };
    str("source", base.source);
    str("saveDir", base.saveDir);
    str("fileName", base.fileName);
    str("queue", base.queue);
    str("engine", base.engine);
    if (o.value(QLatin1String("headers")).isObject())
        base.headers = headersFromJson(o.value(QLatin1String("headers")));
    if (o.value(QLatin1String("mirrors")).isArray())
        base.mirrors = stringList(o.value(QLatin1String("mirrors")));
    if (o.value(QLatin1String("options")).isObject())
        base.options = o.value(QLatin1String("options")).toObject().toVariantMap();
    return base;
}

ResolveResult resolveResultFrom(const CallResult &r)
{
    ResolveResult out;
    if (!r.ok) {
        out.error = r.error.isEmpty() ? QStringLiteral("plugin failed") : r.error;
        return out;
    }
    const QJsonObject o = r.value.toObject();
    const QJsonArray items = r.value.isArray() ? r.value.toArray() : o.value(QLatin1String("items")).toArray();
    for (const QJsonValue &v : items) {
        if (auto item = itemFrom(v))
            out.items << *item;
    }
    out.error = o.value(QLatin1String("error")).toString();
    out.needsLogin = o.value(QLatin1String("needsLogin")).toBool();
    if (!r.value.isObject() && !r.value.isArray() && !r.value.isNull())
        out.error = QStringLiteral("resolve() must return {items: [...]}");
    return out;
}

QJsonObject eventToJson(const TaskEvent &e)
{
    const TaskSnapshot &t = e.task;
    return {
        {QStringLiteral("kind"), eventKindName(e.kind)},
        {QStringLiteral("task"),
         QJsonObject{
             {QStringLiteral("id"), double(t.id.value)},
             {QStringLiteral("name"), t.displayName},
             {QStringLiteral("state"), stateName(t.state)},
             {QStringLiteral("engine"), t.engine},
             {QStringLiteral("spec"), specToJson(t.spec)},
             {QStringLiteral("total"), double(t.progress.total)},
             {QStringLiteral("done"), double(t.progress.done)},
             {QStringLiteral("error"), t.error.message},
         }},
    };
}

} // namespace hxidm::plugin
