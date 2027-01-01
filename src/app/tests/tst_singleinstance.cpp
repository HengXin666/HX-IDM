// SingleInstance: a second launch's request reaches the running instance over the local socket, in order, and a
// dead socket left by a crashed instance does not block the next one.
#include "SingleInstance.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTest>
#include <QUuid>
#include <thread>

using namespace hxidm::app;

class TstSingleInstance : public QObject {
    Q_OBJECT
private slots:
    void requestRoundTrips()
    {
        const InstanceRequest req{.show = true, .hide = false, .urls = {"https://a.example/x.iso", "magnet:?xt=urn:btih:00"}};
        QCOMPARE(InstanceRequest::decode(req.encode()), std::optional(req));
        QVERIFY(!InstanceRequest::decode("not json"));
    }

    void twoClientsHandOffToTheRunningInstance()
    {
        const QString name = QStringLiteral("hxidm-test-") + QUuid::createUuid().toString(QUuid::Id128);
        QVERIFY(!SingleInstance::send(name, {}, 200));   // nobody listens yet: the caller becomes the instance
        SingleInstance first(name);
        QVERIFY(first.listen());
        SingleInstance second(name);
        QVERIFY(!second.listen());   // a live instance holds the name
        QSignalSpy got(&first, &SingleInstance::received);

        // The clients are other processes in real life: blocking sends from other threads, no event loop of theirs.
        bool okA = false, okB = false;
        std::thread a([&] { okA = SingleInstance::send(name, {.show = true}); });
        a.join();
        QTRY_COMPARE(got.size(), 1);
        std::thread b([&] { okB = SingleInstance::send(name, {.hide = false, .urls = {"https://a.example/y.iso"}}); });
        b.join();
        QTRY_COMPARE(got.size(), 2);
        QVERIFY(okA && okB);
        QCOMPARE(got[0][0].value<InstanceRequest>(), (InstanceRequest{.show = true}));
        QCOMPARE(got[1][0].value<InstanceRequest>().urls, QStringList{"https://a.example/y.iso"});
    }

    void staleSocketIsReplaced()
    {
        const QString name = QStringLiteral("hxidm-test-") + QUuid::createUuid().toString(QUuid::Id128);
        {
            QLocalServer crashed;   // listens, then goes away without anyone removing the socket file
            QVERIFY(crashed.listen(name));
            const QString path = crashed.fullServerName();
            crashed.close();
            QFile f(path);           // what a killed process leaves behind
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        SingleInstance next(name);
        QVERIFY(next.listen());
        QSignalSpy got(&next, &SingleInstance::received);
        std::thread c([&] { SingleInstance::send(name, {.show = true}); });
        c.join();
        QTRY_COMPARE(got.size(), 1);
    }
};

QTEST_GUILESS_MAIN(TstSingleInstance)
#include "tst_singleinstance.moc"
