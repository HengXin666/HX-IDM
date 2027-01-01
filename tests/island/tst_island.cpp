// IslandProvider on a private session bus: the island side is a fake org.hx.Island1 on its own connection, and
// Cards / Activate go through a third "client" connection, as HX-Island would call them.
#include "FakeTasks.h"

#include <island.h>

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using hxidm::island::IslandProvider;

class FakeIsland : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.hx.Island1")
public:
    QList<QJsonObject> pushed;

public slots:
    QString Push(const QString &cardJson)
    {
        pushed.append(QJsonDocument::fromJson(cardJson.toUtf8()).object());
        return QStringLiteral("push-%1").arg(pushed.size());
    }
};

class ChangedCounter : public QObject {
    Q_OBJECT
public:
    int n = 0;
public slots:
    void hit() { ++n; }
};

class TstIsland : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();
    void registersServiceName();
    void idleCardsEmpty();
    void activeCard();
    void failedAndSelectCards();
    void activatePauseAllRetryOpen();
    void changedCoalescing();
    void pushOnCompletionAndActivated();
    void noPushWhenOffOrNoIsland();
    void disableLeavesBus();

private:
    QJsonArray busCards();
    void busActivate(const QString &card, const QString &action);
    void islandActivated(const QString &card, const QString &action);
    void startIsland();
    void stopIsland();

    QDBusConnection m_client{QString()};
    QDBusConnection m_islandBus{QString()};
    std::unique_ptr<test::FakeTasks> m_tasks;
    std::unique_ptr<IslandProvider> m_provider;
    std::unique_ptr<FakeIsland> m_island;
    QList<QUrl> m_opened;
};

void TstIsland::initTestCase()
{
    m_client = QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("client"));
    m_islandBus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("island"));
    QVERIFY2(m_client.isConnected(), "run under dbus-run-session");
}

void TstIsland::init()
{
    m_tasks = std::make_unique<test::FakeTasks>();
    m_provider = std::make_unique<IslandProvider>(*m_tasks);
    m_provider->setUrlOpener([this](const QUrl &u) { m_opened.append(u); });
    m_opened.clear();
    QVERIFY(m_provider->registerOnBus());
}

void TstIsland::cleanup()
{
    m_provider.reset();
    m_tasks.reset();
    stopIsland();
}

void TstIsland::startIsland()
{
    m_island = std::make_unique<FakeIsland>();
    QVERIFY(m_islandBus.registerObject(QStringLiteral("/org/hx/Island1"), m_island.get(),
                                       QDBusConnection::ExportAllSlots));
    QVERIFY(m_islandBus.registerService(QStringLiteral("org.hx.Island1")));
}

void TstIsland::stopIsland()
{
    if (!m_island)
        return;
    m_islandBus.unregisterService(QStringLiteral("org.hx.Island1"));
    m_islandBus.unregisterObject(QStringLiteral("/org/hx/Island1"));
    m_island.reset();
}

QJsonArray TstIsland::busCards()
{
    const QDBusMessage call = QDBusMessage::createMethodCall(QLatin1String(island::kServiceName),
                                                             QLatin1String(island::kObjectPath),
                                                             QStringLiteral("org.hx.Island1.Provider"),
                                                             QStringLiteral("Cards"));
    const QDBusMessage reply = m_client.call(call, QDBus::BlockWithGui);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() != 1)
        return QJsonArray{QStringLiteral("error: ") + reply.errorMessage()};
    return QJsonDocument::fromJson(reply.arguments().first().toString().toUtf8()).array();
}

void TstIsland::busActivate(const QString &card, const QString &action)
{
    QDBusMessage call = QDBusMessage::createMethodCall(QLatin1String(island::kServiceName),
                                                       QLatin1String(island::kObjectPath),
                                                       QStringLiteral("org.hx.Island1.Provider"),
                                                       QStringLiteral("Activate"));
    call << card << action;
    const QDBusMessage reply = m_client.call(call, QDBus::BlockWithGui);
    QCOMPARE(reply.type(), QDBusMessage::ReplyMessage);
}

void TstIsland::islandActivated(const QString &card, const QString &action)
{
    QDBusMessage sig = QDBusMessage::createSignal(QStringLiteral("/org/hx/Island1"), QStringLiteral("org.hx.Island1"),
                                                  QStringLiteral("Activated"));
    sig << card << action;
    QVERIFY(m_islandBus.send(sig));
}

static QStringList actionIds(const QJsonObject &card)
{
    QStringList ids;
    for (const auto &a : card[QStringLiteral("actions")].toArray())
        ids << a.toObject()[QStringLiteral("id")].toString();
    return ids;
}

void TstIsland::registersServiceName()
{
    QVERIFY(m_client.interface()->isServiceRegistered(QLatin1String(island::kServiceName)));
    QVERIFY(m_provider->isRegistered());
}

