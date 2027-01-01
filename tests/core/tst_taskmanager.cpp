// TaskManager end to end with a small in-test engine ("test://" sources, timer-driven progress,
// real Bandwidth, real SQLite store in a temp dir).
#include "TestEngine.h"

#include <core/core.h>

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace hxidm;
using namespace hxidm::core;
using namespace std::chrono_literals;

using namespace hxidm::test;

class TstTaskManager : public QObject {
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void addRunsToCompletion();
    void maxActivePerQueue();
    void resolverSingleItemRewrites();
    void resolverPriorityBeatsRegistrationOrder();
    void engineSelection();
    void engineSelectionOnRequest();
    void acceleratorsByPriority();
    void retryWithBackoff();
    void retryGivesUp();
    void noEngineFails();
    void pauseResumeAndRemove();
    void scheduleWithInjectedClock();
    void queueSpeedLimit();
    void restartRestores();
    void coalescedChanges();
    void idleRunsNoTimer();
    void cronArmsOneShotAtNextFire();

private:
    std::unique_ptr<TaskManagerImpl> make(TaskManagerOptions o = {})
    {
        o.dataDir = m_dir->path();
        if (o.pollInterval == 250ms)
            o.pollInterval = 20ms;
        o.retryBase = 10ms;
        auto m = makeTaskManagerImpl(std::move(o));
        m->registry().addEngine(&m_engine);
        m->registry().addHook(&m_hook);
        return m;
    }
    std::unique_ptr<QTemporaryDir> m_dir;
    TestEngine m_engine;
    RecordingHook m_hook;
};

// QCOMPARE on TaskState itself trips over ADL on hxidm::toString (returns QString); compare names.
#define STATE(m, id) hxidm::stateName((m)->task(id) ? (m)->task(id)->state : TaskState::Failed)
#define S(x) hxidm::stateName(TaskState::x)

void TstTaskManager::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    m_engine.stats = {};
    m_hook.kinds.clear();
}

void TstTaskManager::cleanup() { m_dir.reset(); }

void TstTaskManager::addRunsToCompletion()
{
    auto m = make();
    QSignalSpy added(m.get(), &TaskManager::taskAdded);
    QSignalSpy events(m.get(), &TaskManager::event);
    const TaskId id = m->add(spec("test://cdn/file.bin"));
    QVERIFY(id.valid());
    QCOMPARE(added.size(), 1);
    QCOMPARE(m->task(id)->displayName, QStringLiteral("file.bin"));
    QCOMPARE(STATE(m, id), S(Queued));   // pipeline is async
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m->task(id)->engine, QStringLiteral("test"));
    QCOMPARE(m->task(id)->progress.done, 500);
    QVERIFY(m->task(id)->finishedAt.isValid());
    using K = TaskEvent::Kind;
    QCOMPARE(m_hook.kinds, (QList<K>{K::Added, K::Started, K::Completed}));
    QCOMPARE(events.size(), 3);
}

void TstTaskManager::maxActivePerQueue()
{
    auto m = make();
    m->setQueue({"one", 1, 0, {}, {}});
    QList<TaskId> ids;
    for (int i = 0; i < 3; ++i) {
        auto s = spec(QStringLiteral("test://cdn/%1").arg(i), 300);
        s.queue = "one";
        ids.append(m->add(s));
    }
    QTRY_VERIFY_WITH_TIMEOUT(std::ranges::all_of(ids, [&](TaskId id) { return STATE(m, id) == S(Completed); }),
                             10000);
    QCOMPARE(m_engine.stats.maxRunning, 1);
    QCOMPARE(m_engine.stats.created, 3);
}

