// bt engine against a real local swarm and a local HTTP web seed. No peer discovery: peers are given directly.
#include "RangeServer.h"
#include "Swarm.h"

#include "BtJob.h"
#include "PieceMap.h"
#include "bt.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <libtorrent/read_resume_data.hpp>

using namespace hxidm;

namespace {

const QList<PayloadFile> kMulti = {
    {QStringLiteral("multi/a.bin"), 300 * 1024},
    {QStringLiteral("multi/sub/b.bin"), 200 * 1024 + 123},
    {QStringLiteral("multi/c.txt"), 5000},
};

int indexOf(const QList<FileEntry> &files, const QString &suffix)
{
    for (const FileEntry &f : files)
        if (f.path.endsWith(suffix))
            return f.index;
    return -1;
}

QList<TaskState> states(const QSignalSpy &spy)
{
    QList<TaskState> out;
    for (const QList<QVariant> &args : spy)
        out << args.at(0).value<TaskState>();
    return out;
}

} // namespace

class TestBt : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qRegisterMetaType<TaskState>(); qRegisterMetaType<QList<FileEntry>>(); qRegisterMetaType<TaskError>(); }
    void scoresSources();
    void downsamplesPieces();
    void downloadsTorrentFileAndSeeds();
    void magnetMetadataThenSelection();
    void pauseResumeAcrossJobs();
    void webSeedFromFetchedTorrentUrl();
};

void TestBt::scoresSources()
{
    QTemporaryDir dir;
    auto engine = bt::makeEngine(dir.path(), localEngineSettings());
    QCOMPARE(engine->id(), QStringLiteral("bt"));
    TaskSpec s;
    s.source = QStringLiteral("magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567");
    QCOMPARE(engine->score(s), 100);
    s.source = QStringLiteral("/tmp/x.torrent");
    QCOMPARE(engine->score(s), 100);
    s.source = QStringLiteral("https://example.org/linux.iso.torrent?x=1");
    QCOMPARE(engine->score(s), 90);
    s.source = QStringLiteral("https://example.org/linux.iso");
    QCOMPARE(engine->score(s), 0);
}

void TestBt::downsamplesPieces()
{
    lt::typed_bitfield<lt::piece_index_t> bits(1000, false);
    for (int i = 0; i < 500; ++i)
        bits.set_bit(lt::piece_index_t(i));
    const ProgressMap m = bt::downsample(bits);
    QCOMPARE(m.cells, 200);
    QCOMPARE(quint8(m.levels.at(0)), quint8(255));
    QCOMPARE(quint8(m.levels.at(199)), quint8(0));
    QCOMPARE(bt::downsample(lt::typed_bitfield<lt::piece_index_t>(7, true)).cells, 7);
}

void TestBt::downloadsTorrentFileAndSeeds()
{
    QTemporaryDir dir;
    Swarm swarm(dir.path(), QStringLiteral("multi"), kMulti);
    swarm.seed();
    auto engine = bt::makeEngine(dir.filePath(QStringLiteral("state")), localEngineSettings());
    JobContext ctx;
    ctx.id = TaskId{1};
    ctx.spec.source = swarm.torrentPath();
    ctx.spec.saveDir = dir.filePath(QStringLiteral("dl"));
    ctx.spec.options = {{QStringLiteral("autoSelectAll"), true},
                        {QStringLiteral("peers"), QStringLiteral("127.0.0.1:%1").arg(swarm.port())}};
    auto job = engine->createJob(ctx);
    QSignalSpy meta(job.get(), &Job::metadataReady);
    QSignalSpy select(job.get(), &Job::selectionRequired);
    QSignalSpy done(job.get(), &Job::finished);
    QSignalSpy state(job.get(), &Job::stateChanged);
    job->start();
    QCOMPARE(meta.count(), 1);
    QCOMPARE(meta.at(0).at(0).toString(), QStringLiteral("multi"));
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 15000);
    QCOMPARE(select.count(), 0);
    for (const PayloadFile &f : kMulti)
        QVERIFY2(sameBytes(QDir(ctx.spec.saveDir).filePath(f.path), swarm.bytes(f.path)), qPrintable(f.path));
    QTRY_VERIFY(job->progress().done == job->progress().total);
    const TaskProgress p = job->progress();
    QCOMPARE(p.total, 300 * 1024 + 200 * 1024 + 123 + 5000);
    QVERIFY(p.map.cells > 0 && p.map.cells <= 200);
    QCOMPARE(quint8(p.map.levels.at(0)), quint8(255));
    QCOMPARE(job->files().size(), 3);
    QVERIFY(states(state).last() == TaskState::Seeding);   // default seedRatio 1.0, nothing uploaded yet
}

