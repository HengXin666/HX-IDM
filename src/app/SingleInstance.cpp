#include "SingleInstance.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QStandardPaths>

namespace hxidm::app {

QByteArray InstanceRequest::encode() const
{
    QJsonObject o{{QStringLiteral("show"), show}, {QStringLiteral("hide"), hide},
                  {QStringLiteral("urls"), QJsonArray::fromStringList(urls)}};
    if (!tasks.isEmpty())
        o.insert(QStringLiteral("tasks"), tasks);
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}

std::optional<InstanceRequest> InstanceRequest::decode(const QByteArray &line)
{
    const QJsonDocument doc = QJsonDocument::fromJson(line.trimmed());
    if (!doc.isObject())
        return std::nullopt;
    const QJsonObject o = doc.object();
    InstanceRequest r;
    r.show = o.value(QStringLiteral("show")).toBool();
    r.hide = o.value(QStringLiteral("hide")).toBool();
    for (const auto &u : o.value(QStringLiteral("urls")).toArray())
        if (const QString s = u.toString().trimmed(); !s.isEmpty())
            r.urls.append(s);
    for (const auto &t : o.value(QStringLiteral("tasks")).toArray())
        if (t.isObject())
            r.tasks.append(t);
    return r;
}

QString SingleInstance::serverName()
{
    const QByteArray key = qgetenv("USER") + '\n'
                         + QStandardPaths::writableLocation(QStandardPaths::AppDataLocation).toUtf8();
    return QStringLiteral("hxidm-") + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex().left(16));
}

bool SingleInstance::send(const QString &name, const InstanceRequest &req, int timeoutMs)
{
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(timeoutMs))
        return false;
    socket.write(req.encode());
    if (!socket.waitForBytesWritten(timeoutMs))
        return false;
    socket.disconnectFromServer();
    if (socket.state() != QLocalSocket::UnconnectedState)
        socket.waitForDisconnected(timeoutMs);
    return true;
}

SingleInstance::SingleInstance(QString name, QObject *parent) : QObject(parent), name_(std::move(name)) {}

SingleInstance::~SingleInstance() = default;

bool SingleInstance::listen()
{
    if (server_)
        return true;
    {
        // Probe first: with access options Qt binds a temp path and renames it over the name, so listen() alone
        // would steal the name from a live instance. Nobody answers: a crashed instance left a dead socket.
        QLocalSocket probe;
        probe.connectToServer(name_);
        if (probe.waitForConnected(300))
            return false;
    }
    QLocalServer::removeServer(name_);
    auto *server = new QLocalServer(this);
    server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!server->listen(name_)) {
        delete server;
        return false;
    }
    server_ = server;
    connect(server_, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *s = server_->nextPendingConnection()) {
            auto drain = [this, s] {
                while (s->canReadLine())
                    if (const auto req = InstanceRequest::decode(s->readLine()))
                        emit received(*req);
            };
            connect(s, &QLocalSocket::readyRead, this, drain);
            connect(s, &QLocalSocket::disconnected, this, [s, drain] {
                drain();
                s->deleteLater();
            });
        }
    });
    return true;
}

} // namespace hxidm::app
