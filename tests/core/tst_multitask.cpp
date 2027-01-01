// A resolve with several files is one task that starts at once, reports every file's real bytes and lets files
// be dropped while it runs (in-test engine; tst_multihttp runs the same over the real http engine).
#include "TestEngine.h"

#include <core/MultiJob.h>
#include <core/core.h>

#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using namespace hxidm::core;
using namespace hxidm::test;
using namespace std::chrono_literals;

#define STATE(m, id) hxidm::stateName((m)->task(id) ? (m)->task(id)->state : TaskState::Failed)
#define S(x) hxidm::stateName(TaskState::x)

class TstMultiTask : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_engine.stats = {};
    }
    void cleanup() { m_dir.reset(); }
    void shareNamedByFolderStartsAtOnce();
    void shareWithoutFolder();
    void dropFileWhileRunning();
    void presetWantedFiles();
    void restartKeepsFiles();
    void acceleratorsPerFile();
    void pauseThenStartRuns();
    void queueWindowRequeueStaysQueued();
    void failedFileDoesNotStopOthers();
    void retickAfterCompletion();
    void segmentlessEngineShowsRealBytes();
    void unknownSizeTakesDoneBytes();
    void askWhenCallerWantsToPick();
    void oldSelectingTaskStillAsks();
    void presetKeepsVariantChoice();
    void connectionsSplitAcrossFiles();
    void budgetGoesToTheFilesStillMoving();
    void nextFileStartsDuringTheTail();
    void speedIsMeasuredOverAWindow();
    void nestedChoiceTakesEngineDefault();

private:
    std::unique_ptr<TaskManagerImpl> make(TaskManagerOptions o = {})
    {
        o.dataDir = m_dir->path();
        o.pollInterval = 20ms;
        o.resumeSaveInterval = 30ms;
        o.retryBase = 10ms;
        auto m = makeTaskManagerImpl(std::move(o));
        m->registry().addEngine(&m_engine);
        m->registry().addResolver(&m_resolver);
        return m;
    }
    std::unique_ptr<QTemporaryDir> m_dir;
    TestEngine m_engine;
    PageResolver m_resolver;
};

void TstMultiTask::shareNamedByFolderStartsAtOnce()
{
    m_resolver.items = {ResolvedItem{"这个不能人声音露出来/a.mp3", "test://cdn/a?size=100", 100},
                        ResolvedItem{"这个不能人声音露出来/b.mp3", "test://cdn/b?size=200", 200},
                        ResolvedItem{"这个不能人声音露出来/sub/c.mp3", "test://cdn/c?size=300", 300}};
    auto m = make();
    const TaskId id = m->add(spec("test://page.test/cotciGgIhO"));
    QCOMPARE(m->task(id)->displayName, QStringLiteral("cotciGgIhO"));
    QTRY_COMPARE_WITH_TIMEOUT(m->task(id)->displayName, QStringLiteral("这个不能人声音露出来"), 5000);
    QCOMPARE(m->tasks().size(), 1);
    QCOMPARE(m->task(id)->progress.total, 600);
    QCOMPARE(m->task(id)->files.size(), 3);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    const auto t = *m->task(id);
    QCOMPARE(t.engine, QStringLiteral("multi"));
    QCOMPARE(t.spec.source, QStringLiteral("test://page.test/cotciGgIhO"));   // the share stays the source
    QCOMPARE(t.progress.total, 600);
    QCOMPARE(t.progress.done, 600);
    QCOMPARE(t.files[2].path, QStringLiteral("这个不能人声音露出来/sub/c.mp3"));
    QCOMPARE(t.files[2].done, 300);
    QCOMPARE(m_engine.stats.created, 3);
    QCOMPARE(m_engine.stats.specs[2].saveDir, QStringLiteral("/tmp/这个不能人声音露出来/sub"));
    QCOMPARE(m_engine.stats.specs[2].fileName, QStringLiteral("c.mp3"));
    QCOMPARE(m_engine.stats.specs[0].source, QStringLiteral("test://cdn/a?size=100"));
    // One byte space: file after file, each file's range where its bytes are
    QCOMPARE(t.progress.segments.size(), 3);
    QCOMPARE(t.progress.segments[1].begin, 100);
    QCOMPARE(t.progress.segments[1].end, 300);
    QCOMPARE(t.progress.segments[2].begin, 300);
    QCOMPARE(t.progress.segments[2].end, 600);
    QCOMPARE(t.progress.map.levels, QByteArray(100, char(255)));
}

