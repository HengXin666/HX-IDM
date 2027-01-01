// IslandProvider on a private session bus (the test starts its own dbus-daemon): the island side is a fake
// org.hx.Island1 on its own connection, and Cards / Activate go through a third "client" connection, as HX-Island
// would call them. Timings keep wide margins: ctest runs this on a busy 2-CPU box.
#include "FakeTasks.h"

#include <cards.h>
#include <island.h>

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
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
    void selectionAnsweredInOneTurnNeverNags();
    void selectCardAfterGrace();
    void preselectedWaitsLonger();
    void etaFormat();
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
    QVERIFY2(m_client.isConnected(), "no session bus (dbus-daemon missing?)");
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
    constexpr qint64 MiB = 1024 * 1024;
    m_tasks->put(1, TaskState::Downloading, QStringLiteral("ubuntu.iso"), 25 * MiB, 100 * MiB, 2 * MiB);
    QJsonArray cards = busCards();
    QCOMPARE(cards.size(), 1);
    QJsonObject c = cards.first().toObject();
    QCOMPARE(c[QStringLiteral("id")].toString(), QStringLiteral("active"));
    QCOMPARE(c[QStringLiteral("kind")].toString(), QStringLiteral("progress"));
    QCOMPARE(c[QStringLiteral("title")].toString(), QStringLiteral("下载中 1 个 · 25%"));
    QCOMPARE(c[QStringLiteral("subtitle")].toString(), QStringLiteral("ubuntu.iso · 剩余 38 秒"));
    QCOMPARE(c[QStringLiteral("value")].toString(), QStringLiteral("↓ 2.0 MB/s"));   // no upload: no ↑
    QCOMPARE(c[QStringLiteral("progress")].toDouble(), 0.25);
    QCOMPARE(c[QStringLiteral("urgency")].toInt(), 1);
    QCOMPARE(c[QStringLiteral("icon")].toString(), QStringLiteral("download"));
    QCOMPARE(c[QStringLiteral("openApp")].toString(), QStringLiteral("hxidm --show"));
    QVERIFY(c[QStringLiteral("active")].toBool());
    QVERIFY(c[QStringLiteral("updatedAt")].toDouble() > 0);
    QCOMPARE(actionIds(c), (QStringList{QStringLiteral("pause_all"), QStringLiteral("open")}));

    // Aggregate over every transfer: summed speed, count, overall percent of the sized ones
    m_tasks->put(2, TaskState::Downloading, QStringLiteral("fast.bin"), 75 * MiB, 100 * MiB, 8 * MiB);
    c = busCards().first().toObject();
    QCOMPARE(c[QStringLiteral("title")].toString(), QStringLiteral("下载中 2 个 · 50%"));
    QCOMPARE(c[QStringLiteral("subtitle")].toString(), QStringLiteral("fast.bin + 另外 1 个 · 剩余 10 秒"));
    QCOMPARE(c[QStringLiteral("value")].toString(), QStringLiteral("↓ 10.0 MB/s"));

    // Unknown size: no percent, bar or ETA that bytes cannot back; real downloaded bytes instead
    m_tasks->put(3, TaskState::Downloading, QStringLiteral("stream"), 3 * MiB, -1, 0);
    m_tasks->put(4, TaskState::Seeding, QStringLiteral("seed"), 1, 1).progress.upSpeed = 512;
    m_tasks->setSpeed(4, 0);
    c = busCards().first().toObject();
    QCOMPARE(c[QStringLiteral("title")].toString(), QStringLiteral("下载中 3 个"));
    QCOMPARE(c[QStringLiteral("subtitle")].toString(), QStringLiteral("fast.bin + 另外 2 个 · 已下载 103.0 MB"));
    QCOMPARE(c[QStringLiteral("value")].toString(), QStringLiteral("↓ 10.0 MB/s  ↑ 512 B/s"));
    QCOMPARE(c[QStringLiteral("progress")].toDouble(), -1.0);

    m_tasks->put(1, TaskState::Downloading, QStringLiteral("ubuntu.iso"), 100 * MiB - 1, 100 * MiB, 2 * MiB);
    m_tasks->remove(TaskId{2}, false);
    m_tasks->remove(TaskId{3}, false);
    c = busCards().first().toObject();
    QCOMPARE(c[QStringLiteral("title")].toString(), QStringLiteral("下载中 1 个 · 99%"));   // never 100% early
}