void TstIsland::idleCardsEmpty()
{
    QCOMPARE(busCards(), QJsonArray());
    m_tasks->put(1, TaskState::Paused, QStringLiteral("a.iso"), 10, 100);
    m_tasks->put(2, TaskState::Completed, QStringLiteral("b.iso"), 100, 100);
    QCOMPARE(busCards(), QJsonArray());
}

void TstIsland::activeCard()
{
    m_tasks->put(1, TaskState::Downloading, QStringLiteral("ubuntu.iso"), 25, 100, 2 * 1024 * 1024);
    QJsonArray cards = busCards();
    QCOMPARE(cards.size(), 1);
    QJsonObject c = cards.first().toObject();
    QCOMPARE(c[QStringLiteral("id")].toString(), QStringLiteral("active"));
    QCOMPARE(c[QStringLiteral("kind")].toString(), QStringLiteral("progress"));
    QCOMPARE(c[QStringLiteral("title")].toString(), QStringLiteral("HX-IDM 下载中 1 个"));
    QCOMPARE(c[QStringLiteral("subtitle")].toString(), QStringLiteral("ubuntu.iso"));
    QCOMPARE(c[QStringLiteral("value")].toString(), QStringLiteral("↓ 2.0 MB/s  ↑ 0 B/s"));
    QCOMPARE(c[QStringLiteral("progress")].toDouble(), 0.25);
    QCOMPARE(c[QStringLiteral("urgency")].toInt(), 1);
    QCOMPARE(c[QStringLiteral("icon")].toString(), QStringLiteral("download"));
    QCOMPARE(c[QStringLiteral("openApp")].toString(), QStringLiteral("hxidm --show"));
    QVERIFY(c[QStringLiteral("active")].toBool());
    QVERIFY(c[QStringLiteral("updatedAt")].toDouble() > 0);
    QCOMPARE(actionIds(c), (QStringList{QStringLiteral("pause_all"), QStringLiteral("open")}));

    m_tasks->put(2, TaskState::Downloading, QStringLiteral("fast.bin"), 75, 100, 8 * 1024 * 1024);
    m_tasks->put(3, TaskState::Downloading, QStringLiteral("stream"), 0, -1, 0);   // unknown size: not in progress
    c = busCards().first().toObject();
    QCOMPARE(c[QStringLiteral("title")].toString(), QStringLiteral("HX-IDM 下载中 3 个"));
    QCOMPARE(c[QStringLiteral("subtitle")].toString(), QStringLiteral("fast.bin + 另外 2 个"));
    QCOMPARE(c[QStringLiteral("progress")].toDouble(), 0.5);
}

void TstIsland::failedAndSelectCards()
{
    m_tasks->put(1, TaskState::Failed, QStringLiteral("x.zip")).error.message = QStringLiteral("HTTP 404");
    m_tasks->put(2, TaskState::Selecting, QStringLiteral("magnet"));
    const QJsonArray cards = busCards();
    QCOMPARE(cards.size(), 2);
    const QJsonObject select = cards[0].toObject(), failed = cards[1].toObject();
    QCOMPARE(select[QStringLiteral("id")].toString(), QStringLiteral("select"));
    QCOMPARE(select[QStringLiteral("urgency")].toInt(), 2);
    QCOMPARE(actionIds(select), QStringList{QStringLiteral("open")});
    QCOMPARE(failed[QStringLiteral("id")].toString(), QStringLiteral("failed"));
    QCOMPARE(failed[QStringLiteral("urgency")].toInt(), 2);
    QCOMPARE(failed[QStringLiteral("subtitle")].toString(), QStringLiteral("x.zip: HTTP 404"));
    QCOMPARE(actionIds(failed), (QStringList{QStringLiteral("retry"), QStringLiteral("open")}));
}

void TstIsland::activatePauseAllRetryOpen()
{
    m_tasks->put(1, TaskState::Downloading, QStringLiteral("a"), 1, 10, 100);
    m_tasks->put(2, TaskState::Failed, QStringLiteral("b"));
    QSignalSpy show(m_provider.get(), &IslandProvider::showRequested);

    busActivate(QStringLiteral("active"), QStringLiteral("pause_all"));
    QCOMPARE(m_tasks->pauseAllCalls, 1);
    busActivate(QStringLiteral("failed"), QStringLiteral("retry"));
    QCOMPARE(m_tasks->started, QList<TaskId>{TaskId{2}});
    QCOMPARE(busCards(), QJsonArray());   // paused + queued: nothing to show

    busActivate(QStringLiteral("select"), QStringLiteral("open"));
    QCOMPARE(show.count(), 1);
}

