// Pure parts of the http engine: header parsing, the segment scheduler, the progress map, resume blobs.
#include "HttpParse.h"
#include "ResumeState.h"
#include "SegmentTable.h"

#include <QTest>

using namespace hxidm;
using namespace hxidm::http;
using namespace std::chrono_literals;

class TstHttpUnits : public QObject {
    Q_OBJECT
private slots:
    void contentRange()
    {
        const auto r = parseContentRange("bytes 0-0/12345");
        QVERIFY(r);
        QCOMPARE(r->total, 12345);
        QCOMPARE(parseContentRange("bytes */0")->total, 0);
        QCOMPARE(parseContentRange("bytes 5-9/*")->total, -1);
        QVERIFY(!parseContentRange("bytes 9-5/10"));
        QVERIFY(!parseContentRange("items 0-1/2"));
    }

    void contentDisposition()
    {
        QCOMPARE(fileNameFromContentDisposition(R"(attachment; filename="a b.zip")"), QStringLiteral("a b.zip"));
        QCOMPARE(fileNameFromContentDisposition("attachment; filename=plain.txt"), QStringLiteral("plain.txt"));
        QCOMPARE(fileNameFromContentDisposition(
                     R"(attachment; filename="fallback.txt"; filename*=UTF-8''%E4%B8%AD%E6%96%87.txt)"),
                 QStringLiteral("中文.txt"));
        QCOMPARE(sanitizeFileName(QStringLiteral("../../etc/passwd")), QStringLiteral("passwd"));
        QCOMPARE(sanitizeFileName(QStringLiteral("")), QStringLiteral("download"));
        QCOMPARE(sanitizeFileName(QStringLiteral("a:b?.txt")), QStringLiteral("a_b_.txt"));
    }

    void connectionDefaults()
    {
        QCOMPARE(parseOptions(TaskSpec{}).maxConnections, 16);   // aria2 -x16 level (#24)
        TaskSpec many;
        many.options = {{QStringLiteral("maxConnections"), 64}};
        QCOMPARE(parseOptions(many).maxConnections, 32);
        QCOMPARE(kMaxConnections, 32);
    }

    void initialTableUsesMiBAndConnections()
    {
        QCOMPARE(initialTable(3 * 1024 * 1024, true, 8).size(), size_t(3));
        QCOMPARE(initialTable(100 * 1024 * 1024, true, 8).size(), size_t(8));
        QCOMPARE(initialTable(1000, true, 8).size(), size_t(1));
        const Table t = initialTable(-1, false, 8);
        QCOMPARE(t.size(), size_t(1));
        QCOMPARE(t[0].seg.end, -1);
        const Table rows = initialTable(10 * 1024 * 1024 + 7, true, 4);
        QCOMPARE(rows.back().seg.end, 10 * 1024 * 1024 + 7);
        for (size_t i = 1; i < rows.size(); ++i)
            QCOMPARE(rows[i].seg.begin, rows[i - 1].seg.end);
    }

    void freeWorkerSplitsLargestRange()
    {
        Table rows = initialTable(4 * 1024 * 1024, true, 2);
        const auto now = Clock::now();
        auto started = schedule(rows, {.maxConnections = 2}, now);
        QCOMPARE(started.size(), size_t(2));
        rows[0].seg.done = rows[0].seg.end - rows[0].seg.begin;
        rows[0].seg.state = SegmentState::Done;
        rows[1].seg.done = 1024 * 1024;   // 1 MiB of 2 left
        started = schedule(rows, {.maxConnections = 2}, now);
        QCOMPARE(started.size(), size_t(1));
        const Row &tail = rows[started[0]];
        QCOMPARE(tail.seg.end, 4 * 1024 * 1024);
        QCOMPARE(tail.seg.begin, 3 * 1024 * 1024 + 512 * 1024);
        QCOMPARE(rows[1].seg.end, tail.seg.begin);
    }

    void slowSegmentTailIsRescuedAfterFiveSeconds()
    {
        const SchedulerConfig cfg{.maxConnections = 4, .minSplit = 1024 * 1024 * 1024LL};   // no ordinary splits
        Table rows = initialTable(3 * 1024 * 1024, true, 3);
        auto t0 = Clock::now();
        QCOMPARE(schedule(rows, cfg, t0).size(), size_t(3));
        for (Row &r : rows)
            r.lastSpeed = r.seg.speed = 1'000'000;
        rows[0].lastSpeed = rows[0].seg.speed = 10'000;   // < 30% of median
        QVERIFY(schedule(rows, cfg, t0 + 2s).empty());    // slow since 2 s
        QCOMPARE(rows[0].seg.state, SegmentState::Active);
        QVERIFY(schedule(rows, cfg, t0 + 6s).empty());    // 4 s slow: not yet
        const auto started = schedule(rows, cfg, t0 + 7100ms);
        QCOMPARE(started.size(), size_t(1));
        const Row &tail = rows[started[0]];
        QCOMPARE(tail.seg.end, 1024 * 1024);
        QCOMPARE(rows[0].seg.end - rows[0].pos(), 20'000);   // keeps ~2 s of its own speed
        QCOMPARE(rows[0].seg.state, SegmentState::Active);
    }

    void pendingRetryWaitsForBackoff()
    {
        Table rows = initialTable(1000, true, 1);
        const auto now = Clock::now();
        rows[0].notBefore = now + 1s;
        QVERIFY(schedule(rows, {.maxConnections = 1}, now).empty());
        QCOMPARE(schedule(rows, {.maxConnections = 1}, now + 2s).size(), size_t(1));
    }

    void progressMap()
    {
        const QList<Segment> segs{{.begin = 0, .end = 500, .done = 500}, {.begin = 500, .end = 1000, .done = 250}};
        const ProgressMap m = buildProgressMap(segs, 1000, 100);
        QCOMPARE(m.cells, 100);
        QCOMPARE(quint8(m.levels[0]), quint8(255));
        QCOMPARE(quint8(m.levels[74]), quint8(255));
        QCOMPARE(quint8(m.levels[75]), quint8(0));
        QCOMPARE(buildProgressMap(segs, 10, 100).cells, 10);
        const qint64 odd = 1'000'003;
        const ProgressMap full = buildProgressMap({{.begin = 0, .end = odd, .done = odd}}, odd, 100);
        QVERIFY(std::all_of(full.levels.cbegin(), full.levels.cend(), [](char c) { return quint8(c) == 255; }));
    }

    void resumeBlobRoundTrip()
    {
        ResumeState s;
        s.remote = {.url = QStringLiteral("http://x/y"), .total = 2000, .ranges = true, .etag = "\"e\""};
        s.fileName = QStringLiteral("y");
        s.rows = initialTable(2000, true, 1);
        s.rows[0].seg.done = 700;
        s.rows[0].seg.state = SegmentState::Active;
        const auto back = deserialize(serialize(s));
        QVERIFY(back);
        QCOMPARE(back->rows[0].seg.done, 700);
        QCOMPARE(back->rows[0].seg.state, SegmentState::Pending);
        QVERIFY(back->remote.sameAs(s.remote));
        RemoteInfo changed = s.remote;
        changed.etag = "\"f\"";
        QVERIFY(!back->remote.sameAs(changed));
        QVERIFY(!deserialize("garbage"));
    }
};

QTEST_GUILESS_MAIN(TstHttpUnits)
#include "tst_http_units.moc"
