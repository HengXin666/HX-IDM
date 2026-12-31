// Remote/automation surfaces of HX-IDM: REST /api/v1, aria2 JSON-RPC /jsonrpc (HTTP + WebSocket), MCP /mcp.
// Usage:
//   hxidm::api::ApiServer server(taskManager, {.token = settingsToken});
//   if (!server.start()) qWarning() << server.errorString();
// Auth: "Authorization: Bearer <token>" or "X-HXIDM-Token: <token>"; 401 otherwise. aria2 clients may instead
// pass "token:<token>" as the first RPC param. An empty token only admits loopback clients.
#pragma once

#include "service.h"

#include <QHostAddress>
#include <QObject>
#include <memory>

namespace hxidm {
class TaskManager;
}

namespace hxidm::api {

struct ApiServerConfig {
    QHostAddress bindAddress = QHostAddress(QHostAddress::LocalHost);
    quint16 port = 17800;            // 0 = any free port (see ApiServer::port())
    QString token;
    bool enableRest = true;
    bool enableRpc = true;
    bool enableMcp = true;
    bool allowCors = false;          // Access-Control-Allow-Origin: * (web aria2 front ends such as AriaNg)
    PluginLister plugins;            // empty = list registry hooks
};

class ApiServer : public QObject {
    Q_OBJECT
public:
    using Config = ApiServerConfig;

    ApiServer(TaskManager &tasks, Config config, QObject *parent = nullptr);
    ~ApiServer() override;

    bool start();                    // false + errorString() when the port cannot be bound
    void stop();
    bool isListening() const;
    quint16 port() const;            // bound port, 0 when stopped
    QString errorString() const;
    const Config &config() const;

signals:
    void listeningChanged(bool listening);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace hxidm::api