void TstMultiTask::shareWithoutFolder()
{
    m_resolver.items = {ResolvedItem{"x.mp4", "test://cdn/x?size=100", 100},
                        ResolvedItem{"y.mp4", "test://cdn/y?size=50", -1}};
    auto m = make();
    const TaskId id = m->add(spec("test://page.test/share"));
    QTRY_COMPARE_WITH_TIMEOUT(m->task(id)->displayName, QStringLiteral("x.mp4 等 2 个文件"), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m->task(id)->progress.total, 150);   // the engine told the size the resolver did not know
    QCOMPARE(m->task(id)->progress.done, 150);
    QCOMPARE(m_engine.stats.specs[0].saveDir, QStringLiteral("/tmp"));
}

void TstMultiTask::dropFileWhileRunning()
{
    m_resolver.items = {ResolvedItem{"F/a.bin", "test://cdn/a?size=3000", 3000},
                        ResolvedItem{"F/b.bin", "test://cdn/b?size=3000", 3000},
                        ResolvedItem{"F/c.bin", "test://cdn/c?size=3000", 3000}};
    m_engine.stats.chunk = 10;
    auto m = make();
    const TaskId id = m->add(spec("test://page.test/share"));
    QTRY_VERIFY_WITH_TIMEOUT(m->task(id)->progress.done > 0, 5000);
    QCOMPARE(STATE(m, id), S(Downloading));
    const auto mid = *m->task(id);
    QVERIFY(mid.progress.done < mid.progress.total);
    QVERIFY(mid.progress.map.cells > 0);
    m->setFileWanted(id, 1, false);
    QTRY_COMPARE_WITH_TIMEOUT(m->task(id)->progress.total, 6000, 2000);   // only wanted files count
    m_engine.stats.chunk = 500;
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    const auto t = *m->task(id);
    QCOMPARE(t.progress.done, 6000);
    QVERIFY(!t.files[1].wanted);
    QVERIFY(t.files[1].done < 3000);
    QCOMPARE(t.progress.segments.last().end, 6000);
}

void TstMultiTask::presetWantedFiles()
{
    m_resolver.items = {ResolvedItem{"a.bin", "test://cdn/a?size=10", 10},
                        ResolvedItem{"b.bin", "test://cdn/b?size=20", 20},
                        ResolvedItem{"c.bin", "test://cdn/c?size=30", 30}};
    auto m = make();
    auto s = spec("test://page.test/share");
    s.options.insert("wantedFiles", QVariantList{0, 2});   // ticked in the new-download dialog
    const TaskId id = m->add(s);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m_engine.stats.created, 2);
    QCOMPARE(m->task(id)->progress.total, 40);
    QVERIFY(!m->task(id)->files[1].wanted);
}

void TstMultiTask::restartKeepsFiles()
{
    m_resolver.items = {ResolvedItem{"F/a.bin", "test://cdn/a?size=400", 400},
                        ResolvedItem{"F/b.bin", "test://cdn/b?size=4000", 4000}};
    TaskId id;
    {
        auto m = make();
        m_engine.stats.chunk = 5;
        id = m->add(spec("test://page.test/share"));
        QTRY_VERIFY_WITH_TIMEOUT(m->task(id)->files.size() == 2 && m->task(id)->files[0].done == 400, 5000);
        m->setFileWanted(id, 0, false);   // a finished file can still be unticked; its bytes stay on disk
        QTest::qWait(60);
    }
    m_resolver.items.clear();   // a restart must not need the share again (links expire)
    m_engine.stats.chunk = 500;
    const int before = m_engine.stats.created;
    auto m = make();
    QCOMPARE(m->task(id)->files.size(), 2);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m_engine.stats.created, before + 1);   // only b runs again, from its saved state
    QVERIFY(m_engine.stats.resumes.last().toLongLong() > 0);
    QCOMPARE(m->task(id)->progress.total, 4000);
    QVERIFY(!m->task(id)->files[0].wanted);
}

