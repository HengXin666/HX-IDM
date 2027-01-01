#include "apiserver.h"

#include "httpfrontend.h"

#include <QTcpServer>

namespace hxidm::api {

struct ApiServer::Impl {
    TaskManager &tasks;
    Config config;
    ApiService service;
    std::unique_ptr<HttpFrontend> frontend;
    QPointer<QTcpServer> tcp;
    QString error;
};

ApiServer::ApiServer(TaskManager &tasks, Config config, QObject *parent)
    : QObject(parent), d(new Impl{tasks, config, ApiService(tasks, config.plugins), {}, {}, {}})
{
    connect(&tasks, &TaskManager::event, this, [this](const TaskEvent &e) {
        if (!d->frontend)
            return;
        if (const auto n = Aria2Rpc::notificationFor(e); !n.isEmpty())
            d->frontend->broadcast(n);
    });
}

ApiServer::~ApiServer() { stop(); }

bool ApiServer::start()
{
    if (isListening())
        return true;
    d->error.clear();
    if (d->config.token.isEmpty() && !d->config.bindAddress.isLoopback()) {
        d->error = QStringLiteral("a token is required to bind a non-loopback address");
        return false;
    }
    auto frontend = std::make_unique<HttpFrontend>(d->service, d->config);
    auto *tcp = new QTcpServer(frontend.get());
    if (!tcp->listen(d->config.bindAddress, d->config.port) || !frontend->bind(tcp)) {
        d->error = tcp->errorString();
        return false;
    }
    d->tcp = tcp;
    d->frontend = std::move(frontend);
    emit listeningChanged(true);
    return true;
}

void ApiServer::stop()
{
    if (!d->frontend)
        return;
    d->frontend.reset();
    emit listeningChanged(false);
}

bool ApiServer::isListening() const { return d->frontend && d->tcp && d->tcp->isListening(); }
quint16 ApiServer::port() const { return isListening() ? d->tcp->serverPort() : 0; }
QString ApiServer::errorString() const { return d->error; }
const ApiServer::Config &ApiServer::config() const { return d->config; }

} // namespace hxidm::api
