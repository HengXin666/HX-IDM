#include "restapi.h"

#include "taskjson.h"

#include <hxidm/version.h>

#include <QFile>
#include <QJsonDocument>

namespace hxidm::api {

namespace {
const QString kVersion = QStringLiteral(HXIDM_VERSION_FULL);   // cmake/HxidmVersion.cmake

bool isWrite(const QByteArray &m) { return m == "PUT" || m == "POST"; }

HttpReply methodNotAllowed() { return HttpReply::error(405, "method_not_allowed", "method not allowed"); }
HttpReply notFoundRoute() { return HttpReply::error(404, "not_found", "no such endpoint"); }

std::optional<QJsonObject> jsonBody(const HttpRequest &req)
{
    if (req.body.trimmed().isEmpty())
        return QJsonObject{};
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(req.body, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return std::nullopt;
    return doc.object();
}

HttpReply badJson() { return HttpReply::error(400, "bad_request", "body must be a JSON object"); }
} // namespace

QByteArray openApiDocument()
{
    QFile f(QStringLiteral(":/hxidm/api/openapi.json"));
    if (!f.open(QIODevice::ReadOnly))
        return QByteArray("{}");
    // info.version is this build's, not whatever the file says
    QJsonObject doc = QJsonDocument::fromJson(f.readAll()).object();
    QJsonObject info = doc.value(QStringLiteral("info")).toObject();
    info.insert(QStringLiteral("version"), kVersion);
    doc.insert(QStringLiteral("info"), info);
    return QJsonDocument(doc).toJson(QJsonDocument::Compact);
}

HttpReply RestApi::fromOutcome(const Outcome &o, int okStatus)
{
    if (const auto *e = std::get_if<ApiError>(&o))
        return HttpReply::error(e->httpStatus(), e->code(), e->message);
    return HttpReply::json(std::get<QJsonValue>(o), okStatus);
}

HttpReply RestApi::handle(const HttpRequest &req)
{
    if (req.path == QLatin1String("/ping"))
        return HttpReply::json(QJsonObject{{"ok", true}, {"name", "hx-idm"}, {"version", kVersion}});
    if (!req.path.startsWith(QLatin1String("/api/v1/")))
        return notFoundRoute();
    QStringList parts = req.path.mid(8).split(u'/', Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return notFoundRoute();
    const QString head = parts.takeFirst();
    const bool get = req.method == "GET";

    if (head == QLatin1String("openapi.json") && get)
        return {200, openApiDocument(), "application/json"};
    if (head == QLatin1String("info") && get)
        return HttpReply::json(QJsonObject{{"name", "hx-idm"}, {"version", kVersion},
                                           {"rest", true}, {"jsonrpc", "/jsonrpc"}, {"mcp", "/mcp"}});
    if (head == QLatin1String("tasks"))
        return tasks(req, parts);
    if (head == QLatin1String("selections"))
        return selections(req, parts);
    if (head == QLatin1String("queues"))
        return queues(req, parts);
    if (head == QLatin1String("stats") && get && parts.isEmpty())
        return HttpReply::json(m_service.stats());
    if (head == QLatin1String("stats") && parts == QStringList{"limit"} && isWrite(req.method)) {
        const auto body = jsonBody(req);
        if (!body)
            return badJson();
        const auto num = [&](const char *k) -> std::optional<qint64> {
            const auto v = body->value(QLatin1String(k));
            if (v.isDouble() && v.toDouble() >= 0)
                return qint64(v.toDouble());
            return v.isString() ? parseRate(v.toString()) : std::nullopt;
        };
        m_service.setGlobalLimit(num("downloadLimit"), num("uploadLimit"));
        return HttpReply::json(m_service.stats());
    }
    if (head == QLatin1String("engines") && get && parts.isEmpty())
        return HttpReply::json(m_service.engines());
    if (head == QLatin1String("plugins") && get && parts.isEmpty())
        return HttpReply::json(m_service.plugins());
    return notFoundRoute();
}

HttpReply RestApi::tasks(const HttpRequest &req, const QStringList &rest)
{
    const auto &m = req.method;
    if (rest.isEmpty()) {
        if (m == "GET") {
            const auto stateArg = req.query.queryItemValue(QStringLiteral("state"));
            if (stateArg.isEmpty())
                return HttpReply::json(m_service.listTasks());
            const auto state = parseStateName(stateArg);
            if (!state)
                return HttpReply::error(400, "bad_request", QStringLiteral("unknown state: %1").arg(stateArg));
            return HttpReply::json(m_service.listTasks(state));
        }
        if (m == "POST") {
            const auto body = jsonBody(req);
            return body ? fromOutcome(m_service.addTasks(*body), 201) : badJson();
        }
        return methodNotAllowed();
    }
    if (rest.size() == 1 && (rest[0] == QLatin1String("pause") || rest[0] == QLatin1String("continue")
                             || rest[0] == QLatin1String("resume"))) {
        if (!isWrite(m))
            return methodNotAllowed();
        return HttpReply::json(rest[0] == QLatin1String("pause") ? m_service.pauseAll() : m_service.resumeAll());
    }
    const QJsonValue id(rest[0]);
    if (rest.size() == 1) {
        if (m == "GET")
            return fromOutcome(m_service.getTask(id));
        if (m == "DELETE") {
            const auto del = req.query.queryItemValue(QStringLiteral("deleteFiles"));
            return fromOutcome(m_service.remove(id, del == QLatin1String("true") || del == QLatin1String("1")));
        }
        return methodNotAllowed();
    }
    if (rest.size() == 2 && isWrite(m)) {
        const QString &action = rest[1];
        if (action == QLatin1String("pause"))
            return fromOutcome(m_service.pause(id));
        if (action == QLatin1String("continue") || action == QLatin1String("resume"))
            return fromOutcome(m_service.resume(id));
        if (action == QLatin1String("selection")) {
            auto body = jsonBody(req);
            if (!body)
                return badJson();
            body->insert("taskId", id);
            return fromOutcome(m_service.resolveSelection(*body));
        }
    }
    return notFoundRoute();
}

HttpReply RestApi::selections(const HttpRequest &req, const QStringList &rest)
{
    if (req.method != "GET" || !rest.isEmpty())
        return methodNotAllowed();
    const auto only = req.query.queryItemValue(QStringLiteral("taskId"));
    if (only.isEmpty())
        return HttpReply::json(m_service.selections());
    const auto id = parseTaskId(only);
    if (!id)
        return HttpReply::error(400, "bad_request", QStringLiteral("bad taskId: %1").arg(only));
    return HttpReply::json(m_service.selections(id));
}

HttpReply RestApi::queues(const HttpRequest &req, const QStringList &rest)
{
    if (rest.isEmpty())
        return req.method == "GET" ? HttpReply::json(m_service.queues()) : methodNotAllowed();
    if (rest.size() == 1 && isWrite(req.method)) {
        const auto body = jsonBody(req);
        return body ? fromOutcome(m_service.updateQueue(rest[0], *body)) : badJson();
    }
    return notFoundRoute();
}

} // namespace hxidm::api
