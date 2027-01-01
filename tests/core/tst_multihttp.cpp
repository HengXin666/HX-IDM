// A multi-file share over the real http engine and real local servers: one task, live bytes and speed, and
// segments that are the engine's own byte ranges laid out file after file.
#include "../http/RangeServer.h"
#include "TestEngine.h"
#include "http.h"

#include <core/core.h>

#include <QDirIterator>
#include <QFile>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using namespace hxidm::core;
using namespace hxidm::test;
using namespace std::chrono_literals;

#define STATE(m, id) hxidm::stateName((m)->task(id) ? (m)->task(id)->state : TaskState::Failed)
#define S(x) hxidm::stateName(TaskState::x)

namespace {
QByteArray randomBytes(qint64 n, quint32 seed)
{
    QByteArray b(n, Qt::Uninitialized);
    QRandomGenerator gen(seed);
    gen.fillRange(reinterpret_cast<quint32 *>(b.data()), n / 4);
    return b;
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
} // namespace

class TstMultiHttp : public QObject {
    Q_OBJECT
private slots:
    void shareOverHttp();
    void clashingNamesGetTheirOwnFiles();
    void removeWithFilesLeavesNothing();
};

void TstMultiHttp::shareOverHttp()
{
    QTemporaryDir data, save;
    const QList<qint64> sizes{2 * 1024 * 1024, 1536 * 1024, 512 * 1024};
    std::vector<std::unique_ptr<RangeServer>> servers;
    PageResolver resolver;
    const QStringList titles{"Album/01.flac", "Album/02.flac", "Album/cover/front.jpg"};
    for (int i = 0; i < 3; ++i) {
        servers.push_back(std::make_unique<RangeServer>(randomBytes(sizes[i], 7 + i)));
        servers.back()->rateFor = [](qint64) { return 256 * 1024; };
        resolver.items.append(ResolvedItem{titles[i], servers.back()->url("/dl?id=opaque"), sizes[i]});
    }
    const qint64 total = sizes[0] + sizes[1] + sizes[2];

    TaskManagerOptions o;
    o.dataDir = data.path();
    o.pollInterval = 20ms;
    auto m = makeTaskManagerImpl(std::move(o));
    auto engine = http::makeEngine();
    m->registry().addEngine(engine.get());
    m->registry().addResolver(&resolver);
    TaskSpec s;
    s.source = "test://page.test/share";
    s.saveDir = save.path();
    const TaskId id = m->add(s);

    // Live: sampled while the three files are in flight
    bool sawSpeed = false, sawLaterFile = false, sawSplit = false;
    int maxSplit = 0;
    QTRY_VERIFY_WITH_TIMEOUT(m->task(id)->progress.done > 0, 10000);
    while (STATE(m, id) == S(Downloading)) {
        const auto t = *m->task(id);
        QCOMPARE(t.progress.total, total);
        qint64 segDone = 0;
        QList<int> perFile(3, 0);
        for (const Segment &seg : t.progress.segments) {
            const int file = seg.begin < sizes[0] ? 0 : seg.begin < sizes[0] + sizes[1] ? 1 : 2;
            const qint64 from = file == 0 ? 0 : file == 1 ? sizes[0] : sizes[0] + sizes[1];
            QVERIFY2(seg.begin >= from && seg.end <= from + sizes[file], "segment crosses a file boundary");
            QVERIFY(seg.done <= seg.end - seg.begin);
            segDone += seg.done;
            ++perFile[file];
            sawLaterFile = sawLaterFile || (file > 0 && seg.done > 0);
        }
        QCOMPARE(segDone, t.progress.done);   // the bar is exactly the bytes counted
        sawSplit = sawSplit || perFile[0] > 1;
        maxSplit = std::max(maxSplit, perFile[0]);
        sawSpeed = sawSpeed || t.progress.downSpeed > 0;
        QCOMPARE(t.progress.map.cells, 100);
        QTest::qWait(50);
    }
    QCOMPARE(STATE(m, id), S(Completed));
    QVERIFY(sawSpeed);
    QVERIFY(sawLaterFile);
    QVERIFY2(sawSplit, qPrintable(QString::number(maxSplit)));   // the engine's own parallel ranges inside one file

    const auto t = *m->task(id);
    QCOMPARE(t.progress.done, total);
    QCOMPARE(t.displayName, QStringLiteral("Album"));
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(t.files[i].done, sizes[i]);
        QVERIFY(readFile(save.filePath(titles[i])) == servers[i]->body);
    }
}

