// MCP (Model Context Protocol) at /mcp: stateless streamable-HTTP subset, JSON-RPC 2.0 over POST.
// Methods: initialize, notifications/*, ping, tools/list, tools/call. The 15 tools are in mcptools.cpp.
#pragma once

#include "service.h"

#include <QJsonArray>
#include <QJsonObject>
#include <optional>

namespace hxidm::api {

QJsonArray mcpToolDefinitions();

class McpServer {
public:
    explicit McpServer(ApiService &service) : m_service(service) {}

    // nullopt = the body held only notifications (reply 202 with no body).
    std::optional<QByteArray> handle(const QByteArray &body);

private:
    std::optional<QJsonObject> call(const QJsonObject &request);
    QJsonObject callTool(const QString &name, const QJsonObject &args);

    ApiService &m_service;
};

} // namespace hxidm::api
