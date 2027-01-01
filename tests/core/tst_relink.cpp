// Relink over the real http engine: a signed link is revoked mid-download (403), the user pastes a fresh one,
// the task finishes from the bytes it already had and the file is byte-identical.
#include "../http/RangeServer.h"
#include "TestEngine.h"
#include "http.h"

#include <core/core.h>

#include <QFile>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using namespace hxidm::core;
using namespace hxidm::test;
using namespace std::chrono_literals;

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

TaskState stateOf(TaskManagerImpl *m, TaskId id)
{
    const auto t = m->task(id);
    return t ? t->state : TaskState::Failed;
}
} // namespace

class TstRelink : public QObject {
    Q_OBJECT
private slots:
    void revokedLinkFinishesFromNewLink();
    void relinkWhileDownloading();
    void refusesMultiFileAndBadLinks();
};

void TstRelink::revokedLinkFinishesFromNewLink()
{
    QTemporaryDir data, save;
    const QByteArray body = randomBytes(2 * 1024 * 1024, 42);
    RangeServer stale(body), fresh(body);
    stale.rateFor = [](qint64) { return 256 * 1024; };

    TaskManagerOptions o;
    o.dataDir = data.path();
    o.pollInterval = 20ms;
    auto m = makeTaskManagerImpl(std::move(o));
    auto engine = http::makeEngine();
    m->registry().addEngine(engine.get());
    TaskSpec s;
    s.source = stale.url("/file.bin?sig=old");
    s.mirrors = {stale.url("/file.bin?sig=old")};   // a stale mirror of the same link goes with it
    s.saveDir = save.path();
    s.fileName = "file.bin";
    const TaskId id = m->add(s);

    QTRY_VERIFY_WITH_TIMEOUT(m->task(id)->progress.done >= 512 * 1024, 15000);
    stale.failStatus = 403;   // the signature is revoked: open responses die, new ones are refused
    stale.dropConnections();
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(m.get(), id), TaskState::Failed, 15000);
    QVERIFY2(m->task(id)->error.message.contains("403"), qPrintable(m->task(id)->error.message));
    QCOMPARE(m->task(id)->error.retryable, false);
    const qint64 doneBefore = m->task(id)->progress.done;
    QVERIFY(doneBefore >= 512 * 1024);
    QVERIFY(doneBefore < body.size());

    QVERIFY(m->relink(id.value, "  " + fresh.url("/file.bin?sig=new") + "  "));
    const auto after = *m->task(id);
    QCOMPARE(after.spec.source, fresh.url("/file.bin?sig=new"));
    QVERIFY(!after.spec.mirrors.contains(stale.url("/file.bin?sig=old")));
    QVERIFY(after.error.message.isEmpty());
    QVERIFY(after.state != TaskState::Failed);

    QTRY_COMPARE_WITH_TIMEOUT(stateOf(m.get(), id), TaskState::Completed, 20000);
    QCOMPARE(readFile(QDir(save.path()).filePath("file.bin")), body);
    // The bytes already on disk were kept: the fresh link served only what was missing
    QVERIFY2(fresh.bodyBytesSent() <= body.size() - doneBefore + 64 * 1024,
             qPrintable(QStringLiteral("fresh sent %1, had %2").arg(fresh.bodyBytesSent()).arg(doneBefore)));
    bool ranged = false;
    for (const auto &r : fresh.requests)
        ranged = ranged || r.begin > 0;
    QVERIFY(ranged);
    QVERIFY(!QFile::exists(QDir(save.path()).filePath("file.bin.hxidm")));
}

void TstRelink::relinkWhileDownloading()
{
    QTemporaryDir data, save;
    const QByteArray body = randomBytes(1024 * 1024, 7);
    RangeServer slow(body), fresh(body);
    slow.rateFor = [](qint64) { return 128 * 1024; };

    TaskManagerOptions o;
    o.dataDir = data.path();
    o.pollInterval = 20ms;
    auto m = makeTaskManagerImpl(std::move(o));
    auto engine = http::makeEngine();
    m->registry().addEngine(engine.get());
    TaskSpec s;
    s.source = slow.url();
    s.saveDir = save.path();
    const TaskId id = m->add(s);
    QTRY_VERIFY_WITH_TIMEOUT(m->task(id)->progress.done >= 128 * 1024, 15000);
    QCOMPARE(stateOf(m.get(), id), TaskState::Downloading);

    QVERIFY(m->relink(id.value, fresh.url()));
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(m.get(), id), TaskState::Completed, 20000);
    QCOMPARE(readFile(QDir(save.path()).filePath("file.bin")), body);
    QVERIFY(fresh.bodyBytesSent() < body.size());   // resumed, not restarted
}

void TstRelink::refusesMultiFileAndBadLinks()
{
    QTemporaryDir data, save;
    RangeServer a(randomBytes(64 * 1024, 1)), b(randomBytes(64 * 1024, 2));
    PageResolver resolver;
    resolver.items = {ResolvedItem{"x/1.bin", a.url("/1"), 64 * 1024}, ResolvedItem{"x/2.bin", b.url("/2"), 64 * 1024}};

    TaskManagerOptions o;
    o.dataDir = data.path();
    o.pollInterval = 20ms;
    auto m = makeTaskManagerImpl(std::move(o));
    auto engine = http::makeEngine();
    m->registry().addEngine(engine.get());
    m->registry().addResolver(&resolver);
    TaskSpec multi;
    multi.source = "test://page.test/share";
    multi.saveDir = save.path();
    const TaskId mid = m->add(multi);
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(m.get(), mid), TaskState::Completed, 15000);
    QVERIFY(!m->relink(mid.value, a.url("/again")));   // multi-file: not supported yet
    QCOMPARE(m->task(mid)->spec.source, QStringLiteral("test://page.test/share"));

    TaskSpec one;
    one.source = a.url("/1");
    one.saveDir = save.path();
    one.fileName = "one.bin";
    const TaskId sid = m->add(one);
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(m.get(), sid), TaskState::Completed, 15000);
    QVERIFY(!m->relink(sid.value, b.url("/2")));   // finished: nothing to fetch
    QVERIFY(!m->relink(999, a.url()));
    QVERIFY(!m->relink(sid.value, "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567"));
    QVERIFY(!m->relink(sid.value, "not a link"));
    QVERIFY(!m->relink(sid.value, ""));
    // The app looks the method up by name, with this exact signature
    QVERIFY(m->metaObject()->indexOfMethod("relink(qulonglong,QString)") >= 0);
}

QTEST_GUILESS_MAIN(TstRelink)
#include "tst_relink.moc"