void TstMultiTask::acceleratorsPerFile()
{
    m_resolver.items = {ResolvedItem{"F/a.bin", "test://cdn/a?size=10", 10},
                        ResolvedItem{"F/b.bin", "test://other/b?size=10", 10}};
    MirrorAccelerator acc(1);   // applies to test://cdn only
    auto m = make();
    m->registry().addAccelerator(&acc);
    const TaskId id = m->add(spec("test://page.test/share"));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m_engine.stats.created, 2);
    QCOMPARE(m_engine.stats.specs[0].mirrors, QStringList{"acc1"});
    QCOMPARE(m_engine.stats.specs[0].queue, QStringLiteral("default"));   // the accelerator's queue is ignored
    QCOMPARE(m_engine.stats.specs[0].fileName, QStringLiteral("a.bin"));
    QVERIFY(m_engine.stats.specs[1].mirrors.isEmpty());
    QVERIFY(m->task(id)->spec.mirrors.isEmpty());   // the share itself is not accelerated
}

void TstMultiTask::pauseThenStartRuns()
{
    m_resolver.items = {ResolvedItem{"F/a.bin", "test://cdn/a?size=100000", 100000},
                        ResolvedItem{"F/b.bin", "test://cdn/b?size=100000", 100000}};
    m_engine.stats.chunk = 10;
    auto m = make();
    const TaskId id = m->add(spec("test://page.test/share"));
    QTRY_VERIFY_WITH_TIMEOUT(m->task(id)->progress.done > 0, 5000);
    m->pause(id);
    QCOMPARE(STATE(m, id), S(Paused));
    QCOMPARE(m_engine.stats.running, 0);
    m->start(id);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Downloading), 5000);
    QTest::qWait(100);   // a late "paused" from the first pause must not stop it again
    QCOMPARE(STATE(m, id), S(Downloading));
    QCOMPARE(m_engine.stats.running, 2);
}

void TstMultiTask::queueWindowRequeueStaysQueued()
{
    QDateTime clock(QDate(2027, 1, 4), QTime(12, 0));
    TaskManagerOptions o;
    o.clock = [&] { return clock; };
    o.scheduleMaxWait = 10'000ms;
    m_resolver.items = {ResolvedItem{"F/a.bin", "test://cdn/a?size=100000", 100000},
                        ResolvedItem{"F/b.bin", "test://cdn/b?size=100000", 100000}};
    m_engine.stats.chunk = 10;
    auto m = make(o);
    m->setQueue({"night", 2, 0, "0 2 * * *", "0 7 * * *"});
    auto s = spec("test://page.test/share");
    s.queue = "night";
    const TaskId id = m->add(s);
    QTest::qWait(50);
    clock = QDateTime(QDate(2027, 1, 5), QTime(2, 0));
    m->tick();
    QTRY_VERIFY_WITH_TIMEOUT(m->task(id)->progress.done > 0, 5000);
    clock = QDateTime(QDate(2027, 1, 5), QTime(7, 0, 5));
    m->tick();
    QCOMPARE(STATE(m, id), S(Queued));
    QTest::qWait(100);
    QCOMPARE(STATE(m, id), S(Queued));   // not Paused: the next window starts it again
    QCOMPARE(m_engine.stats.running, 0);
    clock = QDateTime(QDate(2027, 1, 6), QTime(2, 0));
    m->tick();
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Downloading), 5000);
}