void TestBt::magnetMetadataThenSelection()
{
    QTemporaryDir dir;
    Swarm swarm(dir.path(), QStringLiteral("multi"), kMulti);
    swarm.seed();
    auto engine = bt::makeEngine(dir.filePath(QStringLiteral("state")), localEngineSettings());
    JobContext ctx;
    ctx.id = TaskId{2};
    ctx.spec.source = swarm.magnet();
    ctx.spec.saveDir = dir.filePath(QStringLiteral("dl"));
    ctx.spec.options = {{QStringLiteral("seedRatio"), 0}};
    auto job = engine->createJob(ctx);
    QSignalSpy state(job.get(), &Job::stateChanged);
    QSignalSpy select(job.get(), &Job::selectionRequired);
    QSignalSpy done(job.get(), &Job::finished);
    QSignalSpy failed(job.get(), &Job::failed);
    job->start();
    if (!failed.isEmpty())
        QFAIL(qPrintable(failed.at(0).at(0).value<TaskError>().message));
    QVERIFY(states(state).value(0) == TaskState::Resolving);
    QTRY_COMPARE_WITH_TIMEOUT(select.count(), 1, 15000);
    const auto options = select.at(0).at(0).value<QList<FileEntry>>();
    QCOMPARE(options.size(), 3);
    const int skip = indexOf(options, QStringLiteral("b.bin"));
    QVERIFY(skip >= 0);
    job->setFileWanted(skip, false);
    job->start();
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 15000);
    QVERIFY(states(state).last() == TaskState::Completed);
    const QDir out(ctx.spec.saveDir);
    QVERIFY(sameBytes(out.filePath(kMulti[0].path), swarm.bytes(kMulti[0].path)));
    QVERIFY(sameBytes(out.filePath(kMulti[2].path), swarm.bytes(kMulti[2].path)));
    QVERIFY(!sameBytes(out.filePath(kMulti[1].path), swarm.bytes(kMulti[1].path)));
    QVERIFY(!job->files().at(skip).wanted);
    QVERIFY(job->progress().total < 300 * 1024 + 200 * 1024 + 5000);
}

void TestBt::pauseResumeAcrossJobs()
{
    QTemporaryDir dir;
    const QList<PayloadFile> big = {{QStringLiteral("big.bin"), 2 * 1024 * 1024}};
    Swarm swarm(dir.path(), QStringLiteral("big.bin"), big);
    swarm.seed();
    auto engine = bt::makeEngine(dir.filePath(QStringLiteral("state")), localEngineSettings());
    JobContext ctx;
    ctx.id = TaskId{3};
    ctx.spec.source = swarm.torrentPath();
    ctx.spec.saveDir = dir.filePath(QStringLiteral("dl"));
    ctx.spec.options = {{QStringLiteral("seedRatio"), 0}, {QStringLiteral("downloadLimit"), 256 * 1024},
                        {QStringLiteral("peers"), QStringLiteral("127.0.0.1:%1").arg(swarm.port())}};
    auto first = engine->createJob(ctx);
    first->start();
    QTRY_VERIFY_WITH_TIMEOUT(first->progress().done > 256 * 1024, 15000);
    QSignalSpy saved(first.get(), SIGNAL(resumeDataSaved()));
    first->pause();
    QTRY_VERIFY_WITH_TIMEOUT(saved.count() > 0, 5000);
    const qint64 doneAtPause = first->progress().done;
    QVERIFY(doneAtPause < 2 * 1024 * 1024);
    ctx.resumeState = first->saveState();
    first.reset();

    lt::error_code ec;
    const auto resumed = lt::read_resume_data(ctx.resumeState, ec);
    QVERIFY(!ec);
    QVERIFY(resumed.have_pieces.count() > 0);

    ctx.spec.options.remove(QStringLiteral("downloadLimit"));
    auto second = engine->createJob(ctx);
    QSignalSpy meta(second.get(), &Job::metadataReady);
    QSignalSpy done(second.get(), &Job::finished);
    second->start();
    QTRY_COMPARE_WITH_TIMEOUT(meta.count(), 1, 15000);   // the blob carries the info dict
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 15000);
    QVERIFY(sameBytes(QDir(ctx.spec.saveDir).filePath(QStringLiteral("big.bin")), swarm.bytes(QStringLiteral("big.bin"))));
}

void TestBt::webSeedFromFetchedTorrentUrl()
{
    QTemporaryDir dir;
    const QList<PayloadFile> one = {{QStringLiteral("single.bin"), 512 * 1024 + 77}};
    Swarm swarm(dir.path(), QStringLiteral("single.bin"), one);   // not seeded: the web seed is the only source
    RangeServer http;
    http.serve(QStringLiteral("/single.torrent"), swarm.torrentPath());
    http.serve(QStringLiteral("/files/single.bin"), QDir(swarm.seedDir()).filePath(QStringLiteral("single.bin")));
    auto engine = bt::makeEngine(dir.filePath(QStringLiteral("state")), localEngineSettings());
    JobContext ctx;
    ctx.id = TaskId{4};
    ctx.spec.source = http.url(QStringLiteral("/single.torrent"));
    ctx.spec.saveDir = dir.filePath(QStringLiteral("dl"));
    ctx.spec.mirrors = {http.url(QStringLiteral("/files/single.bin"))};
    ctx.spec.options = {{QStringLiteral("seedRatio"), 0}};
    QCOMPARE(engine->score(ctx.spec), 90);
    auto job = engine->createJob(ctx);
    QSignalSpy done(job.get(), &Job::finished);
    QSignalSpy failed(job.get(), &Job::failed);
    job->start();
    QTRY_VERIFY_WITH_TIMEOUT(done.count() == 1 || failed.count() > 0, 15000);
    QCOMPARE(failed.count(), 0);
    QVERIFY(http.rangeRequests() > 0);
    const QString file = QDir(ctx.spec.saveDir).filePath(QStringLiteral("single.bin"));
    QVERIFY(sameBytes(file, swarm.bytes(QStringLiteral("single.bin"))));
    job->cancel(true);
    QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(file), 5000);
}

QTEST_GUILESS_MAIN(TestBt)
#include "tst_bt.moc"
