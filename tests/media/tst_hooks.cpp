#include "TestHttpServer.h"
#include "hooks.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

using namespace hxidm;

namespace {

TaskEvent completedEvent(const QString &dir, const QString &name, const QString &engine = "http")
{
    TaskEvent e{TaskEvent::Kind::Completed, {}};
    e.task.id = TaskId{11};
    e.task.displayName = name;
    e.task.engine = engine;
    e.task.state = TaskState::Completed;
    e.task.spec.source = "https://example.com/" + name;
    e.task.spec.saveDir = dir;
    e.task.progress.total = e.task.progress.done = 5;
    return e;
}

} // namespace

class TstHooks : public QObject {
    Q_OBJECT

private slots:
    void webhookPostsSignedJsonAndRetries()
    {
        TestHttpServer srv;
        int calls = 0;
        srv.setHandler([&](const TestRequest &) -> std::optional<TestResponse> {
            return ++calls == 1 ? TestResponse{503, "busy", {}} : TestResponse{204, {}, {}};
        });
        hooks::WebhookConfig cfg;
        cfg.url = QUrl(srv.url("/hook"));
        cfg.secret = "s3cret";
        cfg.events = {TaskEvent::Kind::Completed};
        auto hook = hooks::makeWebhookHook({cfg});

        TaskEvent paused = completedEvent("/tmp", "a.bin");
        paused.kind = TaskEvent::Kind::Paused;
        hook->onEvent(paused);
        hook->onEvent(completedEvent("/tmp", "a.bin"));
        QTRY_COMPARE_WITH_TIMEOUT(srv.requests().size(), 2, 8000);

        for (const TestRequest &r : srv.requests()) {
            QCOMPARE(r.method, QByteArray("POST"));
            QCOMPARE(r.headers.value("x-hxidm-event"), QByteArray("completed"));
            const QByteArray expected = "sha256=" + QMessageAuthenticationCode::hash(r.body, "s3cret", QCryptographicHash::Sha256).toHex();
            QCOMPARE(r.headers.value("x-hxidm-signature"), expected);
            const QJsonObject o = QJsonDocument::fromJson(r.body).object();
            QCOMPARE(o.value("event").toString(), QStringLiteral("completed"));
            QCOMPARE(o.value("task").toObject().value("name").toString(), QStringLiteral("a.bin"));
            QCOMPARE(o.value("task").toObject().value("state").toString(), QStringLiteral("completed"));
        }
    }

    void postProcessMovesAndRunsCommand()
    {
        QTemporaryDir dir;
        QFile f(dir.filePath("report.pdf"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("%PDF");
        f.close();

        std::optional<hooks::PostProcessResult> result;
        hooks::PostProcessConfig cfg;
        cfg.moveByCategory = true;
        cfg.command = QStringLiteral("sh -c \"echo {name} > %1/marker.txt\"").arg(dir.path());
        cfg.onDone = [&](const hooks::PostProcessResult &r) { result = r; };
        auto hook = hooks::makePostProcessHook(cfg);
        hook->onEvent(completedEvent(dir.path(), "report.pdf"));
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        QVERIFY2(result->ok, qPrintable(result->log.join('\n')));
        QVERIFY(QFile::exists(dir.filePath("Documents/report.pdf")));
        QFile marker(dir.filePath("marker.txt"));
        QVERIFY(marker.open(QIODevice::ReadOnly));
        QCOMPARE(marker.readAll().trimmed(), QByteArray("report.pdf"));
    }

    void postProcessRemuxesHlsWithFfmpeg()
    {
        const QString ffmpeg = QStandardPaths::findExecutable("ffmpeg");
        if (ffmpeg.isEmpty())
            QSKIP("ffmpeg not on PATH");
        QTemporaryDir dir;
        const int rc = QProcess::execute(ffmpeg, {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
                                                  "testsrc=duration=1:size=64x64:rate=10", "-c:v", "mpeg4", dir.filePath("clip.ts")});
        QCOMPARE(rc, 0);
        std::optional<hooks::PostProcessResult> result;
        hooks::PostProcessConfig cfg;
        cfg.onDone = [&](const hooks::PostProcessResult &r) { result = r; };
        auto hook = hooks::makePostProcessHook(cfg);
        hook->onEvent(completedEvent(dir.path(), "clip.ts", "hls"));
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 15000);
        QVERIFY2(result->ok, qPrintable(result->log.join('\n')));
        QCOMPARE(result->outputs, QStringList{dir.filePath("clip.mp4")});
        QVERIFY(QFileInfo(dir.filePath("clip.mp4")).size() > 0);
        QVERIFY(!QFile::exists(dir.filePath("clip.ts")));
    }
};

QTEST_MAIN(TstHooks)
#include "tst_hooks.moc"