void TstMultiTask::failedFileDoesNotStopOthers()
{
    m_resolver.items = {ResolvedItem{"F/a.bin", "test://cdn/a?size=300", 300},
                        ResolvedItem{"F/b.bin", "test://cdn/b?size=300", 300},
                        ResolvedItem{"F/c.bin", "test://cdn/c?size=300", 300},
                        ResolvedItem{"F/d.bin", "test://cdn/d?size=3000", 3000}};
    m_engine.stats.failuresLeft["test://cdn/b?size=300"] = 1;
    auto m = make();
    auto s = spec("test://page.test/share");
    s.options.insert("retryable", false);   // stays failed until the user retries
    const TaskId id = m->add(s);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Failed), 5000);
    auto t = *m->task(id);
    QCOMPARE(t.error.message, QStringLiteral("F/b.bin：boom"));
    QCOMPARE(t.files[0].done, 300);
    QCOMPARE(t.files[2].done, 300);
    QCOMPARE(t.files[3].done, 3000);   // the rest went on
    QVERIFY(t.files[1].done < 300);
    QCOMPARE(m_engine.stats.created, 4);
    m->start(id);   // retry: only b runs again
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m_engine.stats.created, 5);
    QCOMPARE(m_engine.stats.specs.last().source, QStringLiteral("test://cdn/b?size=300"));
    QCOMPARE(m->task(id)->progress.done, 3900);
}

void TstMultiTask::retickAfterCompletion()
{
    m_resolver.items = {ResolvedItem{"F/a.bin", "test://cdn/a?size=100", 100},
                        ResolvedItem{"F/b.bin", "test://cdn/b?size=200", 200}};
    auto m = make();
    auto s = spec("test://page.test/share");
    s.options.insert("wantedFiles", QVariantList{0});
    const TaskId id = m->add(s);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m_engine.stats.created, 1);
    QTest::qWait(30);   // the finished job is released
    m->setFileWanted(id, 1, true);
    QCOMPARE(STATE(m, id), S(Queued));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m_engine.stats.created, 2);   // a is not fetched again
    QCOMPARE(m->task(id)->progress.done, 300);
    QCOMPARE(m->task(id)->files[1].done, 200);
    m->setFileWanted(id, 0, false);   // unticking a finished file changes nothing on disk
    m->setFileWanted(id, 0, true);    // and ticking it back needs no download
    QCOMPARE(STATE(m, id), S(Completed));
}

void TstMultiTask::segmentlessEngineShowsRealBytes()
{
    m_resolver.items = {ResolvedItem{"F/a.ts", "test://cdn/a?size=20000", 20000},
                        ResolvedItem{"F/b.ts", "test://cdn/b?size=20000", 20000}};
    m_engine.stats.chunk = 50;
    auto m = make();
    auto s = spec("test://page.test/share");
    s.options.insert("noSegments", true);
    const TaskId id = m->add(s);
    int samples = 0;
    while (STATE(m, id) != S(Completed) && samples < 500) {
        const auto t = *m->task(id);
        if (t.state == TaskState::Downloading && t.progress.done > 0) {
            qint64 sum = 0;
            for (const Segment &seg : t.progress.segments) {
                QVERIFY(seg.done <= seg.end - seg.begin);
                sum += seg.done;
            }
            QCOMPARE(sum, t.progress.done);   // the ranges hold exactly the bytes counted
            QVERIFY(t.progress.map.cells > 0);
            ++samples;
        }
        QTest::qWait(20);
    }
    QVERIFY(samples > 3);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m->task(id)->progress.map.levels, QByteArray(100, char(255)));
}

void TstMultiTask::unknownSizeTakesDoneBytes()
{
    m_resolver.items = {ResolvedItem{"F/a.bin", "test://cdn/a?size=100", -1},
                        ResolvedItem{"F/b.bin", "test://cdn/b?size=200", -1}};
    auto m = make();
    auto s = spec("test://page.test/share");
    s.options.insert("hideSize", true);
    const TaskId id = m->add(s);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    const auto t = *m->task(id);
    QCOMPARE(t.files[0].size, 100);
    QCOMPARE(t.files[1].size, 200);
    QCOMPARE(t.progress.total, 300);
    QCOMPARE(t.progress.done, 300);
}

