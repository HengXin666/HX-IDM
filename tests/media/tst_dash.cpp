#include "DashMpd.h"
#include "MediaTestUtil.h"
#include "TestHttpServer.h"
#include "media.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace hxidm;
using namespace hxidm::media;

namespace {

QByteArray readAll(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

const char *kTemplateMpd = R"(<?xml version="1.0"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" type="static" mediaPresentationDuration="PT9.5S" minBufferTime="PT2S">
  <Period>
    <BaseURL>media/</BaseURL>
    <AdaptationSet contentType="video" mimeType="video/mp4">
      <SegmentTemplate timescale="1000" duration="2000" startNumber="1"
                       initialization="$RepresentationID$/init.mp4" media="$RepresentationID$/seg-$Number%03d$.m4s"/>
      <Representation id="v480" bandwidth="800000" width="854" height="480"/>
      <Representation id="v720" bandwidth="2400000" width="1280" height="720"/>
    </AdaptationSet>
    <AdaptationSet contentType="audio" mimeType="audio/mp4" lang="en">
      <Representation id="a128" bandwidth="128000">
        <SegmentTemplate timescale="48000" initialization="$RepresentationID$/init.mp4" media="$RepresentationID$/t$Time$.m4s">
          <SegmentTimeline><S t="0" d="96000" r="2"/><S d="48000"/></SegmentTimeline>
        </SegmentTemplate>
      </Representation>
    </AdaptationSet>
  </Period>
</MPD>)";

} // namespace

class TstDash : public QObject {
    Q_OBJECT

private slots:
    void parsesHelpers()
    {
        QCOMPARE(dash::parseIsoDuration("PT1H2M3.5S"), 3723.5);
        QCOMPARE(dash::parseIsoDuration("P1DT1S"), 86401.0);
        QCOMPARE(dash::expandTemplate("$RepresentationID$/$Number%05d$-$Time$$$.m4s", "v1", 1, 42, 9000),
                 QStringLiteral("v1/00042-9000$.m4s"));
    }

    void refusesUnsupported()
    {
        const QUrl u("http://x/a.mpd");
        QVERIFY(dash::parse(R"(<MPD type="dynamic"><Period/></MPD>)", u, "a").error.contains("live"));
        QVERIFY(dash::parse(R"(<MPD><Period/><Period/></MPD>)", u, "a").error.contains("multi-period"));
        QVERIFY(dash::parse(R"(<MPD><Period><AdaptationSet><ContentProtection/></AdaptationSet></Period></MPD>)", u, "a")
                    .error.contains("DRM"));
    }

    void downloadsSegmentTemplateToTwoFiles()
    {
        TestHttpServer srv;
        srv.route("/show.mpd", kTemplateMpd, "application/dash+xml");
        QByteArray video = patternBytes(1000, 700);
        srv.route("/media/v720/init.mp4", video);
        for (int n = 1; n <= 5; ++n) {   // ceil(9.5 / 2) = 5 segments
            const QByteArray b = patternBytes(n, 3000 + n);
            video += b;
            srv.route(QStringLiteral("/media/v720/seg-%1.m4s").arg(n, 3, 10, QLatin1Char('0')), b);
        }
        QByteArray audio = patternBytes(2000, 300);
        srv.route("/media/a128/init.mp4", audio);
        for (qint64 t : {0, 96000, 192000, 288000}) {
            const QByteArray b = patternBytes(int(t / 1000), 1500);
            audio += b;
            srv.route(QStringLiteral("/media/a128/t%1.m4s").arg(t), b);
        }

        QTemporaryDir dir;
        JobContext ctx;
        ctx.id = TaskId{7};
        ctx.spec.source = srv.url("/show.mpd");
        ctx.spec.saveDir = dir.path();
        auto engine = media::makeDashEngine();
        QCOMPARE(engine->score(ctx.spec), 90);
        auto job = engine->createJob(ctx);
        job->start();
        const JobOutcome o = waitJob(job.get());
        QVERIFY2(o.finished, qPrintable(o.error.message));
        QCOMPARE(readAll(dir.filePath("show.video.mp4")), video);
        QCOMPARE(readAll(dir.filePath("show.audio.m4a")), audio);
        QCOMPARE(srv.hits("/media/v480/init.mp4"), 0);
        const auto files = job->files();
        QCOMPARE(files.size(), 2);
        QCOMPARE(files[0].path, QStringLiteral("show.video.mp4"));
        QCOMPARE(files[1].size, qint64(audio.size()));
    }

    void downloadsSegmentListWithRanges()
    {
        TestHttpServer srv;
        const QByteArray file = patternBytes(5, 4000);
        srv.route("/v/movie.mp4", file);
        srv.route("/list.mpd", R"(<MPD type="static" mediaPresentationDuration="PT4S"><Period><AdaptationSet mimeType="video/mp4">
            <Representation id="v" bandwidth="1"><BaseURL>v/movie.mp4</BaseURL>
              <SegmentList><Initialization sourceURL="movie.mp4" range="0-99"/>
                <SegmentURL mediaRange="100-1999"/><SegmentURL mediaRange="2000-3999"/></SegmentList>
            </Representation></AdaptationSet></Period></MPD>)");
        QTemporaryDir dir;
        JobContext ctx;
        ctx.id = TaskId{8};
        ctx.spec.source = srv.url("/list.mpd");
        ctx.spec.saveDir = dir.path();
        auto job = media::makeDashEngine()->createJob(ctx);
        job->start();
        const JobOutcome o = waitJob(job.get());
        QVERIFY2(o.finished, qPrintable(o.error.message));
        QCOMPARE(readAll(dir.filePath("list.mp4")), file);
    }
};

QTEST_MAIN(TstDash)
#include "tst_dash.moc"
