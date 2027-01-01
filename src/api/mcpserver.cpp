#include "mcpserver.h"
#include "taskjson.h"

#include <hxidm/version.h>

#include <QJsonDocument>

namespace hxidm::api {

namespace {
const QString kProtocol = QStringLiteral("2025-03-26");
const QStringList kKnownProtocols{"2024-11-05", "2025-03-26", "2025-06-18"};

QJsonObject rpcError(const QJsonValue &id, int code, const QString &message)
{
    return {{"jsonrpc", "2.0"}, {"id", id}, {"error", QJsonObject{{"code", code}, {"message", message}}}};
}

QJsonObject textResult(const QJsonValue &v, bool isError)
{
    const auto doc = v.isArray() ? QJsonDocument(v.toArray()) : QJsonDocument(v.toObject());
    QJsonObject out{{"content", QJsonArray{QJsonObject{
                                    {"type", "text"},
                                    {"text", v.isString() ? v.toString() : QString::fromUtf8(doc.toJson(QJsonDocument::Compact))}}}},
                    {"isError", isError}};
    if (v.isObject())
        out.insert("structuredContent", v);
    else if (v.isArray())
        out.insert("structuredContent", QJsonObject{{"items", v}});
    return out;
}

QJsonObject outcomeResult(const Outcome &o)
{
    if (const auto *e = std::get_if<ApiError>(&o))
        return textResult(QStringLiteral("%1: %2").arg(e->code(), e->message), true);
    return textResult(std::get<QJsonValue>(o), false);
}
} // namespace

std::optional<QByteArray> McpServer::handle(const QByteArray &body)
{
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError)
        return QJsonDocument(rpcError(QJsonValue::Null, -32700, QStringLiteral("Parse error"))).toJson(QJsonDocument::Compact);
    if (doc.isArray()) {
        QJsonArray out;
        for (const auto &r : doc.array())
            if (auto reply = call(r.toObject()))
                out.append(*reply);
        if (out.isEmpty())
            return std::nullopt;
        return QJsonDocument(out).toJson(QJsonDocument::Compact);
    }
    const auto reply = call(doc.object());
    if (!reply)
        return std::nullopt;
    return QJsonDocument(*reply).toJson(QJsonDocument::Compact);
}

std::optional<QJsonObject> McpServer::call(const QJsonObject &request)
{
    const QString method = request.value("method").toString();
    if (!request.contains("id"))   // notification (notifications/initialized, cancelled, ...)
        return std::nullopt;
    const auto id = request.value("id");
    const auto params = request.value("params").toObject();
    const auto ok = [&](const QJsonObject &result) {
        return QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}};
    };
    if (method == QLatin1String("initialize")) {
        const auto asked = params.value("protocolVersion").toString();
        return ok({{"protocolVersion", kKnownProtocols.contains(asked) ? asked : kProtocol},
                   {"capabilities", QJsonObject{{"tools", QJsonObject{{"listChanged", false}}}}},
                   {"serverInfo", QJsonObject{{"name", "hx-idm"}, {"version", HXIDM_VERSION_FULL}}},
                   {"instructions", "Manage HX-IDM downloads. Use download_list to find task ids."}});
    }
    if (method == QLatin1String("ping"))
        return ok({});
    if (method == QLatin1String("tools/list"))
        return ok({{"tools", mcpToolDefinitions()}});
    if (method == QLatin1String("tools/call")) {
        const auto name = params.value("name").toString();
        bool known = false;
        for (const auto &t : mcpToolDefinitions())
            known = known || t.toObject().value("name").toString() == name;
        if (!known)
            return rpcError(id, -32602, QStringLiteral("Unknown tool: %1").arg(name));
        return ok(callTool(name, params.value("arguments").toObject()));
    }
    return rpcError(id, -32601, QStringLiteral("Method not found: %1").arg(method));
}

QJsonObject McpServer::callTool(const QString &name, const QJsonObject &args)
{
    auto &s = m_service;
    const auto taskId = args.value("taskId");
    if (name == QLatin1String("download_add")) {
        if (!args.value("url").isString())
            return textResult(QStringLiteral("bad_request: url is required"), true);
        return outcomeResult(s.addTasks(args));
    }
    if (name == QLatin1String("download_list")) {
        const auto stateArg = args.value("state").toString();
        if (stateArg.isEmpty())
            return textResult(s.listTasks(), false);
        const auto state = parseStateName(stateArg);
        if (!state)
            return textResult(QStringLiteral("bad_request: unknown state %1").arg(stateArg), true);
        return textResult(s.listTasks(state), false);
    }
    if (name == QLatin1String("download_get"))
        return outcomeResult(s.getTask(taskId));
    if (name == QLatin1String("download_selection_list")) {
        if (taskId.isUndefined() || taskId.isNull())
            return textResult(s.selections(), false);
        const auto id = parseTaskId(taskId);
        if (!id)
            return textResult(QStringLiteral("bad_request: bad taskId"), true);
        return textResult(s.selections(id), false);
    }
    if (name == QLatin1String("download_selection_resolve"))
        return outcomeResult(s.resolveSelection(args));
    if (name == QLatin1String("download_pause"))
        return outcomeResult(s.pause(taskId));
    if (name == QLatin1String("download_resume"))
        return outcomeResult(s.resume(taskId));
    if (name == QLatin1String("download_pause_all"))
        return textResult(s.pauseAll(), false);
    if (name == QLatin1String("download_resume_all"))
        return textResult(s.resumeAll(), false);
    if (name == QLatin1String("download_remove"))
        return outcomeResult(s.remove(taskId, args.value("deleteFiles").toBool()));
    if (name == QLatin1String("queue_list"))
        return textResult(s.queues(), false);
    if (name == QLatin1String("queue_update"))
        return outcomeResult(s.updateQueue(args.value("name").toString(), args));
    if (name == QLatin1String("stats_get"))
        return textResult(s.stats(), false);
    if (name == QLatin1String("engine_list"))
        return textResult(s.engines(), false);
    return textResult(s.plugins(), false);
}

} // namespace hxidm::api
