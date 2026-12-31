// REST /api/v1 (+ /ping). Shapes documented in resources/openapi.json.
#pragma once

#include "httpreply.h"
#include "service.h"

namespace hxidm::api {

class RestApi {
public:
    explicit RestApi(ApiService &service) : m_service(service) {}
    HttpReply handle(const HttpRequest &req);

private:
    HttpReply tasks(const HttpRequest &req, const QStringList &rest);
    HttpReply queues(const HttpRequest &req, const QStringList &rest);
    HttpReply selections(const HttpRequest &req, const QStringList &rest);
    static HttpReply fromOutcome(const Outcome &o, int okStatus = 200);

    ApiService &m_service;
};

QByteArray openApiDocument();

} // namespace hxidm::api
