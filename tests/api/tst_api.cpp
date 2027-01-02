#include "faketaskmanager.h"

#include <apiserver.h>
#include <nativehost.h>
#include <taskjson.h>

#include <hxidm/version.h>

#include <QBuffer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <QWebSocket>

using namespace hxidm;

namespace {
const QString kToken = QStringLiteral("s3cret-token");
using Headers = QList<QPair<QByteArray, QByteArray>>;

struct Resp {
    int status = 0;
    QByteArray body;
    QJsonValue json() const
    {
        const auto d = QJsonDocument::fromJson(body);
        return d.isArray() ? QJsonValue(d.array()) : QJsonValue(d.object());
    }
};

QByteArray bytes(const QJsonValue &v)
{
    return (v.isArray() ? QJsonDocument(v.toArray()) : QJsonDocument(v.toObject())).toJson(QJsonDocument::Compact);
}
} // namespace

class TstApi : public QObject {
    Q_OBJECT

    FakeTaskManager *tm = nullptr;
    api::ApiServer *server = nullptr;
    QNetworkAccessManager nam;

    QUrl url(const QString &path) const
    {
        return QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(server->port()).arg(path));
    }

    Resp http(const QByteArray &verb, const QString &path, const QByteArray &body = {},
              const Headers &headers = {{"Authorization", "Bearer " + kToken.toUtf8()}})
    {
        QNetworkRequest req(url(path));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));
        for (const auto &[k, v] : headers)
            req.setRawHeader(k, v);
        QBuffer buf;
        buf.setData(body);
        buf.open(QIODevice::ReadOnly);
        QNetworkReply *reply = nam.sendCustomRequest(req, verb, &buf);
        QEventLoop loop;
        connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        loop.exec();
        Resp r{reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), reply->readAll()};
        reply->deleteLater();
        return r;
    }
    Resp rest(const QByteArray &verb, const QString &path, const QJsonObject &body = {})
    {
        return http(verb, path, body.isEmpty() ? QByteArray() : bytes(body));
    }
    QJsonValue rpc(const QString &method, QJsonArray params, bool withToken = true, const Headers &headers = {})
    {
        if (withToken)
            params.prepend(QStringLiteral("token:") + kToken);
        const QJsonObject req{{"jsonrpc", "2.0"}, {"id", "t"}, {"method", method}, {"params", params}};
        return http("POST", "/jsonrpc", bytes(req), headers).json();
    }
    QJsonValue mcp(const QString &method, const QJsonObject &params = {}, int id = 1)
    {
        const QJsonObject req{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
        return http("POST", "/mcp", bytes(req)).json();
    }
    QJsonValue tool(const QString &name, const QJsonObject &args = {})
    {
        return mcp("tools/call", {{"name", name}, {"arguments", args}})["result"];
    }
    TaskId seedSelectingTorrent()
    {
        const TaskId id = tm->add({.source = QStringLiteral("magnet:?xt=urn:btih:abc")});
        auto &t = tm->raw(id);
        t.state = TaskState::Selecting;
        t.files = {{0, "a.mkv", 100, 0, true, 4}, {1, "b.srt", 5, 0, true, 4}, {2, "c.nfo", 1, 0, true, 4}};
        return id;
    }

private slots:
    void init()
    {
        tm = new FakeTaskManager;
        server = new api::ApiServer(*tm, {.port = 0, .token = kToken});
        QVERIFY2(server->start(), qPrintable(server->errorString()));
        QVERIFY(server->port() != 0);
    }
    void cleanup()
    {
        delete server;
        delete tm;
    }

    void rejectsMissingOrWrongToken()
    {
        QCOMPARE(http("GET", "/api/v1/tasks", {}, {}).status, 401);
        QCOMPARE(http("GET", "/api/v1/tasks", {}, {{"Authorization", "Bearer nope"}}).status, 401);
        QCOMPARE(http("GET", "/api/v1/tasks", {}, {{"X-HXIDM-Token", kToken.toUtf8()}}).status, 200);
        QCOMPARE(http("POST", "/mcp", "{}", {}).status, 401);
        QCOMPARE(http("GET", "/ping", {}, {}).status, 200);
        const auto denied = rpc("aria2.getVersion", {}, false);
        QCOMPARE(denied["error"]["code"].toInt(), 1);
        const auto viaHeader = rpc("aria2.getVersion", {}, false, {{"Authorization", "Bearer " + kToken.toUtf8()}});
        QCOMPARE(viaHeader["result"]["version"].toString(), QStringLiteral("1.37.0"));
    }

    void emptyTokenRefusesPublicBind()
    {
        FakeTaskManager other;
        api::ApiServer s(other, {.bindAddress = QHostAddress(QHostAddress::Any), .port = 0});
        QVERIFY(!s.start());
        QVERIFY(!s.errorString().isEmpty());
    }

    void restTaskLifecycle()
    {
        auto r = rest("POST", "/api/v1/tasks",
                      {{"urls", QJsonArray{"https://example.com/a.zip", "https://example.com/b.zip"}},
                       {"saveDir", "/tmp/dl"}, {"referer", "https://example.com/"}});
        QCOMPARE(r.status, 201);
        const auto created = r.json()["tasks"].toArray();
        QCOMPARE(created.size(), 2);
        const QString id = created[0]["id"].toString();
        QCOMPARE(created[0]["gid"].toString(), QStringLiteral("%1").arg(id.toULongLong(), 16, 16, QLatin1Char('0')));
        QCOMPARE(tm->task(TaskId{id.toULongLong()})->spec.headers.value("Referer"), QStringLiteral("https://example.com/"));

        QCOMPARE(rest("GET", "/api/v1/tasks").json().toArray().size(), 2);
        auto got = rest("GET", "/api/v1/tasks/" + id).json().toObject();
        QCOMPARE(got["name"].toString(), QStringLiteral("a.zip"));
        QCOMPARE(got["saveDir"].toString(), QStringLiteral("/tmp/dl"));
        QVERIFY(got["pendingSelection"].isNull());

        QCOMPARE(rest("PUT", "/api/v1/tasks/" + id + "/continue").status, 200);
        QVERIFY(tm->task(TaskId{id.toULongLong()})->state == TaskState::Downloading);
        QCOMPARE(rest("GET", "/api/v1/tasks?state=downloading").json().toArray().size(), 1);
        QCOMPARE(rest("PUT", "/api/v1/tasks/" + id + "/pause").status, 200);
        QVERIFY(tm->task(TaskId{id.toULongLong()})->state == TaskState::Paused);
        QCOMPARE(rest("PUT", "/api/v1/tasks/continue").status, 200);
        QCOMPARE(rest("GET", "/api/v1/tasks?state=downloading").json().toArray().size(), 2);
        QCOMPARE(rest("PUT", "/api/v1/tasks/pause").status, 200);
        QCOMPARE(rest("GET", "/api/v1/tasks?state=paused").json().toArray().size(), 2);
        QCOMPARE(rest("GET", "/api/v1/tasks?state=bogus").status, 400);

        QCOMPARE(http("DELETE", "/api/v1/tasks/" + id + "?deleteFiles=true").status, 200);
        QVERIFY(tm->lastRemoveDeletedFiles);
        QCOMPARE(rest("GET", "/api/v1/tasks/" + id).status, 404);
        QCOMPARE(rest("POST", "/api/v1/tasks", {{"saveDir", "/x"}}).status, 400);
        QCOMPARE(http("POST", "/api/v1/tasks", "not json").status, 400);
        QCOMPARE(rest("GET", "/api/v1/nothing").status, 404);
    }

    void restSelectionQueuesStatsEngines()
    {
        const TaskId bt = seedSelectingTorrent();
        const auto sel = rest("GET", "/api/v1/selections").json().toArray();
        QCOMPARE(sel.size(), 1);
        QCOMPARE(sel[0]["kind"].toString(), QStringLiteral("files"));
        QCOMPARE(sel[0]["files"].toArray().size(), 3);
        const QString path = QStringLiteral("/api/v1/tasks/%1/selection").arg(bt.value);
        QCOMPARE(rest("POST", path, {{"fileIndices", QJsonArray{0, 7}}}).status, 400);
        QCOMPARE(rest("POST", path, {{"requestId", "files"}, {"fileIndices", QJsonArray{2, 0}}}).status, 200);
        QCOMPARE(tm->lastSelection, (QList<qint32>{0, 2}));
        QCOMPARE(rest("POST", path, {{"fileIndices", QJsonArray{0}}}).status, 409);

        QCOMPARE(rest("GET", "/api/v1/queues").json()[0]["name"].toString(), QStringLiteral("default"));
        auto q = rest("PUT", "/api/v1/queues/night", {{"maxActive", 1}, {"scheduleCron", "0 2 * * *"}});
        QCOMPARE(q.status, 200);
        QCOMPARE(tm->queues().size(), 2);
        QCOMPARE(rest("PUT", "/api/v1/queues/night", {{"maxActive", 0}}).status, 400);

        tm->raw(bt).progress.downSpeed = 1000;
        auto stats = rest("GET", "/api/v1/stats").json().toObject();
        QCOMPARE(stats["downloadSpeed"].toInt(), 1000);
        QCOMPARE(stats["numActive"].toInt(), 1);
        QCOMPARE(rest("PUT", "/api/v1/stats/limit", {{"downloadLimit", "2M"}}).status, 200);
        QCOMPARE(tm->m_bandwidth.downLimit, 2 * 1024 * 1024);

        const auto engines = rest("GET", "/api/v1/engines").json().toArray();
        QCOMPARE(engines.size(), 2);
        QCOMPARE(engines[1]["id"].toString(), QStringLiteral("bt"));
        QCOMPARE(rest("GET", "/api/v1/plugins").status, 200);

        const auto spec = rest("GET", "/api/v1/openapi.json").json().toObject();
        QCOMPARE(spec["openapi"].toString(), QStringLiteral("3.1.0"));
        QVERIFY(spec["paths"].toObject().contains("/api/v1/tasks/{id}/selection"));
    }

    // one version everywhere: project(VERSION) from CMake (passed in by tests/api/CMakeLists.txt) + the git build id;
    // a release build (-DHXIDM_RELEASE=ON) reports the plain project version
    void versionIsProjectVersionPlusBuildId()
    {
        const QString project = QStringLiteral(HXIDM_PROJECT_VERSION);
        const QString full = HXIDM_RELEASE ? project : project + u'-' + QStringLiteral(HXIDM_BUILD_ID);
        QCOMPARE(QStringLiteral(HXIDM_VERSION), project);
        QCOMPARE(QStringLiteral(HXIDM_VERSION_FULL), full);
        if (QStringLiteral(HXIDM_BUILD_ID) != QLatin1String("unknown"))
            QVERIFY(QRegularExpression(QStringLiteral(R"(^r\d+\+g[0-9a-f]{7,}(\.dirty)?$)"))
                        .match(QStringLiteral(HXIDM_BUILD_ID)).hasMatch());
        QCOMPARE(rest("GET", "/ping").json()["version"].toString(), full);
        QCOMPARE(rest("GET", "/api/v1/info").json()["version"].toString(), full);
        QCOMPARE(rest("GET", "/api/v1/openapi.json").json()["info"]["version"].toString(), full);
        QCOMPARE(rpc("aria2.getVersion", {})["result"]["hxidm"].toString(), full);

        QProcess cli;
        cli.start(QStringLiteral(HXIDM_CLI_PATH), {QStringLiteral("--version")});
        QVERIFY(cli.waitForFinished(10000));
        QCOMPARE(QString::fromUtf8(cli.readAllStandardOutput()).trimmed(), QStringLiteral("hxidm-cli ") + full);
    }

    void selectionKindByEngine()
    {
        const TaskId multi = seedSelectingTorrent();
        tm->raw(multi).engine = QStringLiteral("multi");   // a resolved share: a file pick like bt
        const TaskId hls = seedSelectingTorrent();
        tm->raw(hls).engine = QStringLiteral("hls");       // HLS / DASH: one variant
        auto m = rest("GET", QStringLiteral("/api/v1/tasks/%1").arg(multi.value)).json()["pendingSelection"];
        QCOMPARE(m["kind"].toString(), QStringLiteral("files"));
        QCOMPARE(m["files"].toArray().size(), 3);
        auto h = rest("GET", QStringLiteral("/api/v1/tasks/%1").arg(hls.value)).json()["pendingSelection"];
        QCOMPARE(h["kind"].toString(), QStringLiteral("options"));
        QCOMPARE(rest("POST", QStringLiteral("/api/v1/tasks/%1/selection").arg(hls.value), {{"optionIndex", 1}}).status, 200);
        QCOMPARE(tm->lastSelection, QList<qint32>{1});
    }

    void aria2OverHttp()
    {
        const auto add = rpc("aria2.addUri", {QJsonArray{"https://example.com/f.iso", "https://mirror.example/f.iso"},
                                              QJsonObject{{"dir", "/data"}, {"out", "f.iso"},
                                                          {"header", QJsonArray{"Cookie: a=1"}}}});
        const QString gid = add["result"].toString();
        QCOMPARE(gid.size(), 16);
        const auto t = tm->tasks().first();
        QCOMPARE(t.spec.mirrors, QStringList{"https://mirror.example/f.iso"});
        QCOMPARE(t.spec.headers.value("Cookie"), QStringLiteral("a=1"));

        auto st = rpc("aria2.tellStatus", {gid, QJsonArray{"gid", "status", "dir"}})["result"].toObject();
        QCOMPARE(st.keys(), (QStringList{"dir", "gid", "status"}));
        QCOMPARE(st["status"].toString(), QStringLiteral("waiting"));
        QCOMPARE(rpc("aria2.unpause", {gid})["result"].toString(), gid);
        QCOMPARE(rpc("aria2.tellActive", {})["result"].toArray().size(), 1);
        QCOMPARE(rpc("aria2.pause", {gid})["result"].toString(), gid);
        QCOMPARE(rpc("aria2.tellWaiting", {0, 10})["result"][0]["status"].toString(), QStringLiteral("paused"));

        const TaskId done = tm->add({.source = QStringLiteral("https://example.com/done.bin")});
        tm->raw(done).state = TaskState::Completed;
        QCOMPARE(rpc("aria2.tellStopped", {-1, 5})["result"].toArray().size(), 1);

        const QByteArray torrent = QByteArrayLiteral("d4:infod4:name3:abc6:lengthi3eee").toBase64();
        const auto tor = rpc("aria2.addTorrent", {QString::fromLatin1(torrent)});
        QVERIFY2(tor["result"].isString(), bytes(tor).constData());
        QVERIFY(tm->task(*api::parseGid(tor["result"].toString()))->spec.source.endsWith(".torrent"));
        QCOMPARE(rpc("aria2.addTorrent", {"!!notbase64"})["error"]["code"].toInt(), 1);

        QCOMPARE(rpc("aria2.changeGlobalOption", {QJsonObject{{"max-overall-download-limit", "512K"}}})["result"].toString(),
                 QStringLiteral("OK"));
        QCOMPARE(tm->m_bandwidth.downLimit, 512 * 1024);
        const auto gs = rpc("aria2.getGlobalStat", {})["result"].toObject();
        QCOMPARE(gs["numStopped"].toString(), QStringLiteral("1"));
        QCOMPARE(rpc("aria2.pauseAll", {})["result"].toString(), QStringLiteral("OK"));
        QCOMPARE(rpc("aria2.nope", {})["error"]["code"].toInt(), -32601);
        QCOMPARE(rpc("aria2.tellStatus", {"00000000000000ff"})["error"]["code"].toInt(), 1);

        const QString tok = QStringLiteral("token:") + kToken;
        const auto multi = rpc("system.multicall",
                               {QJsonArray{QJsonObject{{"methodName", "aria2.getVersion"}, {"params", QJsonArray{tok}}},
                                           QJsonObject{{"methodName", "aria2.remove"}, {"params", QJsonArray{tok, gid}}},
                                           QJsonObject{{"methodName", "aria2.getVersion"}, {"params", QJsonArray{}}}}},
                               false)["result"].toArray();
        QCOMPARE(multi.size(), 3);
        QCOMPARE(multi[0][0]["version"].toString(), QStringLiteral("1.37.0"));
        QCOMPARE(multi[1][0].toString(), gid);
        QCOMPARE(multi[2]["code"].toInt(), 1);
        QVERIFY(!tm->task(*api::parseGid(gid)));
    }

    void aria2OverWebSocket()
    {
        QWebSocket ws;
        QSignalSpy connected(&ws, &QWebSocket::connected);
        QSignalSpy messages(&ws, &QWebSocket::textMessageReceived);
        ws.open(QUrl(QStringLiteral("ws://127.0.0.1:%1/jsonrpc").arg(server->port())));
        QVERIFY(connected.wait(5000));
        const QJsonObject req{{"jsonrpc", "2.0"}, {"id", 7}, {"method", "aria2.addUri"},
                              {"params", QJsonArray{"token:" + kToken, QJsonArray{"https://example.com/w.bin"}}}};
        ws.sendTextMessage(QString::fromUtf8(bytes(req)));
        QVERIFY(messages.wait(5000));
        const auto reply = QJsonDocument::fromJson(messages.takeFirst().at(0).toString().toUtf8()).object();
        QCOMPARE(reply["id"].toInt(), 7);
        const QString gid = reply["result"].toString();
        QCOMPARE(gid.size(), 16);

        tm->fire(TaskEvent::Kind::Completed, *api::parseGid(gid));
        QVERIFY(messages.wait(5000));
        const auto note = QJsonDocument::fromJson(messages.takeFirst().at(0).toString().toUtf8()).object();
        QCOMPARE(note["method"].toString(), QStringLiteral("aria2.onDownloadComplete"));
        QCOMPARE(note["params"][0]["gid"].toString(), gid);

        ws.sendTextMessage(QStringLiteral("{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"aria2.getGlobalStat\",\"params\":[]}"));
        QVERIFY(messages.wait(5000));
        const auto denied = QJsonDocument::fromJson(messages.takeFirst().at(0).toString().toUtf8()).object();
        QCOMPARE(denied["error"]["message"].toString(), QStringLiteral("Unauthorized"));
    }

    void mcpTools()
    {
        const auto init = mcp("initialize", {{"protocolVersion", "2025-03-26"}, {"capabilities", QJsonObject{}}});
        QCOMPARE(init["result"]["protocolVersion"].toString(), QStringLiteral("2025-03-26"));
        QVERIFY(init["result"]["capabilities"].toObject().contains("tools"));
        const auto notif = http("POST", "/mcp", R"({"jsonrpc":"2.0","method":"notifications/initialized"})");
        QCOMPARE(notif.status, 202);
        QCOMPARE(http("GET", "/mcp").status, 405);

        const auto tools = mcp("tools/list")["result"]["tools"].toArray();
        QStringList names;
        for (const QJsonValue t : tools) {
            names.append(t["name"].toString());
            QCOMPARE(t["inputSchema"]["type"].toString(), QStringLiteral("object"));
        }
        const QStringList expected{"download_add", "download_list", "download_get", "download_selection_list",
                                   "download_selection_resolve", "download_pause", "download_resume",
                                   "download_pause_all", "download_resume_all", "download_remove", "queue_list",
                                   "queue_update", "stats_get", "engine_list", "plugin_list"};
        QCOMPARE(names, expected);

        const auto added = tool("download_add", {{"url", "https://example.com/m.zip"}});
        QCOMPARE(added["isError"].toBool(), false);
        const QString id = added["structuredContent"]["tasks"][0]["id"].toString();
        QVERIFY(!id.isEmpty());
        QCOMPARE(tool("download_list")["structuredContent"]["items"].toArray().size(), 1);
        QVERIFY(tool("download_get", {{"taskId", id}})["structuredContent"]["pendingSelection"].isNull());
        QCOMPARE(tool("download_resume", {{"taskId", id}})["isError"].toBool(), false);
        QCOMPARE(tool("download_list", {{"state", "downloading"}})["structuredContent"]["items"].toArray().size(), 1);
        QCOMPARE(tool("download_get", {{"taskId", "999"}})["isError"].toBool(), true);

        const TaskId bt = seedSelectingTorrent();
        const auto pending = tool("download_selection_list")["structuredContent"]["items"].toArray();
        QCOMPARE(pending.size(), 1);
        const auto resolved = tool("download_selection_resolve",
                                   {{"taskId", QString::number(bt.value)}, {"requestId", "files"}, {"fileIndices", QJsonArray{}}});
        QCOMPARE(resolved["structuredContent"]["resolved"].toString(), QStringLiteral("files"));
        QCOMPARE(tm->lastSelection, (QList<qint32>{0, 1, 2}));

        QCOMPARE(tool("queue_update", {{"name", "default"}, {"maxActive", 5}})["structuredContent"]["maxActive"].toInt(), 5);
        QCOMPARE(tool("stats_get")["structuredContent"]["numTotal"].toInt(), 2);
        QCOMPARE(tool("engine_list")["structuredContent"]["items"].toArray().size(), 2);
        QCOMPARE(tool("download_pause_all")["isError"].toBool(), false);
        QCOMPARE(tool("download_remove", {{"taskId", id}})["isError"].toBool(), false);
        QCOMPARE(mcp("tools/call", {{"name", "rm_rf"}})["error"]["code"].toInt(), -32602);
        QCOMPARE(mcp("resources/list")["error"]["code"].toInt(), -32601);
    }

    void nativeFramingRoundTrip()
    {
        const QJsonObject msg{{"type", "ping"}, {"id", 3}, {"text", QStringLiteral("用 HX-IDM 下载")}};
        const QByteArray frame = api::encodeNativeMessage(msg);
        QCOMPARE(qFromUnaligned<quint32>(frame.constData()), quint32(frame.size() - 4));
        api::NativeMessageReader reader;
        reader.append(frame.left(3));
        QVERIFY(!reader.next());
        reader.append(frame.mid(3) + frame);
        QCOMPARE(*reader.next(), msg);
        QCOMPARE(*reader.next(), msg);
        QVERIFY(!reader.next() && !reader.failed());

        api::NativeMessageReader huge;
        QByteArray len(4, Qt::Uninitialized);
        qToUnaligned<quint32>(api::kMaxNativeMessage + 1, len.data());
        huge.append(len);
        QVERIFY(!huge.next() && huge.failed());

        QBuffer in, out;
        in.setData(frame + api::encodeNativeMessage({{"type", "echo"}}));
        in.open(QIODevice::ReadOnly);
        out.open(QIODevice::WriteOnly);
        QCOMPARE(api::runNativeHost(in, out, [](const QJsonObject &m) { return QJsonObject{{"got", m["type"]}}; }), 0);
        api::NativeMessageReader replies;
        replies.append(out.data());
        QCOMPARE(*replies.next(), (QJsonObject{{"got", "ping"}, {"id", 3}}));
        QCOMPARE(*replies.next(), (QJsonObject{{"got", "echo"}}));

        QVERIFY(api::isNativeMessagingLaunch({"hxidm", "--native-messaging"}));
        QVERIFY(api::isNativeMessagingLaunch({"hxidm", "chrome-extension://abcdef/", "--parent-window=0"}));
        QVERIFY(api::isNativeMessagingLaunch({"hxidm", "/home/u/.mozilla/native-messaging-hosts/org.hx.idm.json", "hx-idm@hengxin666"}));
        QVERIFY(!api::isNativeMessagingLaunch({"hxidm", "https://example.com/a.zip"}));
    }

    void nativeHostForwardsToRest()
    {
        const auto handler = api::restForwardingHandler(api::ApiClient(url(QString()), kToken));
        QCOMPARE(handler({{"type", "ping"}})["ok"].toBool(), true);
        const auto added = handler({{"type", "add"}, {"url", "https://example.com/n.bin"}, {"referer", "https://example.com/p"}});
        QVERIFY2(added["ok"].toBool(), bytes(added).constData());
        QCOMPARE(tm->tasks().first().spec.headers.value("Referer"), QStringLiteral("https://example.com/p"));
        const auto bad = api::restForwardingHandler(api::ApiClient(url(QString()), "wrong"))({{"type", "ping"}});
        QCOMPARE(bad["ok"].toBool(), false);
        QCOMPARE(handler({{"type", "nope"}})["ok"].toBool(), false);
    }

    void cliAgainstServer()
    {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("HXIDM_URL", url(QString()).toString());
        env.insert("HXIDM_TOKEN", kToken);
        const auto run = [&](const QStringList &args) {
            QProcess p;
            p.setProcessEnvironment(env);
            p.start(QStringLiteral(HXIDM_CLI_PATH), args);
            // The server lives on this thread: spin the event loop while the CLI talks to it.
            for (int i = 0; i < 500 && p.state() != QProcess::NotRunning; ++i)
                QTest::qWait(20);
            return std::pair{p.exitCode(), p.readAllStandardOutput() + p.readAllStandardError()};
        };
        QCOMPARE(run({"ping"}).first, 0);
        auto [code, text] = run({"add", "https://example.com/c1.bin", "--dir", "/tmp/c", "--queue", "default"});
        QVERIFY2(code == 0, text.constData());
        QCOMPARE(tm->tasks().first().spec.saveDir, QStringLiteral("/tmp/c"));
        const auto listed = run({"list", "--json"});
        QCOMPARE(QJsonDocument::fromJson(listed.second).array().size(), 1);
        QCOMPARE(run({"pause", "1"}).first, 0);
        QVERIFY(tm->tasks().first().state == TaskState::Paused);
        QCOMPARE(run({"remove", "42"}).first, 1);
        env.insert("HXIDM_TOKEN", "bad");
        QCOMPARE(run({"list"}).first, 3);
    }
};

QTEST_GUILESS_MAIN(TstApi)
#include "tst_api.moc"
