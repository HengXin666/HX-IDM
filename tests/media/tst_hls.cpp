#include "MediaTestUtil.h"
#include "TestHttpServer.h"
#include "media.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace hxidm;

namespace {

// Encrypted VOD stream: 12 fragments, two keys sections (explicit IV, then media-sequence IV),
// a discontinuity, and two byte-range fragments inside one file.
struct EncryptedStream {
    QByteArray playlist;
    QByteArray plain;
    int fragments = 12;
};

EncryptedStream buildEncrypted(TestHttpServer &srv, const QString &dir)
{
    EncryptedStream s;
    const QByteArray key = patternBytes(99, 16);
    const QByteArray explicitIv = patternBytes(7, 16);
    const qint64 seq0 = 7;
    srv.route(dir + "/key.bin", key);
    QByteArray m = "#EXTM3U\n#EXT-X-VERSION:4\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:7\n";
    m += "#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\",IV=0x" + explicitIv.toHex() + "\n";
    QByteArray pack;
    for (int i = 0; i < s.fragments; ++i) {
        const QByteArray plain = patternBytes(i, 9000 + i * 1777);
        s.plain += plain;
        if (i == 6)
            m += "#EXT-X-DISCONTINUITY\n#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\"\n";
        QByteArray iv = explicitIv;
        if (i >= 6) {
            iv = QByteArray(16, '\0');
            for (int b = 0; b < 8; ++b)
                iv[15 - b] = char(((seq0 + i) >> (8 * b)) & 0xff);
        }
        const QByteArray cipher = aesEncrypt(plain, key, iv);
        m += "#EXTINF:4.0,\n";
        if (i >= 10) {
            m += "#EXT-X-BYTERANGE:" + QByteArray::number(cipher.size()) + (i == 10 ? "@0" : "") + "\n";
            pack += cipher;
            m += "pack.ts\n";
        } else {
            srv.route(dir + QStringLiteral("/seg%1.ts").arg(i), cipher);
            m += "seg" + QByteArray::number(i) + ".ts\n";
        }
    }
    srv.route(dir + "/pack.ts", pack);
    m += "#EXT-X-ENDLIST\n";
    srv.route(dir + "/media.m3u8", m, "application/vnd.apple.mpegurl");
    s.playlist = m;
    return s;
}

QByteArray buildPlain(TestHttpServer &srv, const QString &dir, int seed)
{
    QByteArray m = "#EXTM3U\n#EXT-X-TARGETDURATION:4\n", all;
    for (int i = 0; i < 3; ++i) {
        const QByteArray b = patternBytes(seed * 100 + i, 5000);
        all += b;
        srv.route(dir + QStringLiteral("/s%1.ts").arg(i), b);
        m += "#EXTINF:4,\ns" + QByteArray::number(i) + ".ts\n";
    }
    srv.route(dir + "/media.m3u8", m + "#EXT-X-ENDLIST\n");
    return all;
}

QByteArray readAll(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

class TstHls : public QObject {
    Q_OBJECT

    std::unique_ptr<Job> makeJob(const QString &url, const QString &dir, QVariantMap options = {}, QByteArray resume = {})
    {
        JobContext ctx;
        ctx.id = TaskId{42};
        ctx.spec.source = url;
        ctx.spec.saveDir = dir;
        ctx.spec.options = options;
        ctx.resumeState = resume;
        return m_engine->createJob(ctx);
    }

    std::unique_ptr<Engine> m_engine = media::makeHlsEngine();

private slots:
    void scoresPlaylists()
    {
        TaskSpec s;
        s.source = "https://cdn.example/v/index.m3u8?token=1";
        QCOMPARE(m_engine->score(s), 90);
        s.source = "https://cdn.example/file.zip";
        QCOMPARE(m_engine->score(s), 0);
        s.options.insert("mediaType", "hls");
        QCOMPARE(m_engine->score(s), 100);
        QCOMPARE(m_engine->id(), QStringLiteral("hls"));
    }

    void downloadsAndDecryptsAes128()
    {
        TestHttpServer srv;
        const EncryptedStream s = buildEncrypted(srv, "/enc");
        QTemporaryDir dir;
        auto job = makeJob(srv.url("/enc/media.m3u8"), dir.path(), {{"maxConnections", 4}});
        job->start();
        const JobOutcome o = waitJob(job.get());
        QVERIFY2(o.finished, qPrintable(o.error.message));
        QCOMPARE(readAll(dir.filePath("media.ts")), s.plain);
        QCOMPARE(srv.hits("/enc/key.bin"), 1);
        const TaskProgress p = job->progress();
        QCOMPARE(p.map.cells, s.fragments);
        QVERIFY(std::all_of(p.map.levels.cbegin(), p.map.levels.cend(), [](char c) { return quint8(c) == 255; }));
        QVERIFY(!QDir(dir.filePath(".hxidm/42")).exists());
    }

    void masterAsksForVariantThenDownloadsChoice()
    {
        TestHttpServer srv;
        const QByteArray low = buildPlain(srv, "/low", 1);
        const EncryptedStream mid = buildEncrypted(srv, "/mid");
        const QByteArray high = buildPlain(srv, "/high", 3);
        srv.route("/master.m3u8",
                  "#EXTM3U\n"
                  "#EXT-X-STREAM-INF:BANDWIDTH=400000,RESOLUTION=640x360,CODECS=\"avc1.4d401e,mp4a.40.2\"\nlow/media.m3u8\n"
                  "#EXT-X-STREAM-INF:BANDWIDTH=1200000,RESOLUTION=1280x720\nmid/media.m3u8\n"
                  "#EXT-X-STREAM-INF:BANDWIDTH=5000000,RESOLUTION=1920x1080\nhigh/media.m3u8\n");
        QTemporaryDir dir;
        auto job = makeJob(srv.url("/master.m3u8"), dir.path());
        job->start();
        JobOutcome o = waitJob(job.get());
        QVERIFY(o.selection);
        QCOMPARE(o.options.size(), 3);
        QVERIFY(o.options[2].path.contains("1920x1080"));
        QVERIFY(o.options[1].path.contains("1200 kbps"));
        job->setFileWanted(1, true);
        o = waitJob(job.get());
        QVERIFY2(o.finished, qPrintable(o.error.message));
        QCOMPARE(readAll(dir.filePath("master.ts")), mid.plain);

        QTemporaryDir dir2;
        auto best = makeJob(srv.url("/master.m3u8"), dir2.path(), {{"variant", "best"}});
        best->start();
        o = waitJob(best.get());
        QVERIFY2(o.finished && !o.selection, qPrintable(o.error.message));
        QCOMPARE(readAll(dir2.filePath("master.ts")), high);
        Q_UNUSED(low)
    }

    void resumeSkipsDoneFragments()
    {
        TestHttpServer srv;
        const EncryptedStream s = buildEncrypted(srv, "/enc");
        bool gateOpen = false;
        srv.setHandler([&](const TestRequest &r) -> std::optional<TestResponse> {
            const bool late = r.path.startsWith("/enc/seg") && r.path.mid(8).section('.', 0, 0).toInt() >= 4;
            if (late && !gateOpen)
                return std::nullopt;
            return srv.serveStatic(r);
        });
        QTemporaryDir dir;
        auto first = makeJob(srv.url("/enc/media.m3u8"), dir.path(), {{"maxConnections", 2}});
        first->start();
        auto *mj = first.get();
        waitJob(mj, 10000, [mj] {
            const auto lv = mj->progress().map.levels;
            return lv.size() == 12 && quint8(lv[0]) == 255 && quint8(lv[1]) == 255 && quint8(lv[2]) == 255 && quint8(lv[3]) == 255;
        });
        first->pause();
        const QByteArray state = first->saveState();
        QVERIFY2(state.contains("\"done\":[0,1,2,3]"), state.constData());
        first.reset();

        gateOpen = true;
        auto second = makeJob(srv.url("/enc/media.m3u8"), dir.path(), {{"maxConnections", 3}}, state);
        second->start();
        const JobOutcome o = waitJob(second.get());
        QVERIFY2(o.finished, qPrintable(o.error.message));
        QCOMPARE(readAll(dir.filePath("media.ts")), s.plain);
        for (int i = 0; i < 4; ++i)
            QCOMPARE(srv.hits(QStringLiteral("/enc/seg%1.ts").arg(i)), 1);
    }

    void refusesLivePlaylist()
    {
        TestHttpServer srv;
        srv.route("/live.m3u8", "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXTINF:4,\na.ts\n");
        QTemporaryDir dir;
        auto job = makeJob(srv.url("/live.m3u8"), dir.path());
        job->start();
        const JobOutcome o = waitJob(job.get());
        QVERIFY(o.failed);
        QCOMPARE(o.error.kind, TaskError::Kind::Protocol);
        QVERIFY(o.error.message.contains("live"));
    }

    void wrongKeyFailsClearly()
    {
        TestHttpServer srv;
        buildEncrypted(srv, "/enc");
        srv.route("/enc/key.bin", patternBytes(1, 16));
        QTemporaryDir dir;
        auto job = makeJob(srv.url("/enc/media.m3u8"), dir.path());
        job->start();
        const JobOutcome o = waitJob(job.get());
        QVERIFY(o.failed);
        QVERIFY(o.error.message.contains("decrypt"));
    }
};

QTEST_MAIN(TstHls)
#include "tst_hls.moc"
