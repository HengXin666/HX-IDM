// One hxidm per user and data dir. The first process listens on a local socket; a later launch hands its request
// (show the window, send it to the background, add urls) to it and exits.
//   SingleInstance inst(SingleInstance::serverName());
//   if (SingleInstance::send(inst.name(), msg)) return 0;   // someone else runs: delivered
//   inst.listen(); connect(&inst, &SingleInstance::received, ...);
#pragma once

#include <QJsonArray>
#include <QObject>
#include <QStringList>
#include <optional>

class QLocalServer;

namespace hxidm::app {

struct InstanceRequest {
    bool show = false;
    bool hide = false;
    QStringList urls;
    QJsonArray tasks;   // REST-style add bodies {url|urls, referer, cookie, userAgent, fileName}: browser handoffs


    QByteArray encode() const;   // one JSON line
    static std::optional<InstanceRequest> decode(const QByteArray &line);
    bool operator==(const InstanceRequest &) const = default;
};

class SingleInstance : public QObject {
    Q_OBJECT
public:
    // Per user and per AppData dir, so a scratch run (other XDG dirs) never talks to the user's instance.
    static QString serverName();
    // Delivers req to the instance listening on name; false when none answers within timeoutMs.
    // Needs no QCoreApplication, so a second launch can hand off before building any GUI.
    static bool send(const QString &name, const InstanceRequest &req, int timeoutMs = 1500);

    explicit SingleInstance(QString name, QObject *parent = nullptr);
    ~SingleInstance() override;
    const QString &name() const { return name_; }
    // Listens, clearing a socket left by a crashed instance; false when another live instance holds the name.
    bool listen();

signals:
    void received(const hxidm::app::InstanceRequest &req);

private:
    QString name_;
    QLocalServer *server_ = nullptr;
};

} // namespace hxidm::app