void TstTaskManager::resolverSingleItemRewrites()
{
    PageResolver r;
    r.items = {ResolvedItem{"Movie.mp4", "test://cdn/movie", 400, {{"Referer", "test://page.test/"}}}};
    auto m = make();
    m->registry().addResolver(&r);
    const TaskId id = m->add(spec("test://page.test/watch?v=1"));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    const auto t = *m->task(id);
    QCOMPARE(t.spec.source, QStringLiteral("test://cdn/movie"));
    QCOMPARE(t.spec.headers.value("Referer"), QStringLiteral("test://page.test/"));
    QCOMPARE(t.displayName, QStringLiteral("Movie.mp4"));

    r.items = {ResolvedItem{"Show/S1/Ep 1.mp4", "test://cdn/ep1", 400}};   // one file inside a shared folder
    const TaskId nested = m->add(spec("test://page.test/watch?v=2"));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, nested), S(Completed), 5000);
    QCOMPARE(m->task(nested)->displayName, QStringLiteral("Ep 1.mp4"));
    QCOMPARE(m->task(nested)->spec.saveDir, QStringLiteral("/tmp/Show/S1"));
    QCOMPARE(m->task(nested)->spec.fileName, QStringLiteral("Ep 1.mp4"));
}

// A catch-all resolver registered first (a page sniffer found before a site plugin) must not win (#28)
void TstTaskManager::resolverPriorityBeatsRegistrationOrder()
{
    PageResolver sniffer;
    sniffer.prio = -100;
    sniffer.items = {ResolvedItem{"page - a.mp4", "test://cdn/wrong", 400}};
    PageResolver site;
    site.items = {ResolvedItem{"a.mp4", "test://cdn/right", 400}};
    auto m = make();
    m->registry().addResolver(&sniffer);
    m->registry().addResolver(&site);
    const auto order = m->registry().resolversFor(QUrl("test://page.test/share"));
    QCOMPARE(order, (QList<Resolver *>{&site, &sniffer}));
    const TaskId id = m->add(spec("test://page.test/share"));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m->task(id)->spec.source, QStringLiteral("test://cdn/right"));

    site.items.clear();   // the site resolver declines: the catch-all still gets its turn
    const TaskId fallback = m->add(spec("test://page.test/other"));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, fallback), S(Completed), 5000);
    QCOMPARE(m->task(fallback)->spec.source, QStringLiteral("test://cdn/wrong"));
}

void TstTaskManager::engineSelection()
{
    // Default: no stop at Selecting; every file the engine offers is wanted and the job goes on
    auto m = make();
    auto s = spec("test://cdn/torrent");
    s.options.insert("select", true);
    const TaskId id = m->add(s);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);   // nobody answered a selection
    QCOMPARE(m_engine.stats.wantedCalls, (QList<QPair<int, bool>>{{0, true}, {1, true}}));
    QCOMPARE(m->task(id)->files.size(), 2);
    QCOMPARE(m->task(id)->spec.options.value("variant").toString(), QStringLiteral("best"));
    QCOMPARE(m->task(id)->spec.options.value("autoSelectAll").toBool(), true);
}

void TstTaskManager::engineSelectionOnRequest()
{
    auto m = make();
    auto s = spec("test://cdn/torrent");
    s.options.insert("select", true);
    s.options.insert("autoSelect", false);
    const TaskId id = m->add(s);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Selecting), 5000);
    QVERIFY(!m->task(id)->spec.options.contains("autoSelectAll"));
    QCOMPARE(m->task(id)->files.size(), 2);
    m->resolveSelection(id, {1});
    QCOMPARE(m_engine.stats.wantedCalls, (QList<QPair<int, bool>>{{0, false}, {1, true}}));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
}

void TstTaskManager::acceleratorsByPriority()
{
    MirrorAccelerator low(1), high(5);
    auto m = make();
    m->registry().addAccelerator(&low);
    m->registry().addAccelerator(&high);
    const TaskId id = m->add(spec("test://cdn/x"));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m->task(id)->spec.mirrors, (QStringList{"acc5", "acc1"}));
    QCOMPARE(m->task(id)->spec.queue, QStringLiteral("default"));
}

void TstTaskManager::retryWithBackoff()
{
    auto m = make();
    m_engine.stats.failuresLeft["test://cdn/flaky"] = 2;
    const TaskId id = m->add(spec("test://cdn/flaky"));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m_engine.stats.created, 3);
    QCOMPARE(m_hook.kinds.count(TaskEvent::Kind::Failed), 2);
    QVERIFY(m_engine.stats.resumes[1].toLongLong() >= 250);   // retry resumes from the saved blob
    QCOMPARE(m->task(id)->error.kind, TaskError::Kind::None);
}