void TstIsland::changedCoalescing()
{
    QSignalSpy changed(m_provider.get(), &IslandProvider::changed);
    ChangedCounter bus;
    QVERIFY(m_client.connect(QLatin1String(island::kServiceName), QLatin1String(island::kObjectPath),
                             QStringLiteral("org.hx.Island1.Provider"), QStringLiteral("Changed"), &bus,
                             SLOT(hit())));

    m_tasks->put(1, TaskState::Downloading, QStringLiteral("a"), 0, 1000, 1024);
    QCOMPARE(changed.count(), 1);                  // structural: immediately

    for (int i = 1; i <= 20; ++i) {                // 2 s of 10 Hz speed ticks
        m_tasks->table[TaskId{1}].progress.done = i * 10;
        m_tasks->setSpeed(1, 1024 * (i + 1));
        QTest::qWait(100);
    }
    QTest::qWait(1100);
    const int speedEmits = changed.count() - 1;
    QVERIFY2(speedEmits >= 2 && speedEmits <= 3, qPrintable(QString::number(speedEmits)));

    const int before = changed.count();
    for (int i = 0; i < 5; ++i)                    // same values: nothing changed, nothing sent
        m_tasks->setSpeed(1, 1024 * 21);
    QTest::qWait(1200);
    QCOMPARE(changed.count(), before);

    m_tasks->setState(1, TaskState::Paused);       // structural: immediately, card gone
    QCOMPARE(changed.count(), before + 1);
    for (int i = 0; i < 5; ++i)                    // idle ticks: no timer, no Changed
        m_tasks->setState(1, TaskState::Paused);
    QTest::qWait(1200);
    QCOMPARE(changed.count(), before + 1);
    QTRY_COMPARE(bus.n, changed.count());          // every Qt signal went out as D-Bus Changed
}

void TstIsland::pushOnCompletionAndActivated()
{
    startIsland();
    QTemporaryDir dir;
    TaskSnapshot t;
    t.id = TaskId{7};
    t.state = TaskState::Completed;
    t.displayName = QStringLiteral("song.flac");
    t.spec.saveDir = dir.path();
    t.files = {FileEntry{0, QStringLiteral("song.flac"), 10, 10}};
    emit m_tasks->event(TaskEvent{TaskEvent::Kind::Completed, t});
    QTRY_COMPARE(m_island->pushed.size(), 1);
    const QJsonObject card = m_island->pushed.first();
    QCOMPARE(card[QStringLiteral("title")].toString(), QStringLiteral("下载完成"));
    QCOMPARE(card[QStringLiteral("subtitle")].toString(), QStringLiteral("song.flac"));
    QCOMPARE(card[QStringLiteral("ttlMs")].toInt(), 8000);
    QCOMPARE(actionIds(card), (QStringList{QStringLiteral("open_folder"), QStringLiteral("open_file")}));

    QTest::qWait(50);   // the Push reply carries the island's card id
    islandActivated(QStringLiteral("push-1"), QStringLiteral("open_folder"));
    QTRY_COMPARE(m_opened.size(), 1);
    QCOMPARE(m_opened.first(), QUrl::fromLocalFile(QDir(dir.path()).absolutePath()));

    emit m_tasks->event(TaskEvent{TaskEvent::Kind::Completed, t});
    QTRY_COMPARE(m_island->pushed.size(), 2);
    QTest::qWait(50);
    islandActivated(QStringLiteral("push-2"), QStringLiteral("open_file"));
    QTRY_COMPARE(m_opened.size(), 2);
    QCOMPARE(m_opened.last(), QUrl::fromLocalFile(QDir(dir.path()).filePath(QStringLiteral("song.flac"))));

    islandActivated(QStringLiteral("push-1"), QStringLiteral("open_file"));   // already handled: ignored
    QTest::qWait(200);
    QCOMPARE(m_opened.size(), 2);
}

void TstIsland::noPushWhenOffOrNoIsland()
{
    TaskSnapshot t;
    t.id = TaskId{8};
    t.displayName = QStringLiteral("x");
    emit m_tasks->event(TaskEvent{TaskEvent::Kind::Completed, t});   // no island on the bus: silent
    QTest::qWait(200);

    startIsland();
    m_provider->setNotifyOnComplete(false);
    emit m_tasks->event(TaskEvent{TaskEvent::Kind::Completed, t});
    QTest::qWait(200);
    QCOMPARE(m_island->pushed.size(), 0);
}

void TstIsland::disableLeavesBus()
{
    m_provider->setEnabled(false);
    QVERIFY(!m_client.interface()->isServiceRegistered(QLatin1String(island::kServiceName)));
    m_provider->setEnabled(true);
    QVERIFY(m_client.interface()->isServiceRegistered(QLatin1String(island::kServiceName)));
}

QTEST_GUILESS_MAIN(TstIsland)
#include "tst_island.moc"