void TstMultiHttp::clashingNamesGetTheirOwnFiles()
{
    QTemporaryDir data, save;
    std::vector<std::unique_ptr<RangeServer>> servers;
    PageResolver resolver;
    // Same title twice (case apart), and two labels without an extension whose urls name nothing ("dl")
    const QStringList titles{"Album/01.flac", "Album/01.FLAC", "ep", "ep"};
    for (int i = 0; i < 4; ++i) {
        servers.push_back(std::make_unique<RangeServer>(randomBytes(256 * 1024, 40 + i)));
        servers.back()->rateFor = [](qint64) { return 512 * 1024; };
        resolver.items.append(ResolvedItem{titles[i], servers.back()->url(QStringLiteral("/dl?id=%1").arg(i)), -1});
    }
    QDir(save.path()).mkpath("Album");
    QFile old(save.filePath("Album/01.flac"));   // already on disk: the engine saves beside it
    QVERIFY(old.open(QIODevice::WriteOnly));
    old.write("old");
    old.close();

    TaskManagerOptions o;
    o.dataDir = data.path();
    o.pollInterval = 20ms;
    auto m = makeTaskManagerImpl(std::move(o));
    auto engine = http::makeEngine();
    m->registry().addEngine(engine.get());
    m->registry().addResolver(&resolver);
    TaskSpec s;
    s.source = "test://page.test/share";
    s.saveDir = save.path();
    const TaskId id = m->add(s);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 20000);

    const auto t = *m->task(id);
    QCOMPARE(t.files.size(), 4);
    QCOMPARE(t.files[0].path, QStringLiteral("Album/01 (1).flac"));   // the name the engine really wrote
    QCOMPARE(t.files[1].path, QStringLiteral("Album/01 (2).FLAC"));
    QCOMPARE(t.files[2].path, QStringLiteral("ep"));
    QCOMPARE(t.files[3].path, QStringLiteral("ep (2)"));
    for (int i = 0; i < 4; ++i)
        QVERIFY2(readFile(save.filePath(t.files[i].path)) == servers[i]->body, qPrintable(t.files[i].path));
    QCOMPARE(readFile(save.filePath("Album/01.flac")), QByteArray("old"));
    QCOMPARE(t.progress.done, 4 * 256 * 1024);
}

void TstMultiHttp::removeWithFilesLeavesNothing()
{
    QTemporaryDir data, save;
    std::vector<std::unique_ptr<RangeServer>> servers;
    PageResolver resolver;
    const QStringList titles{"Album/a.bin", "Album/sub/b.bin", "Album/c.bin"};
    for (int i = 0; i < 3; ++i) {
        servers.push_back(std::make_unique<RangeServer>(randomBytes(4 * 1024 * 1024, 60 + i)));
        servers.back()->rateFor = [](qint64) { return 64 * 1024; };
        resolver.items.append(ResolvedItem{titles[i], servers.back()->url("/dl"), 4 * 1024 * 1024});
    }
    auto engine = http::makeEngine();
    auto make = [&] {
        TaskManagerOptions o;
        o.dataDir = data.path();
        o.pollInterval = 20ms;
        auto m = makeTaskManagerImpl(std::move(o));
        m->registry().addEngine(engine.get());
        m->registry().addResolver(&resolver);
        return m;
    };
    TaskId id;
    {
        auto m = make();
        TaskSpec s;
        s.source = "test://page.test/share";
        s.saveDir = save.path();
        id = m->add(s);
        QTRY_VERIFY_WITH_TIMEOUT(m->task(id)->files.size() == 3 && m->task(id)->files[1].done > 0
                                     && m->task(id)->files[2].done > 0, 10000);
        m->setFileWanted(id, 1, false);   // its partial file stays, with no job behind it
        m->pause(id);
        QVERIFY(QFileInfo::exists(save.filePath("Album/sub/b.bin.hxidm")));
        QVERIFY(QFileInfo::exists(save.filePath("Album/a.bin.hxidm")));
    }
    auto m = make();   // after a restart no part has a job
    QCOMPARE(STATE(m, id), S(Paused));
    m->remove(id, true);
    QVERIFY(!m->task(id));
    QStringList left;
    for (QDirIterator it(save.path(), QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
                         QDirIterator::Subdirectories);
         it.hasNext();)
        left.append(it.next());
    QVERIFY2(left.isEmpty(), qPrintable(left.join(", ")));
}

QTEST_GUILESS_MAIN(TstMultiHttp)
#include "tst_multihttp.moc"