void TstTaskManager::retryGivesUp()
{
    TaskManagerOptions o;
    o.maxRetries = 2;
    auto m = make(o);
    m_engine.stats.failuresLeft["test://cdn/bad"] = 100;
    m_engine.stats.failuresLeft["test://cdn/fatal"] = 100;
    const TaskId id = m->add(spec("test://cdn/bad"));
    auto fatal = spec("test://cdn/fatal");
    fatal.options.insert("retryable", false);
    const TaskId fatalId = m->add(fatal);
    QTRY_COMPARE_WITH_TIMEOUT(m_engine.stats.created, 4, 5000);
    QTest::qWait(200);
    QCOMPARE(m_engine.stats.created, 4);   // bad: 1 + 2 retries, fatal: 1
    QCOMPARE(STATE(m, id), S(Failed));
    QCOMPARE(STATE(m, fatalId), S(Failed));
    m->start(id);   // manual start resets the budget
    QTRY_COMPARE_WITH_TIMEOUT(m_engine.stats.created, 7, 5000);
}

void TstTaskManager::noEngineFails()
{
    auto m = make();
    const TaskId id = m->add(spec("ed2k://|file|x.bin|10|0123456789ABCDEF0123456789ABCDEF|/"));
    QCOMPARE(m->task(id)->displayName, QStringLiteral("x.bin"));
    QCOMPARE(m->task(id)->progress.total, 10);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Failed), 5000);
    QCOMPARE(m->task(id)->error.kind, TaskError::Kind::Protocol);
}

void TstTaskManager::pauseResumeAndRemove()
{
    auto m = make();
    const TaskId id = m->add(spec("test://cdn/long", 1'000'000));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Downloading), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(m->task(id)->progress.done > 0, 5000);
    m->pause(id);
    QCOMPARE(STATE(m, id), S(Paused));
    QCOMPARE(m_engine.stats.running, 0);
    m->start(id);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Downloading), 5000);
    QCOMPARE(m_engine.stats.created, 1);   // the paused job is reused
    QSignalSpy removed(m.get(), &TaskManager::taskRemoved);
    m->remove(id, true);
    QCOMPARE(removed.size(), 1);
    QCOMPARE(m_engine.stats.cancels, QList<bool>{true});
    QVERIFY(!m->task(id));
    QVERIFY(m->store().loadTasks().isEmpty());
    QCOMPARE(m_hook.kinds.last(), TaskEvent::Kind::Removed);
}

void TstTaskManager::scheduleWithInjectedClock()
{
    QDateTime clock = QDateTime(QDate(2027, 1, 4), QTime(12, 0));
    TaskManagerOptions o;
    o.clock = [&] { return clock; };
    o.scheduleMaxWait = 10'000ms;   // ticks driven by the test
    auto m = make(o);
    m->setQueue({"night", 2, 0, "0 2 * * *", "0 7 * * *"});
    auto s = spec("test://cdn/nightly", 1'000'000);
    s.queue = "night";
    const TaskId id = m->add(s);
    QTest::qWait(50);
    m->tick();
    QCOMPARE(STATE(m, id), S(Queued));
    clock = QDateTime(QDate(2027, 1, 5), QTime(2, 0));
    m->tick();
    QCOMPARE(STATE(m, id), S(Downloading));
    clock = QDateTime(QDate(2027, 1, 5), QTime(7, 0, 5));
    m->tick();
    QCOMPARE(STATE(m, id), S(Queued));   // stop window requeues the active task
    QCOMPARE(m_engine.stats.running, 0);
}

void TstTaskManager::queueSpeedLimit()
{
    auto m = make();
    m->setQueue({"slow", 3, 1000, {}, {}});
    auto s = spec("test://cdn/s", 1'000'000);
    s.queue = "slow";
    const TaskId id = m->add(s);
    m->pause(id);
    QVERIFY(m->bandwidthImpl().acquire(id, 1'000'000) <= 1000);
    m->moveToQueue(id, "default");
    QCOMPARE(m->bandwidthImpl().acquire(id, 1'000'000), 1'000'000);
    QCOMPARE(m->queues().size(), 2);
}

