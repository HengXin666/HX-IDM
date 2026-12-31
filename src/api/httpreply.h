// Transport-neutral request/reply used by the REST, RPC and MCP handlers.
#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrlQuery>

namespace hxidm::api {

struct HttpRequest {
    QByteArray method;        // "GET", "POST", ...
    QString path;             // decoded, no query
    QUrlQuery query;
    QByteArray body;
};

struct HttpReply {
    int status = 200;
    QByteArray body;
    QByteArray contentType = "application/json";

    static HttpReply json(const QJsonValue &v, int status = 200)
    {
        const auto doc = v.isArray() ? QJsonDocument(v.toArray()) : QJsonDocument(v.toObject());
        return {status, doc.toJson(QJsonDocument::Compact), "application/json"};
    }
    static HttpReply error(int status, const QString &code, const QString &message)
    {
        return json(QJsonObject{{"error", QJsonObject{{"code", code}, {"message", message}}}}, status);
    }
    static HttpReply empty(int status) { return {status, {}, {}}; }
};

} // namespace hxidm::api
