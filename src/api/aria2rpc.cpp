#include "aria2rpc.h"
#include "auth.h"
#include "taskjson.h"

#include <hxidm/version.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <functional>

namespace hxidm::api {

namespace {
const QStringList kMethods{
    "aria2.addUri",        "aria2.addTorrent",       "aria2.tellStatus",       "aria2.getFiles",
    "aria2.getUris",       "aria2.tellActive",       "aria2.tellWaiting",      "aria2.tellStopped",
    "aria2.pause",         "aria2.forcePause",       "aria2.unpause",          "aria2.remove",
    "aria2.forceRemove",   "aria2.removeDownloadResult", "aria2.pauseAll",     "aria2.forcePauseAll",
    "aria2.unpauseAll",    "aria2.getGlobalStat",    "aria2.changeGlobalOption", "aria2.getGlobalOption",
    "aria2.getVersion",    "aria2.getSessionInfo",   "system.multicall",       "system.listMethods",
    "system.listNotifications",
};
const QStringList kNotifications{"aria2.onDownloadStart", "aria2.onDownloadPause", "aria2.onDownloadStop",
                                 "aria2.onDownloadComplete", "aria2.onDownloadError",
                                 "aria2.onBtDownloadComplete"};

QJsonObject errorObject(int code, const QString &message) { return {{"code", code}, {"message", message}}; }

QStringList keysArg(const QJsonValue &v)
{
    QStringList keys;
    for (const auto &k : v.toArray())
        keys.append(k.toString());
    return keys;
}

// aria2 options {"dir","out","header":[...],"referer","user-agent"} -> service add body.
QJsonObject addBody(const QJsonArray &sources, const QJsonObject &opt)
{
    QJsonObject body{{"url", sources.first()}};
    QJsonArray mirrors;
    for (qsizetype i = 1; i < sources.size(); ++i)
        mirrors.append(sources[i]);
    body.insert("mirrors", mirrors);
    if (opt.contains("dir"))
        body.insert("dir", opt.value("dir"));
    if (opt.contains("out"))
        body.insert("out", opt.value("out"));
    QJsonObject headers;
    const auto headerList = opt.value("header").isArray() ? opt.value("header").toArray()
                                                           : QJsonArray{opt.value("header")};
    for (const auto &h : headerList) {
        const QString line = h.toString();
        const auto colon = line.indexOf(u':');
        if (colon > 0)
            headers.insert(line.left(colon).trimmed(), line.mid(colon + 1).trimmed());
    }
    if (opt.contains("referer"))
        headers.insert("Referer", opt.value("referer"));
    if (opt.contains("user-agent"))
        headers.insert("User-Agent", opt.value("user-agent"));
    body.insert("headers", headers);
    return body;
}

QJsonArray page(const QList<TaskSnapshot> &list, qint64 offset, qint64 num, const QStringList &keys)
{
    QJsonArray out;
    const qint64 size = list.size();
    if (offset >= 0) {
        for (qint64 i = offset; i < size && i < offset + num; ++i)
            out.append(aria2StatusJson(list[i], keys));
    } else {
        for (qint64 i = size + offset; i >= 0 && out.size() < num; --i)
            out.append(aria2StatusJson(list[i], keys));
    }
    return out;
}
} // namespace

QByteArray Aria2Rpc::handle(const QByteArray &body, bool preAuthorized)
{
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(body, &err);
    const auto reply = [](const QJsonValue &v) {
        return (v.isArray() ? QJsonDocument(v.toArray()) : QJsonDocument(v.toObject())).toJson(QJsonDocument::Compact);
    };
    if (err.error != QJsonParseError::NoError)
        return reply(QJsonObject{{"jsonrpc", "2.0"}, {"id", QJsonValue::Null},
                                 {"error", errorObject(-32700, "Parse error.")}});
    if (doc.isArray()) {
        QJsonArray out;
        for (const auto &r : doc.array())
            out.append(call(r.toObject(), preAuthorized));
        return reply(out);
    }
    return reply(call(doc.object(), preAuthorized));
}

QJsonObject Aria2Rpc::call(const QJsonObject &request, bool preAuthorized)
{
    QJsonObject out{{"jsonrpc", "2.0"}, {"id", request.value("id")}};
    const QString method = request.value("method").toString();
    if (method.isEmpty()) {
        out.insert("error", errorObject(-32600, "Invalid Request."));
        return out;
    }
    RpcFault fault;
    const auto result = dispatch(method, request.value("params").toArray(), preAuthorized, fault);
    if (fault.code != 0)
        out.insert("error", errorObject(fault.code, fault.message));
    else
        out.insert("result", result);
    return out;
}

QJsonArray Aria2Rpc::multicall(const QJsonArray &calls, bool preAuthorized)
{
    QJsonArray out;
    for (const auto &c : calls) {
        const auto o = c.toObject();
        const auto name = o.value("methodName").toString();
        RpcFault fault;
        QJsonValue r;
        if (name == QLatin1String("system.multicall"))
            fault = {1, QStringLiteral("Recursive system.multicall forbidden.")};
        else
            r = dispatch(name, o.value("params").toArray(), preAuthorized, fault);
        out.append(fault.code != 0 ? QJsonValue(errorObject(fault.code, fault.message)) : QJsonValue(QJsonArray{r}));
    }
    return out;
}

QJsonValue Aria2Rpc::dispatch(const QString &method, QJsonArray params, bool preAuthorized, RpcFault &fault)
{
    const auto fail = [&](const QString &msg, int code = 1) {
        fault = {code, msg};
        return QJsonValue();
    };
    const bool open = method == QLatin1String("system.multicall") || method == QLatin1String("system.listMethods")
                      || method == QLatin1String("system.listNotifications");
    bool tokenOk = m_secret.isEmpty() || preAuthorized;
    if (!params.isEmpty() && params.first().toString().startsWith(QLatin1String("token:"))) {
        const QByteArray given = params.takeAt(0).toString().mid(6).toUtf8();
        tokenOk = tokenOk || constantTimeEquals(given, m_secret.toUtf8());
    }
    if (!open && !tokenOk)
        return fail(QStringLiteral("Unauthorized"));
    if (!kMethods.contains(method))
        return fail(QStringLiteral("No such method: %1").arg(method), -32601);

    const auto withGid = [&](const std::function<QJsonValue(const TaskSnapshot &)> &fn) -> QJsonValue {
        const auto id = parseGid(params.at(0).toString());
        const auto t = id ? m_service.tasks().task(*id) : std::nullopt;
        if (!t)
            return fail(QStringLiteral("GID %1 is not found").arg(params.at(0).toString()));
        return fn(*t);
    };
    const auto gidOk = [](const TaskSnapshot &t) { return QJsonValue(gidOf(t.id)); };
    auto &tm = m_service.tasks();

    if (method == QLatin1String("aria2.addUri") || method == QLatin1String("aria2.addTorrent")) {
        QJsonArray sources;
        QJsonObject opt;
        if (method == QLatin1String("aria2.addUri")) {
            sources = params.at(0).toArray();
            opt = params.at(1).toObject();
        } else {
            const auto decoded = QByteArray::fromBase64Encoding(params.at(0).toString().toLatin1(),
                                                                QByteArray::AbortOnBase64DecodingErrors);
            const QByteArray *bytes = decoded ? &decoded.decoded : nullptr;
            if (!bytes || bytes->isEmpty() || !bytes->startsWith('d'))
                return fail(QStringLiteral("Bad torrent: base64 bencoded data expected"));
            const QDir dir(QDir::temp().filePath(QStringLiteral("hxidm-torrents")));
            dir.mkpath(QStringLiteral("."));
            const auto hash = QCryptographicHash::hash(*bytes, QCryptographicHash::Sha1).toHex();
            QFile f(dir.filePath(QString::fromLatin1(hash) + QStringLiteral(".torrent")));
            if (!f.open(QIODevice::WriteOnly) || f.write(*bytes) != bytes->size())
                return fail(QStringLiteral("Cannot store torrent: %1").arg(f.errorString()));
            sources.append(f.fileName());
            for (const auto &u : params.at(1).toArray())
                sources.append(u);
            opt = params.at(2).toObject();
        }
        if (sources.isEmpty() || sources.first().toString().isEmpty())
            return fail(QStringLiteral("No URI to download."));
        const auto o = m_service.addTasks(addBody(sources, opt));
        if (const auto *e = std::get_if<ApiError>(&o))
            return fail(e->message);
        return std::get<QJsonValue>(o)["tasks"][0]["gid"];
    }
    if (method == QLatin1String("aria2.tellStatus"))
        return withGid([&](const TaskSnapshot &t) { return QJsonValue(aria2StatusJson(t, keysArg(params.at(1)))); });
    if (method == QLatin1String("aria2.getFiles"))
        return withGid([](const TaskSnapshot &t) { return aria2StatusJson(t, {"files"}).value("files"); });
    if (method == QLatin1String("aria2.getUris"))
        return withGid([](const TaskSnapshot &t) {
            return aria2StatusJson(t, {"files"}).value("files")[0].toObject().value("uris");
        });
    if (method.startsWith(QLatin1String("aria2.tell"))) {
        const QString want = method == QLatin1String("aria2.tellActive")    ? QStringLiteral("active")
                             : method == QLatin1String("aria2.tellWaiting") ? QStringLiteral("waiting")
                                                                            : QStringLiteral("stopped");
        QList<TaskSnapshot> list;
        for (const auto &t : tm.tasks()) {
            const QString s = aria2Status(t.state);
            const QString bucket = s == QLatin1String("paused") ? QStringLiteral("waiting")
                                   : (s == QLatin1String("complete") || s == QLatin1String("error"))
                                       ? QStringLiteral("stopped")
                                       : s;
            if (bucket == want)
                list.append(t);
        }
        if (want == QLatin1String("active"))
            return page(list, 0, list.size(), keysArg(params.at(0)));
        if (!params.at(0).isDouble() || !params.at(1).isDouble())
            return fail(QStringLiteral("offset and num are required"));
        return page(list, qint64(params.at(0).toDouble()), qint64(params.at(1).toDouble()), keysArg(params.at(2)));
    }
    if (method == QLatin1String("aria2.pause") || method == QLatin1String("aria2.forcePause"))
        return withGid([&](const TaskSnapshot &t) { tm.pause(t.id); return gidOk(t); });
    if (method == QLatin1String("aria2.unpause"))
        return withGid([&](const TaskSnapshot &t) { tm.start(t.id); return gidOk(t); });
    if (method == QLatin1String("aria2.remove") || method == QLatin1String("aria2.forceRemove"))
        return withGid([&](const TaskSnapshot &t) { tm.remove(t.id, false); return gidOk(t); });
    if (method == QLatin1String("aria2.removeDownloadResult"))
        return withGid([&](const TaskSnapshot &t) { tm.remove(t.id, false); return QJsonValue("OK"); });
    if (method == QLatin1String("aria2.pauseAll") || method == QLatin1String("aria2.forcePauseAll")) {
        tm.pauseAll();
        return QStringLiteral("OK");
    }
    if (method == QLatin1String("aria2.unpauseAll")) {
        tm.startAll();
        return QStringLiteral("OK");
    }
    if (method == QLatin1String("aria2.getGlobalStat")) {
        const auto s = m_service.stats();
        const auto str = [&](const char *k) { return QString::number(qint64(s.value(QLatin1String(k)).toDouble())); };
        return QJsonObject{{"downloadSpeed", str("downloadSpeed")}, {"uploadSpeed", str("uploadSpeed")},
                           {"numActive", str("numActive")},         {"numWaiting", str("numWaiting")},
                           {"numStopped", str("numStopped")},       {"numStoppedTotal", str("numStopped")}};
    }
    if (method == QLatin1String("aria2.changeGlobalOption")) {
        const auto opt = params.at(0).toObject();
        std::optional<qint64> down, up;
        if (opt.contains("max-overall-download-limit") && !(down = parseRate(opt.value("max-overall-download-limit").toString())))
            return fail(QStringLiteral("Bad max-overall-download-limit"));
        if (opt.contains("max-overall-upload-limit") && !(up = parseRate(opt.value("max-overall-upload-limit").toString())))
            return fail(QStringLiteral("Bad max-overall-upload-limit"));
        m_service.setGlobalLimit(down, up);
        return QStringLiteral("OK");
    }
    if (method == QLatin1String("aria2.getGlobalOption"))
        return QJsonObject{{"max-overall-download-limit", QString::number(m_service.downLimit())},
                           {"max-overall-upload-limit", QString::number(m_service.upLimit())}};
    if (method == QLatin1String("aria2.getVersion"))
        return QJsonObject{{"version", "1.37.0"},
                           {"enabledFeatures", QJsonArray{"BitTorrent", "HTTPS", "WebSocket"}},
                           {"hxidm", HXIDM_VERSION_FULL}};
    if (method == QLatin1String("aria2.getSessionInfo"))
        return QJsonObject{{"sessionId", "hxidm"}};
    if (method == QLatin1String("system.multicall"))
        return multicall(params.at(0).toArray(), preAuthorized);
    if (method == QLatin1String("system.listMethods"))
        return QJsonArray::fromStringList(kMethods);
    return QJsonArray::fromStringList(kNotifications);
}

} // namespace hxidm::api