void TstMultiTask::askWhenCallerWantsToPick()
{
    m_resolver.items = {ResolvedItem{"F/a.bin", "test://cdn/a?size=10", 10},
                        ResolvedItem{"F/b.bin", "test://cdn/b?size=20", 20},
                        ResolvedItem{"F/c.bin", "test://cdn/c?size=30", 30}};
    auto m = make();
    auto s = spec("test://page.test/share");
    s.options.insert("autoSelect", false);
    const TaskId id = m->add(s);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Selecting), 5000);
    QCOMPARE(m->task(id)->files.size(), 3);
    QCOMPARE(m_engine.stats.created, 0);
    m->pause(id);   // paused while asking: resuming asks again instead of fetching everything
    m->start(id);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Selecting), 5000);
    QCOMPARE(m_engine.stats.created, 0);
    m->resolveSelection(id, {0, 2});
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m_engine.stats.created, 2);
    const auto t = *m->task(id);
    QCOMPARE(t.engine, QStringLiteral("multi"));
    QCOMPARE(t.progress.total, 40);
    QVERIFY(!t.files[1].wanted);
    QCOMPARE(t.spec.options.value("wantedFiles").toList(), (QVariantList{0, 2}));
}

void TstMultiTask::oldSelectingTaskStillAsks()
{
    m_resolver.items = {ResolvedItem{"F/a.bin", "test://cdn/a?size=10", 10},
                        ResolvedItem{"F/b.bin", "test://cdn/b?size=20", 20}};
    TaskId id;
    {
        auto m = make();
        auto s = spec("test://page.test/share");
        s.options.insert("autoSelect", false);
        id = m->add(s);
        QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Selecting), 5000);
        // As saved by a build from before files started at once: no autoSelect option at all
        for (auto rec : m->store().loadTasks()) {
            rec.snapshot.spec.options.remove("autoSelect");
            rec.snapshot.spec.options.remove("autoSelectAll");
            rec.snapshot.spec.options.remove("variant");
            m->store().saveTask(rec);
        }
    }
    auto m = make();
    QCOMPARE(m->task(id)->spec.options.value("autoSelect"), QVariant(false));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Selecting), 5000);
    QCOMPARE(m_engine.stats.created, 0);
    m->resolveSelection(id, {1});
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m_engine.stats.created, 1);
}

void TstMultiTask::presetKeepsVariantChoice()
{
    auto m = make();
    auto s = spec("test://cdn/master.m3u8");
    s.options.insert("wantedFiles", QVariantList{2});   // a variant picked in the new-download dialog
    const TaskId id = m->add(s);
    QVERIFY(!m->task(id)->spec.options.contains("variant"));
    auto all = spec("test://cdn/master2.m3u8");
    QCOMPARE(m->task(m->add(all))->spec.options.value("variant").toString(), QStringLiteral("best"));
}

void TstMultiTask::connectionsSplitAcrossFiles()
{
    m_resolver.items = {ResolvedItem{"F/a.bin", "test://cdn/a?size=10", 10},
                        ResolvedItem{"F/b.bin", "test://cdn/b?size=10", 10}};
    auto m = make();
    auto s = spec("test://page.test/share");
    s.options.insert("maxConnections", 8);
    const TaskId id = m->add(s);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    // budget 8 x parallelFiles, both files move: half each, not 8 / kParallel
    QCOMPARE(m_engine.stats.specs[0].options.value("maxConnections").toInt(), 8 * MultiJob::kParallel / 2);
    QCOMPARE(m_engine.stats.specs[1].options.value("maxConnections").toInt(), 8 * MultiJob::kParallel / 2);
    QCOMPARE(m->task(id)->spec.options.value("maxConnections").toInt(), 8);
}

