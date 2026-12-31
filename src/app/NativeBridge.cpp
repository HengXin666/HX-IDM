#include "NativeBridge.h"

#include <service.h>

#include <QCoreApplication>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>

namespace hxidm::app {

namespace {
QJsonObject failure(const QString &message) { return {{"ok", false}, {"error", message}}; }

QStringList sourcesOf(const QJsonObject &body)
{
    QStringList out;
    if (body.value("url").isString())
        out.append(body.value("url").toString().trimmed());
    for (const auto &u : body.value("urls").toArray())
        out.append(u.toString().trimmed());
    out.removeAll(QString());
    return out;
}

struct Bridge {
    NativeBridgeDeps deps;

    bool deliverWaiting(const InstanceRequest &req) const
    {
        if (deps.deliver(req))
            return true;
        if (!deps.launch || !deps.launch())
            return false;
        for (int waited = 0; waited < deps.launchWaitMs; waited += deps.pollMs) {
            deps.sleep(deps.pollMs);
            if (deps.deliver(req))
                return true;
        }
        return false;
    }

    QJsonObject viaRest(const QJsonObject &msg, const QString &why) const
    {
        if (!deps.rest)
            return failure(why);
        QJsonObject r = deps.rest(msg);
        r.insert("via", QStringLiteral("rest"));
        return r;
    }

    QJsonObject ping(const QJsonObject &msg) const
    {
        if (deps.deliver({}))
            return {{"ok", true}, {"host", true}, {"running", true}, {"via", QStringLiteral("instance")}};
        QJsonObject r = viaRest(msg, QStringLiteral("HX-IDM is not running"));
        r.insert("host", true);
        r.insert("running", r.value("ok").toBool());
        return r;
    }

    QJsonObject add(const QJsonObject &msg) const
    {
        QJsonObject body = msg;
        body.remove("type");
        body.remove("id");
        const QStringList sources = sourcesOf(body);
        if (sources.isEmpty())
            return failure(QStringLiteral("url or urls is required"));
        InstanceRequest req;
        req.tasks.append(body);
        if (deliverWaiting(req))
            return {{"ok", true}, {"via", QStringLiteral("instance")}, {"count", int(sources.size())}};
        return viaRest(msg, QStringLiteral("HX-IDM is not running and could not be started"));
    }
};
} // namespace

hxidm::api::NativeHandler nativeBridgeHandler(NativeBridgeDeps deps)
{
    if (!deps.sleep)
        deps.sleep = [](int ms) { QThread::msleep(ulong(ms)); };
    const Bridge bridge{std::move(deps)};
    return [bridge](const QJsonObject &msg) -> QJsonObject {
        const QString type = msg.value("type").toString();
        if (type == QLatin1String("ping"))
            return bridge.ping(msg);
        if (type == QLatin1String("add"))
            return bridge.add(msg);
        return failure(QStringLiteral("unknown message type: %1").arg(type));
    };
}

bool launchResidentApp()
{
    // stdout is the browser's message pipe: nothing started from here may inherit it
    const auto quiet = [](QProcess &p) {
        p.setStandardInputFile(QProcess::nullDevice());
        p.setStandardOutputFile(QProcess::nullDevice());
        p.setStandardErrorFile(QProcess::nullDevice());
    };
    const QString unit = QStandardPaths::locate(QStandardPaths::GenericConfigLocation,
                                                QStringLiteral("systemd/user/hx-idm.service"));
    const QString systemctl = QStandardPaths::findExecutable(QStringLiteral("systemctl"));
    if (!unit.isEmpty() && !systemctl.isEmpty()) {
        QProcess start;
        quiet(start);
        start.start(systemctl, {QStringLiteral("--user"), QStringLiteral("start"), QStringLiteral("hx-idm.service")});
        if (start.waitForFinished(15000) && start.exitStatus() == QProcess::NormalExit && start.exitCode() == 0)
            return true;
    }
    const QString appImage = qEnvironmentVariable("APPIMAGE");
    QProcess app;
    quiet(app);
    app.setProgram(QFileInfo(appImage).isExecutable() ? appImage : QCoreApplication::applicationFilePath());
    app.setArguments({QStringLiteral("--start-hidden")});
    return app.startDetached();
}

int addHandedOffTasks(TaskManager &tasks, const QJsonArray &bodies)
{
    int added = 0;
    for (const auto &v : bodies) {
        const QJsonObject body = v.toObject();
        for (const QString &src : sourcesOf(body))
            added += tasks.add(hxidm::api::specFromJson(src, body)).valid() ? 1 : 0;
    }
    return added;
}

} // namespace hxidm::app