void TstIsland::failedAndSelectCards()
{
    m_provider->setSelectGrace(3000, 30000);
    m_tasks->put(1, TaskState::Failed, QStringLiteral("x.zip")).error.message = QStringLiteral("HTTP 404");
    m_tasks->put(2, TaskState::Selecting, QStringLiteral("magnet"));
    QCOMPARE(busCards().size(), 1);   // the selection is still young
    QTRY_COMPARE_WITH_TIMEOUT(busCards().size(), 2, 15000);
    const QJsonArray cards = busCards();
    const QJsonObject select = cards[0].toObject(), failed = cards[1].toObject();
    QCOMPARE(select[QStringLiteral("id")].toString(), QStringLiteral("select"));
    QCOMPARE(select[QStringLiteral("title")].toString(), QStringLiteral("需要你确认下载内容"));
    QCOMPARE(select[QStringLiteral("urgency")].toInt(), 2);
    QCOMPARE(actionIds(select), QStringList{QStringLiteral("open")});
    QCOMPARE(failed[QStringLiteral("id")].toString(), QStringLiteral("failed"));
    QCOMPARE(failed[QStringLiteral("urgency")].toInt(), 2);
    QCOMPARE(failed[QStringLiteral("subtitle")].toString(), QStringLiteral("x.zip: HTTP 404"));
    QCOMPARE(actionIds(failed), (QStringList{QStringLiteral("retry"), QStringLiteral("open")}));

    m_tasks->put(3, TaskState::Selecting, QStringLiteral("share"));
    QTRY_COMPARE_WITH_TIMEOUT(busCards().first().toObject()[QStringLiteral("title")].toString(),
                              QStringLiteral("2 个任务需要你确认下载内容"), 15000);
}

// The app answers a previewed selection on the next event-loop turn: no Changed may ever carry a select card
void TstIsland::selectionAnsweredInOneTurnNeverNags()
{
    QStringList seen;
    connect(m_provider.get(), &IslandProvider::changed, this,
            [&] { seen << m_provider->cardsJson(); });
    for (std::uint64_t id = 1; id <= 3; ++id) {
        m_tasks->put(id, TaskState::Selecting, QStringLiteral("qfile %1").arg(id));
        QTimer::singleShot(0, m_tasks.get(), [this, id] { m_tasks->setState(id, TaskState::Queued); });
    }
    QTest::qWait(IslandProvider::kSelectGraceMs + 500);
    for (const QString &json : seen)
        QVERIFY2(!json.contains(QLatin1String("\"select\"")), qPrintable(json));
    QCOMPARE(busCards(), QJsonArray());
}

void TstIsland::selectCardAfterGrace()
{
    QSignalSpy changed(m_provider.get(), &IslandProvider::changed);
    QElapsedTimer clock;
    clock.start();
    m_tasks->put(1, TaskState::Selecting, QStringLiteral("magnet"));
    QCOMPARE(changed.count(), 0);      // nothing to show yet, nothing sent
    QCOMPARE(busCards(), QJsonArray());
    QTRY_COMPARE_WITH_TIMEOUT(changed.count(), 1, IslandProvider::kSelectGraceMs + 8000);   // the grace timer fires
    QVERIFY2(clock.elapsed() >= IslandProvider::kSelectGraceMs - 50, qPrintable(QString::number(clock.elapsed())));
    QCOMPARE(busCards().first().toObject()[QStringLiteral("id")].toString(), QStringLiteral("select"));

    m_tasks->setState(1, TaskState::Downloading);   // answered: card gone at once
    QCOMPARE(changed.count(), 2);
    QVERIFY(!busCards().first().toObject()[QStringLiteral("id")].toString().startsWith(QLatin1String("select")));

    // A provider started while a task already waits shows it at once
    m_tasks->setState(1, TaskState::Selecting);
    IslandProvider late(*m_tasks);
    QVERIFY(late.cardsJson().contains(QLatin1String("\"select\"")));
}