// Three small files finish fast; the large one left alone gets the whole budget (capped at 32 per file).
void TstMultiTask::budgetGoesToTheFilesStillMoving()
{
    const qint64 mib = 1024 * 1024;
    m_resolver.items = {ResolvedItem{"F/a.bin", QStringLiteral("test://cdn/a?size=%1").arg(mib), mib},
                        ResolvedItem{"F/b.bin", QStringLiteral("test://cdn/b?size=%1").arg(mib), mib},
                        ResolvedItem{"F/c.bin", QStringLiteral("test://cdn/c?size=%1").arg(mib), mib},
                        ResolvedItem{"F/d.bin", QStringLiteral("test://cdn/d?size=%1").arg(400 * mib), 400 * mib}};
    m_engine.stats.chunk = 256 * 1024;
    auto m = make();
    auto s = spec("test://page.test/share");
    s.options.insert("maxConnections", 4);
    const TaskId id = m->add(s);
    QTRY_VERIFY_WITH_TIMEOUT(m_engine.stats.specs.size() == 4, 5000);
    QCOMPARE(m_engine.stats.specs[0].options.value("maxConnections").toInt(), 4);   // 12 over 3 files
    QTRY_COMPARE_WITH_TIMEOUT(m_engine.stats.connections.value(QStringLiteral("test://cdn/d?size=%1").arg(400 * mib)),
                              12, 5000);
    QVERIFY(m_engine.stats.maxRunning <= 2 * MultiJob::kParallel);
    m->remove(id, false);
}

// One file at a time: the next file's job starts while the current one is in its last bytes, not after it.
void TstMultiTask::nextFileStartsDuringTheTail()
{
    const qint64 mib = 1024 * 1024;
    m_resolver.items = {ResolvedItem{"F/a.bin", QStringLiteral("test://cdn/a?size=%1").arg(16 * mib), 16 * mib},
                        ResolvedItem{"F/b.bin", QStringLiteral("test://cdn/b?size=%1").arg(16 * mib), 16 * mib},
                        ResolvedItem{"F/c.bin", QStringLiteral("test://cdn/c?size=%1").arg(16 * mib), 16 * mib}};
    m_engine.stats.chunk = 64 * 1024;
    auto m = make();
    auto s = spec("test://page.test/share");
    s.options.insert("parallelFiles", 1);
    const TaskId id = m->add(s);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 20000);
    QCOMPARE(m_engine.stats.created, 3);
    QCOMPARE(m_engine.stats.maxRunning, 2);   // one moving file plus the next one overlapping its tail
}

// The engine reports no speed (or a jumpy one); the task shows what the files moved over the last seconds and
// does not drop to zero when one file hands over to the next.
void TstMultiTask::speedIsMeasuredOverAWindow()
{
    const qint64 mib = 1024 * 1024;
    m_resolver.items.clear();
    for (int i = 0; i < 6; ++i)
        m_resolver.items.append(ResolvedItem{QStringLiteral("F/%1.bin").arg(i),
                                             QStringLiteral("test://cdn/%1?size=%2").arg(i).arg(2 * mib), 2 * mib});
    m_engine.stats.chunk = 16 * 1024;
    auto m = make();
    auto s = spec("test://page.test/share");
    s.options.insert("parallelFiles", 1);
    const TaskId id = m->add(s);
    QTRY_VERIFY_WITH_TIMEOUT(m->task(id)->progress.downSpeed > 0, 5000);
    QList<qint64> seen;
    while (STATE(m, id) == S(Downloading) && m->task(id)->progress.done < 9 * mib) {
        QTest::qWait(50);
        seen.append(m->task(id)->progress.downSpeed);
    }
    QVERIFY(seen.size() > 10);
    QList<qint64> sorted = seen;
    std::sort(sorted.begin(), sorted.end());
    const qint64 median = sorted[sorted.size() / 2];
    QVERIFY(median > 0);
    QVERIFY2(sorted.first() * 4 >= median, qPrintable(QStringLiteral("min %1 median %2").arg(sorted.first()).arg(median)));
    m->remove(id, false);
}

void TstMultiTask::nestedChoiceTakesEngineDefault()
{
    m_resolver.items = {ResolvedItem{"F/a.torrent", "test://cdn/a?size=10", 10},
                        ResolvedItem{"F/b.torrent", "test://cdn/b?size=10", 10}};
    auto m = make();
    auto s = spec("test://page.test/share");
    s.options.insert("select", true);   // each file's job asks which of its own files to fetch
    const TaskId id = m->add(s);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m_engine.stats.wantedCalls, (QList<QPair<int, bool>>{{0, true}, {1, true}, {0, true}, {1, true}}));
}

QTEST_GUILESS_MAIN(TstMultiTask)
#include "tst_multitask.moc"
