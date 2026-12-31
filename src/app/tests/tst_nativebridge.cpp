// NativeBridge: what `hxidm --native-messaging` does with the extension's messages. The round trip runs the real host
// loop on framed bytes against a real SingleInstance socket; the launch / fallback order uses fakes for the app.
#include "NativeBridge.h"

#include "../../../tests/api/faketaskmanager.h"

#include <QBuffer>
#include <QSignalSpy>
#include <QTest>
#include <QUuid>
#include <atomic>
#include <thread>

using namespace hxidm::app;
using hxidm::api::encodeNativeMessage;
using hxidm::api::NativeMessageReader;

namespace {
const QJsonObject kAdd{{"type", "add"},
                       {"id", 7},
                       {"url", "https://files.example/big.iso"},
                       {"referer", "https://files.example/"},
                       {"cookie", "session=fake-test-value"},
                       {"userAgent", "Mozilla/5.0 Firefox/162.0"},
                       {"fileName", "big.iso"},
                       {"size", 734003200}};

QList<QJsonObject> replies(const QByteArray &bytes)
{
    NativeMessageReader reader;
    reader.append(bytes);
    QList<QJsonObject> out;
    while (const auto m = reader.next())
        out.append(*m);
    return out;
}

struct Calls {
    int deliver = 0, launch = 0, rest = 0, slept = 0;
};

NativeBridgeDeps fakes(Calls &c, int answersAfter, bool canLaunch, bool withRest)
{
    NativeBridgeDeps d;
    d.deliver = [&c, answersAfter](const InstanceRequest &) { return ++c.deliver > answersAfter; };
    d.launch = [&c, canLaunch] { ++c.launch; return canLaunch; };
    d.sleep = [&c](int ms) { c.slept += ms; };
    if (withRest)
        d.rest = [&c](const QJsonObject &) { ++c.rest; return QJsonObject{{"ok", true}}; };
    d.launchWaitMs = 2000;
    d.pollMs = 250;
    return d;
}
} // namespace

class TstNativeBridge : public QObject {
    Q_OBJECT
private slots:
    void requestCarriesTasks()
    {
        InstanceRequest req;
        req.tasks.append(kAdd);
        const auto back = InstanceRequest::decode(req.encode());
        QVERIFY(back);
        QCOMPARE(*back, req);
        QVERIFY(!back->show && !back->hide && back->urls.isEmpty());   // a handoff never pops the window
    }

    void hostRoundTripReachesTheRunningInstance()
    {
        const QString name = QStringLiteral("hxidm-test-") + QUuid::createUuid().toString(QUuid::Id128);
        SingleInstance app(name);
        QVERIFY(app.listen());
        QSignalSpy got(&app, &SingleInstance::received);

        QByteArray output;
        std::atomic<int> code{-1};
        std::thread host([&] {   // the browser's child process: blocking reads and sends, no event loop
            QBuffer in, out(&output);
            in.setData(encodeNativeMessage({{"type", "ping"}, {"id", 1}}) + encodeNativeMessage(kAdd)
                       + encodeNativeMessage({{"type", "add"}, {"id", 8}, {"url", ""}}));
            in.open(QIODevice::ReadOnly);
            out.open(QIODevice::WriteOnly);
            code = hxidm::api::runNativeHost(
                in, out, nativeBridgeHandler({.deliver = [name](const InstanceRequest &r) { return SingleInstance::send(name, r); }}));
        });
        while (code < 0)   // the instance's socket is served by this thread's event loop
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        host.join();
        QCOMPARE(code.load(), 0);

        const auto r = replies(output);
        QCOMPARE(r.size(), 3);
        QCOMPARE(r[0].value("id").toInt(), 1);
        QVERIFY(r[0].value("ok").toBool() && r[0].value("running").toBool());
        QCOMPARE(r[1].value("id").toInt(), 7);
        QVERIFY(r[1].value("ok").toBool());
        QCOMPARE(r[1].value("via").toString(), QStringLiteral("instance"));
        QVERIFY(!r[2].value("ok").toBool());   // no url: refused by the host, nothing sent

        QTRY_COMPARE(got.size(), 2);   // the ping probe and the one add
        const auto req = got[1][0].value<InstanceRequest>();
        QCOMPARE(req.tasks.size(), 1);
        const QJsonObject task = req.tasks[0].toObject();
        QVERIFY(!task.contains("type") && !task.contains("id"));
        for (const char *key : {"url", "referer", "cookie", "userAgent", "fileName", "size"})
            QCOMPARE(task.value(QLatin1String(key)), kAdd.value(QLatin1String(key)));

        FakeTaskManager tasks;
        QCOMPARE(addHandedOffTasks(tasks, req.tasks), 1);
        const auto added = tasks.tasks();
        QCOMPARE(added.size(), 1);
        QCOMPARE(added[0].spec.source, kAdd.value("url").toString());
        QCOMPARE(added[0].spec.fileName, QStringLiteral("big.iso"));
        QCOMPARE(added[0].spec.headers.value("Cookie"), kAdd.value("cookie").toString());
        QCOMPARE(added[0].spec.headers.value("Referer"), kAdd.value("referer").toString());
        QCOMPARE(added[0].spec.headers.value("User-Agent"), kAdd.value("userAgent").toString());
    }

    void startsTheAppWhenNobodyAnswers()
    {
        Calls c;
        const auto reply = nativeBridgeHandler(fakes(c, 3, true, true))(kAdd);
        QVERIFY(reply.value("ok").toBool());
        QCOMPARE(reply.value("via").toString(), QStringLiteral("instance"));
        QCOMPARE(c.launch, 1);
        QCOMPARE(c.deliver, 4);
        QCOMPARE(c.slept, 750);
        QCOMPARE(c.rest, 0);
    }

    void fallsBackToRestThenToTheBrowser()
    {
        Calls c;
        auto reply = nativeBridgeHandler(fakes(c, 1000, true, true))(kAdd);
        QVERIFY(reply.value("ok").toBool());
        QCOMPARE(reply.value("via").toString(), QStringLiteral("rest"));
        QCOMPARE(c.slept, 2000);   // waited the whole launch window first

        Calls none;
        reply = nativeBridgeHandler(fakes(none, 1000, false, false))(kAdd);
        QVERIFY(!reply.value("ok").toBool());   // the extension gives the download back to Firefox
        QCOMPARE(none.slept, 0);
    }

    void pingNeverLaunches()
    {
        Calls c;
        const auto reply = nativeBridgeHandler(fakes(c, 1000, true, false))({{"type", "ping"}});
        QVERIFY(!reply.value("ok").toBool());
        QVERIFY(reply.value("host").toBool());
        QVERIFY(!reply.value("running").toBool());
        QCOMPARE(c.launch, 0);
    }

    void handedOffTasksSplitUrls()
    {
        FakeTaskManager tasks;
        const QJsonArray bodies{QJsonObject{{"urls", QJsonArray{"https://a.example/1.zip", "magnet:?xt=urn:btih:00", ""}},
                                            {"referer", "https://a.example/"}},
                                QJsonObject{{"url", "bad:x"}}};
        QCOMPARE(addHandedOffTasks(tasks, bodies), 2);
    }
};

QTEST_GUILESS_MAIN(TstNativeBridge)
#include "tst_nativebridge.moc"
