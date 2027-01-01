// REST add -> real core TaskManager -> in-test engine: autoSelect reaches core and decides whether it asks.
#include "../core/TestEngine.h"

#include <apiserver.h>
#include <core/core.h>

#include <QBuffer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace hxidm;
using namespace std::chrono_literals;

namespace {
const QString kToken = QStringLiteral("t0ken");
}

class TstApiCore : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> dir;   // fresh per test: the store would bring back the last test's tasks
    test::TestEngine engine;
    std::unique_ptr<core::TaskManagerImpl> tm;
    std::unique_ptr<api::ApiServer> server;
    QNetworkAccessManager nam;

    QJsonObject call(const QByteArray &verb, const QString &path, const QJsonObject &body = {}, int *status = nullptr)
    {
        QNetworkRequest req(QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(server->port()).arg(path)));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));
        req.setRawHeader("Authorization", "Bearer " + kToken.toUtf8());
        QBuffer buf;
        buf.setData(body.isEmpty() ? QByteArray() : QJsonDocument(body).toJson(QJsonDocument::Compact));
        buf.open(QIODevice::ReadOnly);
        QNetworkReply *reply = nam.sendCustomRequest(req, verb, &buf);
        QEventLoop loop;
        connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        loop.exec();
        if (status)
            *status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto o = QJsonDocument::fromJson(reply->readAll()).object();
        reply->deleteLater();
        return o;
    }
    // POST /api/v1/tasks for a two-file "torrent"; slow steps keep it in downloading while we look.
    QString add(const QJsonObject &extra)
    {
        QJsonObject body{{"url", "test://cdn/torrent"}, {"saveDir", dir->path()},
                         {"options", QJsonObject{{"select", true}, {"size", 1'000'000}, {"stepMs", 1000}}}};
        for (auto it = extra.begin(); it != extra.end(); ++it)
            body.insert(it.key(), it.value());
        int status = 0;
        const auto r = call("POST", "/api/v1/tasks", body, &status);
        [&] { QCOMPARE(status, 201); }();
        return r["tasks"].toArray().at(0)["id"].toString();
    }
    QString state(const QString &id) { return call("GET", "/api/v1/tasks/" + id)["state"].toString(); }

private slots:
    void init()
    {
        engine.stats = {};
        dir = std::make_unique<QTemporaryDir>();
        core::TaskManagerOptions o;
        o.dataDir = dir->path();
        o.pollInterval = 20ms;
        tm = core::makeTaskManagerImpl(std::move(o));
        tm->registry().addEngine(&engine);
        server = std::make_unique<api::ApiServer>(*tm, api::ApiServer::Config{.port = 0, .token = kToken});
        QVERIFY2(server->start(), qPrintable(server->errorString()));
    }
    void cleanup()
    {
        server.reset();
        tm.reset();
        dir.reset();
    }

    void omittedDownloadsEverything()
    {
        const QString id = add({});
        QTRY_COMPARE_WITH_TIMEOUT(state(id), QStringLiteral("downloading"), 10000);
        const auto t = call("GET", "/api/v1/tasks/" + id);
        QVERIFY(t["pendingSelection"].isNull());
        QCOMPARE(engine.stats.wantedCalls, (QList<QPair<int, bool>>{{0, true}, {1, true}}));
    }

    void explicitFalseAsks()
    {
        const QString id = add({{"autoSelect", false}});
        QTRY_COMPARE_WITH_TIMEOUT(state(id), QStringLiteral("selecting"), 10000);
        const auto pending = call("GET", "/api/v1/tasks/" + id)["pendingSelection"].toObject();
        QCOMPARE(pending["kind"].toString(), QStringLiteral("files"));   // not an HLS variant: a file pick
        QCOMPARE(pending["files"].toArray().size(), 2);
        int status = 0;
        call("POST", "/api/v1/tasks/" + id + "/selection", {{"fileIndices", QJsonArray{1}}}, &status);
        QCOMPARE(status, 200);
        QTRY_COMPARE_WITH_TIMEOUT(state(id), QStringLiteral("downloading"), 10000);
        QCOMPARE(engine.stats.wantedCalls, (QList<QPair<int, bool>>{{0, false}, {1, true}}));
    }

    void explicitTrueDownloadsEverything()
    {
        const QString id = add({{"autoSelect", true}});
        QTRY_COMPARE_WITH_TIMEOUT(state(id), QStringLiteral("downloading"), 10000);
        QCOMPARE(engine.stats.wantedCalls.size(), 2);
    }
};

QTEST_MAIN(TstApiCore)
#include "tst_api_core.moc"