void TstTaskManager::restartRestores()
{
    TaskId running, paused;
    {
        TaskManagerOptions o;
        o.resumeSaveInterval = 30ms;
        auto m = make(o);
        running = m->add(spec("test://cdn/big", 2000));
        paused = m->add(spec("test://cdn/held", 2000));
        m->pause(paused);
        m_engine.stats.chunk = 1;   // crawl so it is mid-download when we stop
        QTRY_VERIFY_WITH_TIMEOUT(m->task(running)->progress.done > 10, 5000);
        QTest::qWait(60);
    }
    QCOMPARE(m_engine.stats.running, 0);
    m_engine.stats.chunk = 100;
    auto m = make();
    QCOMPARE(STATE(m, running), S(Queued));
    QCOMPARE(STATE(m, paused), S(Paused));
    QVERIFY(m->task(running)->progress.done > 10);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, running), S(Completed), 5000);
    QVERIFY(m_engine.stats.resumes.last().toLongLong() > 10);
    QCOMPARE(STATE(m, paused), S(Paused));
    const TaskId next = m->add(spec("test://cdn/new"));
    QVERIFY(next.value > paused.value);
}

void TstTaskManager::coalescedChanges()
{
    TaskManagerOptions o;
    o.pollInterval = 100ms;
    auto m = make(o);
    m_engine.stats.chunk = 10;
    auto s = spec("test://cdn/many", 600);   // ~60 steps of 5 ms
    s.options.insert("stepMs", 5);
    const TaskId id = m->add(s);
    QSignalSpy changed(m.get(), &TaskManager::taskChanged);
    QElapsedTimer timer;
    timer.start();
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QTest::qWait(150);
    const qint64 allowed = timer.elapsed() / 100 + 2;
    QVERIFY2(changed.size() <= allowed, qPrintable(QStringLiteral("%1 > %2").arg(changed.size()).arg(allowed)));
    QVERIFY(changed.size() >= 2);
}

namespace {
QStringList activeTimers(QObject &o)
{
    QStringList out;
    for (QTimer *t : o.findChildren<QTimer *>())
        if (t->isActive())
            out.append(QStringLiteral("%1ms%2").arg(t->interval()).arg(t->isSingleShot() ? " single" : ""));
    return out;
}
} // namespace

void TstTaskManager::idleRunsNoTimer()
{
    auto m = make();
    QTest::qWait(30);
    QCOMPARE(activeTimers(*m), QStringList());   // restored, nothing to do: nothing ticks
    const TaskId id = m->add(spec("test://cdn/a", 300));
    QTRY_VERIFY(!activeTimers(*m).isEmpty());   // poll + resume saves while the job runs
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(activeTimers(*m), QStringList(), 2000);
    m->pause(m->add(spec("test://cdn/b", 1'000'000)));
    QTRY_COMPARE_WITH_TIMEOUT(activeTimers(*m), QStringList(), 2000);   // a paused job does not keep the poll
    QVERIFY(!m->nextDue());
}

void TstTaskManager::cronArmsOneShotAtNextFire()
{
    QDateTime clock = QDateTime(QDate(2027, 1, 4), QTime(12, 0, 30));
    TaskManagerOptions o;
    o.clock = [&] { return clock; };
    auto m = make(o);
    m->setQueue({"night", 2, 0, "15 12 * * *", "0 7 * * *"});
    QTRY_VERIFY(!activeTimers(*m).isEmpty());
    QCOMPARE(*m->nextDue(), QDateTime(QDate(2027, 1, 4), QTime(12, 15)));
    const auto timers = m->findChildren<QTimer *>();
    const auto it = std::find_if(timers.begin(), timers.end(), [](QTimer *t) { return t->isActive(); });
    QVERIFY((*it)->isSingleShot());
    QVERIFY(std::abs((*it)->remainingTime() - 14 * 60'000 - 30'000) < 2000);
    QCOMPARE(activeTimers(*m).size(), 1);   // only the one-shot, no poll
}

QTEST_GUILESS_MAIN(TstTaskManager)
#include "tst_taskmanager.moc"
