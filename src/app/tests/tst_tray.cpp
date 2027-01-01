// The tray's own icon: which key each task mix maps to, the tooltip, that a key is rendered once, that the icon
// is re-set only when the key changes, and that an idle app runs no timer for the tray.
// HXIDM_TRAY_SHOTS=<dir> also writes every key at 22 and 44 px as PNG (for the PR's side-by-side).
#include "AppController.h"
#include "DemoTaskManager.h"
#include "TrayPresenter.h"

#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace hxidm;
using namespace hxidm::app;

namespace {

QImage packagedBase(int size)
{
    for (int f : {16, 22, 24, 32, 48, 64, 128}) {
        if (f < size)
            continue;
        QImage img(QStringLiteral(HXIDM_ICON_DIR "/hx-idm-%1.png").arg(f));
        return f == size ? img : img.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return {};
}

TaskSnapshot task(TaskState state, qint64 done = 0, qint64 total = -1, qint64 down = 0, qint64 up = 0)
{
    TaskSnapshot t;
    t.state = state;
    t.progress.done = done;
    t.progress.total = total;
    t.progress.downSpeed = down;
    t.progress.upSpeed = up;
    return t;
}

int activeTimers(const QObject *root)
{
    int n = 0;
    for (const QTimer *t : root->findChildren<QTimer *>())
        n += t->isActive();
    return n;
}

} // namespace

class TstTray : public QObject {
    Q_OBJECT
private slots:
    void stateToIconKey()
    {
        using S = TaskState;
        QCOMPARE(trayIconKey(trayStatus({})), QStringLiteral("idle"));
        QCOMPARE(trayIconKey(trayStatus({task(S::Completed), task(S::Seeding, 0, 0, 0, 500)})), QStringLiteral("idle"));
        QCOMPARE(trayIconKey(trayStatus({task(S::Downloading, 0, 1000)})), QStringLiteral("busy-0"));
        QCOMPARE(trayIconKey(trayStatus({task(S::Downloading, 300, 1000), task(S::Downloading, 100, 1000)})),
                 QStringLiteral("busy-1"));   // 400 / 2000 = 20 %
        QCOMPARE(trayIconKey(trayStatus({task(S::Verifying, 1000, 1000)})), QStringLiteral("busy-8"));
        QCOMPARE(trayIconKey(trayStatus({task(S::Resolving)})), QStringLiteral("busy"));
        QCOMPARE(trayIconKey(trayStatus({task(S::Paused, 5, 10), task(S::Completed)})), QStringLiteral("paused"));
        QCOMPARE(trayIconKey(trayStatus({task(S::Paused), task(S::Failed)})), QStringLiteral("error"));
        QCOMPARE(trayIconKey(trayStatus({task(S::Failed), task(S::Downloading, 5, 10)})), QStringLiteral("busy-4"));
        QCOMPARE(trayIconKey(trayStatus({task(S::Queued)})), QStringLiteral("idle"));
    }

    void tooltips()
    {
        using S = TaskState;
        QCOMPARE(trayTooltip(trayStatus({})), QStringLiteral("HX-IDM · 空闲"));
        QCOMPARE(trayTooltip(trayStatus({task(S::Downloading, 0, 10, 3 * 1024 * 1024 + 100 * 1024, 0),
                                         task(S::Resolving)})),
                 QStringLiteral("HX-IDM · 下载中 2 个 · ↓3.1 MB/s ↑0 B/s"));
        QCOMPARE(trayTooltip(trayStatus({task(S::Paused), task(S::Paused)})), QStringLiteral("HX-IDM · 已暂停 2 个"));
        QCOMPARE(trayTooltip(trayStatus({task(S::Failed)})), QStringLiteral("HX-IDM · 失败 1 个"));
    }

    void rendersOncePerKey()
    {
        TrayIconCache cache(packagedBase);
        const QIcon idle = cache.icon(QStringLiteral("idle"));
        cache.icon(QStringLiteral("idle"));
        QCOMPARE(cache.renders(), 1);
        QVERIFY(idle.availableSizes().contains(QSize(22, 22)));
        QVERIFY(idle.availableSizes().contains(QSize(44, 44)));
        const QImage base = packagedBase(44).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QCOMPARE(renderTrayIcon(QStringLiteral("idle"), base), base);   // idle is the plain icon
        const QImage busy = renderTrayIcon(QStringLiteral("busy-3"), base);
        QCOMPARE(busy.copy(0, 0, 18, 18), base.copy(0, 0, 18, 18));     // the badge stays in its corner
        QVERIFY(busy.copy(26, 26, 18, 18) != base.copy(26, 26, 18, 18));
        QVERIFY(renderTrayIcon(QStringLiteral("error"), base) != renderTrayIcon(QStringLiteral("paused"), base));

        const QString out = qEnvironmentVariable("HXIDM_TRAY_SHOTS");
        if (out.isEmpty())
            return;
        QDir().mkpath(out);
        for (const char *key : {"idle", "busy", "busy-0", "busy-3", "busy-6", "busy-8", "paused", "error"})
            for (int size : {22, 44})
                QVERIFY(renderTrayIcon(QString::fromLatin1(key), packagedBase(size))
                            .save(QStringLiteral("%1/%2-%3.png").arg(out, QString::fromLatin1(key)).arg(size)));
    }

    void idleRunsNoTimer()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        for (const auto &t : tm.tasks())
            tm.remove(t.id, false);
        AppController app(&tm, &settings, true);
        app.setSpeedShown(true);   // as with a tray
        TrayPresenter tray(&app, packagedBase);
        QSignalSpy icons(&tray, &TrayPresenter::iconChanged);
        QSignalSpy tips(&tray, &TrayPresenter::tooltipChanged);
        QCOMPARE(tray.iconKey(), QStringLiteral("idle"));
        QCOMPARE(tray.findChildren<QTimer *>().size(), 0);
        QVERIFY(!app.isSampling());
        QCOMPARE(activeTimers(&app) + activeTimers(&tm), 0);
        QTest::qWait(1200);
        QCOMPARE(icons.count(), 0);
        QCOMPARE(tips.count(), 0);
    }

    void iconResetOnlyWhenKeyChanges()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        for (const auto &t : tm.tasks())
            tm.remove(t.id, false);
        AppController app(&tm, &settings, true);
        TrayPresenter tray(&app, packagedBase);
        QSignalSpy icons(&tray, &TrayPresenter::iconChanged);
        tm.add(TaskSpec{.source = QStringLiteral("https://example.org/big.iso")});
        QCOMPARE(tray.iconKey(), QStringLiteral("busy-0"));   // tasksChanged on add: resolving a sized http task
        int transitions = 1;
        QString last = tray.iconKey();
        for (int i = 0; i < 1500 && tray.status().kind == TrayStatus::Kind::Busy; ++i) {
            tm.advance(2.0);
            for (int again = 0; again < 3; ++again)
                tray.refresh();   // a tick without a new eighth re-sets nothing
            if (tray.iconKey() != last) {
                ++transitions;
                last = tray.iconKey();
            }
        }
        QCOMPARE(tray.iconKey(), QStringLiteral("idle"));   // completed
        QVERIFY2(transitions >= 3, qPrintable(QString::number(transitions)));   // it moved through eighths and finished
        QCOMPARE(icons.count(), transitions);
        QVERIFY2(transitions <= 11, qPrintable(QString::number(transitions)));   // busy, 0..8, done: no per-second redraw
        QVERIFY(tray.iconRenders() <= transitions + 1);
    }
};

QTEST_MAIN(TstTray)
#include "tst_tray.moc"
