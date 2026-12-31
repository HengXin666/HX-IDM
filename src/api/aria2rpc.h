// aria2-compatible JSON-RPC 2.0 (/jsonrpc over HTTP POST and WebSocket).
// gid = 16 hex digits of TaskId. Secret is passed as the first param "token:<secret>".
#pragma once

#include "service.h"

#include <QJsonArray>
#include <QJsonObject>

namespace hxidm::api {

struct RpcFault {
    int code = 0;             // 0 = no fault; aria2 reports most failures as code 1
    QString message;
};

class Aria2Rpc {
public:
    Aria2Rpc(ApiService &service, QString secret) : m_service(service), m_secret(std::move(secret)) {}

    // One request object or a batch array. `preAuthorized` = bearer header already checked.
    QByteArray handle(const QByteArray &body, bool preAuthorized);
    // aria2.onDownload* notification for a lifecycle event, or an empty object when none applies.
    static QJsonObject notificationFor(const TaskEvent &e);

private:
    QJsonObject call(const QJsonObject &request, bool preAuthorized);
    QJsonValue dispatch(const QString &method, QJsonArray params, bool preAuthorized, RpcFault &fault);
    QJsonArray multicall(const QJsonArray &calls, bool preAuthorized);

    ApiService &m_service;
    QString m_secret;
};

// aria2 status words: active, waiting, paused, error, complete, removed.
QString aria2Status(TaskState s);
QJsonObject aria2StatusJson(const TaskSnapshot &t, const QStringList &keys);

} // namespace hxidm::api