void TstIsland::preselectedWaitsLonger()
{
    constexpr int kPreGrace = 6000;
    m_provider->setSelectGrace(200, kPreGrace);
    QElapsedTimer clock;
    clock.start();
    TaskSnapshot &t = m_tasks->table[TaskId{1}];
    t.spec.options.insert(QStringLiteral("wantedFiles"), QVariantList{0, 2});   // core's preset pick
    m_tasks->put(1, TaskState::Selecting, QStringLiteral("picked in dialog"));
    m_tasks->put(2, TaskState::Selecting, QStringLiteral("magnet"));
    QTRY_VERIFY_WITH_TIMEOUT(!busCards().isEmpty(), 10000);
    const QString first = busCards().first().toObject()[QStringLiteral("subtitle")].toString();
    if (clock.elapsed() < kPreGrace - 500)   // the runner was not too slow to tell the two graces apart
        QCOMPARE(first, QStringLiteral("magnet"));
    QTRY_COMPARE_WITH_TIMEOUT(busCards().first().toObject()[QStringLiteral("subtitle")].toString(),
                              QStringLiteral("picked in dialog + 另外 1 个"), kPreGrace + 10000);   // safety net
    QVERIFY(clock.elapsed() >= kPreGrace - 50);
}

void TstIsland::etaFormat()
{
    QCOMPARE(island::formatEta(0), QStringLiteral("1 秒"));
    QCOMPARE(island::formatEta(38), QStringLiteral("38 秒"));
    QCOMPARE(island::formatEta(125), QStringLiteral("3 分钟"));
    QCOMPARE(island::formatEta(3600), QStringLiteral("1 小时"));
    QCOMPARE(island::formatEta(4800), QStringLiteral("1 小时 20 分"));
    QCOMPARE(island::formatEta(90000), QStringLiteral("2 天"));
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

    QElapsedTimer clock;
    clock.start();
    for (int i = 1; i <= 20; ++i) {                // ~2 s of 10 Hz speed ticks
        m_tasks->table[TaskId{1}].progress.done = i * 10;
        m_tasks->setSpeed(1, 1024 * (i + 1));
        QTest::qWait(100);
    }
    QTest::qWait(1100);
    // At most one speed-only Changed per interval, however long a busy runner stretched the ticks
    const int speedEmits = changed.count() - 1;
    const int allowed = int(clock.elapsed() / IslandProvider::kChangedIntervalMs) + 1;
    QVERIFY2(speedEmits >= 1 && speedEmits <= allowed && speedEmits < 20,
             qPrintable(QStringLiteral("%1 emits in %2 ms").arg(speedEmits).arg(clock.elapsed())));

    const int before = changed.count();
    for (int i = 0; i < 5; ++i)                    // same values: nothing changed, nothing sent
        m_tasks->setSpeed(1, 1024 * 21);
    QTest::qWait(1500);
    QCOMPARE(changed.count(), before);

    m_tasks->setState(1, TaskState::Paused);       // structural: immediately, card gone
    QCOMPARE(changed.count(), before + 1);
    for (int i = 0; i < 5; ++i)                    // idle ticks: no timer, no Changed
        m_tasks->setState(1, TaskState::Paused);
    QTest::qWait(1500);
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

    QTest::qWait(200);   // the Push reply carries the island's card id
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

// Own dbus-daemon, so the test runs alone (no dbus-run-session) and never touches the desktop's session bus.
int main(int argc, char **argv)
{
    QProcess daemon;
    daemon.start(QStringLiteral(HXIDM_DBUS_DAEMON),
                 {QStringLiteral("--session"), QStringLiteral("--nofork"), QStringLiteral("--print-address=1")});
    if (!daemon.waitForStarted(10000) || !daemon.waitForReadyRead(10000)) {
        qCritical("cannot start %s", HXIDM_DBUS_DAEMON);
        return 1;
    }
    qputenv("DBUS_SESSION_BUS_ADDRESS", daemon.readLine().trimmed());
    int rc = 0;
    {
        QCoreApplication app(argc, argv);
        TstIsland tc;
        QTEST_SET_MAIN_SOURCE_PATH
        rc = QTest::qExec(&tc, argc, argv);
    }
    daemon.terminate();
    daemon.waitForFinished(5000);
    return rc;
}
#include "tst_island.moc"
