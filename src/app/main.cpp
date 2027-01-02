// hxidm: the HX-IDM desktop app, one per user (SingleInstance).
//   hxidm [--demo] [--theme dark|light] [--start-hidden] [--show] [url...]
//                                         a second launch hands --show (the default with no url), --hide and the
//                                         urls to the running one and exits; --start-hidden (alias --minimized)
//                                         starts headless: no QML until the window is asked for
//   hxidm --recreate-check N              build and tear the UI down N times, print RSS per cycle, fail on growth
//   hxidm [--demo] --screenshot-dir DIR  every page and dialog in dark and light to DIR/*.png, then quit
//                                         (QT_QPA_PLATFORM=offscreen works; motion is reduced for final states;
//                                         without --demo the real core runs on a scratch data dir)
//   hxidm --native-messaging             browser native messaging host (also Chrome / Firefox launch args):
//                                         hands downloads to the running app (started hidden when none runs),
//                                         the REST API (api/port, api/token) only as a fallback
// SIGTERM / SIGINT / SIGHUP pause the downloads, save their resume data and exit 0. Exit 78 without touching anything
// when the task database is newer than this build or cannot be opened.
#include "AppController.h"
#include "BuildInfo.h"
#include "ImEnv.h"
#include "DemoTaskManager.h"
#include "NativeBridge.h"
#include "Screenshooter.h"
#include "SingleInstance.h"
#include "TrayController.h"
#include "UiHost.h"
#include "wiring.h"

#include <HxUi/HxUi.h>
#include <core/QuitOnSignal.h>
#include <nativehost.h>

#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QFile>
#include <QIcon>
#include <QMessageBox>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QTemporaryDir>
#include <cstdio>

using namespace hxidm::app;

namespace {
// Before any GUI: the browser talks to this process over stdin / stdout only. Downloads go to the running app over
// its SingleInstance socket (the app is started hidden when none runs), the REST API only when that fails.
int runNativeHost(int argc, char *argv[])
{
    QCoreApplication host(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("HX-IDM"));
    QCoreApplication::setOrganizationName(QStringLiteral("HX"));
    const AppSettings settings;
    const QUrl base(QStringLiteral("http://127.0.0.1:%1").arg(settings.value(QStringLiteral("api/port")).toUInt()));
    const hxidm::api::ApiClient client(base, settings.value(QStringLiteral("api/token")).toString());
    const QString instance = SingleInstance::serverName();
    NativeBridgeDeps deps{.deliver = [instance](const InstanceRequest &r) { return SingleInstance::send(instance, r); },
                          .launch = launchResidentApp};
    if (settings.value(QStringLiteral("api/enabled")).toBool())
        deps.rest = hxidm::api::restForwardingHandler(client);
    QFile in, out;
    if (!in.open(stdin, QIODevice::ReadOnly | QIODevice::Unbuffered)
        || !out.open(stdout, QIODevice::WriteOnly | QIODevice::Unbuffered))
        return 1;
    return hxidm::api::runNativeHost(in, out, nativeBridgeHandler(std::move(deps)));
}

constexpr int kRefuseExit = 78;   // EX_CONFIG; hx-idm.service does not restart on it (RestartPreventExitStatus)

// The task database is newer than this build or unreadable: running would lose or overwrite the list.
int refuseToRun(const QString &why, bool dialog)
{
    const QString text = QStringLiteral("HX-IDM 没有启动, 以免覆盖下载列表:\n%1\n\n"
                                        "数据库没有被改动. 请运行写入它的那个版本 (packaging/update.sh 安装最新版), "
                                        "或者把这个文件移走后以空列表启动")
                             .arg(why);
    fprintf(stderr, "hxidm: %s\n", qPrintable(text));
    if (dialog)
        QMessageBox::critical(nullptr, QStringLiteral("HX-IDM"), text);
    return kRefuseExit;
}

bool hasArg(const QStringList &args, QLatin1StringView name)
{
    return args.contains(QLatin1String("--") + name) || args.contains(QLatin1String("-") + name);
}

// What a launch asks of an already running instance; nullopt for runs that never hand off.
std::optional<InstanceRequest> handoffRequest(const QStringList &args)
{
    for (const char *own : {"screenshot-dir", "recreate-check", "demo", "help", "h", "version", "v"})
        if (hasArg(args, QLatin1StringView(own)))
            return std::nullopt;
    InstanceRequest req;
    for (qsizetype i = 0; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--theme"))
            ++i;
        else if (!args[i].startsWith(QLatin1Char('-')))
            req.urls.append(args[i]);
    }
    req.hide = hasArg(args, QLatin1StringView("hide"));
    req.show = hasArg(args, QLatin1StringView("show"))
            || (!req.hide && req.urls.isEmpty() && !hasArg(args, QLatin1StringView("start-hidden"))
                && !hasArg(args, QLatin1StringView("minimized")));
    return req;
}

qint64 rssKb()
{
    QFile f(QStringLiteral("/proc/self/status"));
    if (!f.open(QIODevice::ReadOnly))
        return -1;
    for (const QByteArray &line : f.readAll().split('\n'))
        if (line.startsWith("VmRSS:"))
            return line.mid(6).trimmed().split(' ').value(0).toLongLong();
    return -1;
}

void spin(int ms)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

// Builds and tears down the UI cycles times. The first cycle warms caches (fonts, pipelines, type registry); the
// rest must come back to the same RSS within noise and leave no window behind.
int recreateCheck(UiHost &ui, int cycles)
{
    constexpr qint64 kNoiseKb = 6 * 1024;
    QList<qint64> after;
    for (int i = 0; i < cycles; ++i) {
        ui.showOrCreateWindow();
        spin(1500);
        const qint64 shown = rssKb();
        ui.sendToBackground();
        spin(500);
        after.append(rssKb());
        const auto windows = QGuiApplication::allWindows().size();
        qInfo("recreate %d: shown %lld KiB, background %lld KiB, windows left %lld", i + 1, shown, after.last(),
              qint64(windows));
        if (ui.isShown() || windows != 0)
            return 3;
    }
    const qint64 growth = after.size() > 1 ? after.last() - after[1] : 0;
    qInfo("growth after warm-up: %lld KiB (limit %lld)", growth, kNoiseKb);
    return growth > kNoiseKb ? 4 : 0;
}
} // namespace

int main(int argc, char *argv[])
{
    QStringList args;
    for (int i = 1; i < argc; ++i)
        args.append(QString::fromLocal8Bit(argv[i]));
    if (hxidm::api::isNativeMessagingLaunch(args))
        return runNativeHost(argc, argv);

    QCoreApplication::setApplicationName(QStringLiteral("HX-IDM"));
    QCoreApplication::setOrganizationName(QStringLiteral("HX"));
    const auto handoff = handoffRequest(args);
    const QString instanceName = SingleInstance::serverName();
    if (handoff && SingleInstance::send(instanceName, *handoff))
        return 0;
    if (handoff && handoff->hide && handoff->urls.isEmpty()) {
        fputs("hxidm: no running instance to hide\n", stderr);
        return 1;
    }

    // text fields get the compositor's input method over Wayland text-input (fcitx plugin as fallback), never X11
    const hxidm::ImEnvDecision ime = hxidm::applyImEnvironment();
    QApplication app(argc, argv);
    // the platform is chosen: downloads' "open" commands pick their own
    for (const auto &[name, value] : ime.set)
        if (name == "QT_QPA_PLATFORM")
            qunsetenv(name.constData());
    QApplication::setApplicationVersion(QStringLiteral(HXIDM_VERSION_FULL));   // cmake/HxidmVersion.cmake
    QGuiApplication::setDesktopFileName(QStringLiteral("hx-idm"));   // Wayland maps the window to hx-idm.desktop's icon
    QIcon appIcon;
    for (int size : {16, 22, 24, 32, 48, 64, 128, 256, 512})
        appIcon.addFile(QStringLiteral(":/icons/hx-idm-%1.png").arg(size), QSize(size, size));
    QApplication::setWindowIcon(appIcon);
    hxidm::core::quitOnTerminationSignals();

    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addVersionOption();
    const QCommandLineOption demoOpt(QStringLiteral("demo"), QStringLiteral("animated demo tasks instead of the core"));
    const QCommandLineOption shotsOpt(QStringLiteral("screenshot-dir"),
                                      QStringLiteral("shoot every page and dialog in dark and light, then quit"),
                                      QStringLiteral("dir"));
    const QCommandLineOption themeOpt(QStringLiteral("theme"), QStringLiteral("dark, light or system"),
                                      QStringLiteral("theme"));
    const QCommandLineOption hiddenOpt({QStringLiteral("start-hidden"), QStringLiteral("minimized")},
                                       QStringLiteral("start in the background: no window until asked for"));
    const QCommandLineOption showOpt(QStringLiteral("show"), QStringLiteral("show the running instance's window"));
    const QCommandLineOption hideOpt(QStringLiteral("hide"), QStringLiteral("send the running instance to the background"));
    const QCommandLineOption recreateOpt(QStringLiteral("recreate-check"),
                                         QStringLiteral("build and tear the UI down n times, fail on memory growth"),
                                         QStringLiteral("n"));
    cli.addOptions({demoOpt, shotsOpt, themeOpt, hiddenOpt, showOpt, hideOpt, recreateOpt});
    cli.addPositionalArgument(QStringLiteral("url"), QStringLiteral("links to add"), QStringLiteral("[url...]"));
    cli.process(app);

    const bool shooting = cli.isSet(shotsOpt);
    const bool recreating = cli.isSet(recreateOpt);
    const bool scratchRun = shooting || recreating;
    if (shooting)
        qputenv("HXUI_REDUCED_MOTION", "1");
    hxui::init(app);
    // before the first window: the sidebar's vibrancy (a translucent theme over KWin's blur) needs an alpha channel.
    // HXUI_TRANSLUCENCY=0 skips it.
    hxui::prepareTranslucency();

    // A screenshot run never reads or writes the user's settings.
    QTemporaryDir scratch;
    auto settings = scratchRun ? std::make_unique<AppSettings>(scratch.filePath(QStringLiteral("settings.ini")), nullptr)
                             : std::make_unique<AppSettings>(nullptr);

    AppWiringOptions opts;
    opts.demo = cli.isSet(demoOpt);
    if (opts.demo && shooting)   // the night queue's schedule is on in the shots (its 02:00 wait is the story)
        settings->setValue(QStringLiteral("queue/scheduleOn"), true);
    opts.dataDir = scratchRun ? scratch.filePath(QStringLiteral("data"))
                            : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    auto runtime = AppRuntime::create(opts, settings.get());
    if (const QString why = runtime->storeError(); !why.isEmpty())
        return refuseToRun(why, !cli.isSet(hiddenOpt));
    AppController controller(&runtime->tasks(), settings.get(), opts.demo);
    controller.setRss(runtime->rss());
    auto syncPlugins = [&] {
        const AppPluginHost host = runtime->pluginHost();
        controller.pluginList().setPlugins(host.plugins);
        controller.pluginList().onEnabledChanged = host.setEnabled;
        controller.pluginList().onConfigured = host.configure;
        controller.pluginList().onReload = host.reload;
        for (auto it = host.details.cbegin(); it != host.details.cend(); ++it)
            controller.pluginList().setDetails(it.key(), it.value());
    };
    syncPlugins();
    QObject::connect(runtime.get(), &AppRuntime::pluginsChanged, &controller, syncPlugins, Qt::QueuedConnection);
    controller.upstreamList().setSource(runtime->upstreams());
    QObject::connect(runtime.get(), &AppRuntime::taskNote, &controller, &AppController::addTaskNote);
    QObject::connect(runtime.get(), &AppRuntime::upstreamsChanged, &controller,
                     [&controller] { controller.upstreamList().refresh(); });

    if (auto *demo = qobject_cast<DemoTaskManager *>(&runtime->tasks()); demo && shooting) {
        demo->setRunning(false);           // a still world: every shot shows the same numbers
        demo->setClock([] { return QDateTime(QDate::currentDate(), QTime(20, 30)); });   // an evening
        controller.setSampling(false);
        for (int i = 0; i < AppController::kHistory; ++i) {
            demo->advance(1.0);
            controller.sampleSpeed();
        }
    }

    const bool trayAvailable = QSystemTrayIcon::isSystemTrayAvailable() && !scratchRun;
    const bool startHidden = !scratchRun
                          && (cli.isSet(hiddenOpt) || (trayAvailable && settings->value(QStringLiteral("general/startMinimized")).toBool()));
    QApplication::setQuitOnLastWindowClosed(false);   // UiHost decides: background or quit

    UiHost ui(&controller, settings.get(),
              {.shooting = shooting, .trayAvailable = trayAvailable, .backgroundWithoutTray = cli.isSet(hiddenOpt),
               .startTheme = cli.value(themeOpt)});
    QObject::connect(&ui, &UiHost::loadFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    // The speed sampler serves whoever shows it: the window, or the tray tooltip / progress ring while the window is gone.
    controller.setSpeedShown(trayAvailable);
    QObject::connect(&ui, &UiHost::shownChanged, &controller,
                     [&controller, trayAvailable](bool shown) { controller.setSpeedShown(shown || trayAvailable); });
    TrayController tray(&controller, settings.get(), &ui);
    // 解析插件 upstream checks: in the background only while the window exists (none in scratch runs).
    if (!scratchRun)
        QObject::connect(&ui, &UiHost::shownChanged, runtime.get(), &AppRuntime::setUpstreamChecksActive);

    if (recreating)
        return recreateCheck(ui, std::max(2, cli.value(recreateOpt).toInt()));

    // HX-Island 的「打开」按钮 (docs/island.md)
    QObject::connect(runtime.get(), &AppRuntime::showRequested, &ui, &UiHost::showOrCreateWindow);

    SingleInstance instance(instanceName);
    if (handoff) {
        if (!instance.listen() && SingleInstance::send(instanceName, *handoff))
            return 0;   // lost a start-up race: the winner has it
        QObject::connect(&instance, &SingleInstance::received, &ui, [&](const InstanceRequest &req) {
            if (!req.urls.isEmpty())
                controller.add(req.urls.join(QLatin1Char('\n')), {}, {}, {});
            addHandedOffTasks(runtime->tasks(), req.tasks);   // from the browser extension, via --native-messaging
            if (req.hide)
                ui.sendToBackground();
            else if (req.show)
                ui.showOrCreateWindow();
        });
    }

    if (!startHidden)
        ui.showOrCreateWindow();
    if (!startHidden && !ui.isShown())
        return 1;   // Main.qml failed to load
    if (!cli.positionalArguments().isEmpty())
        controller.add(cli.positionalArguments().join(QLatin1Char('\n')), {}, {}, {});

    if (shooting) {
        auto *shooter = new Screenshooter(ui.window(), cli.value(shotsOpt), &app);
        QObject::connect(shooter, &Screenshooter::finished, &app,
                         [](int failures) { QCoreApplication::exit(failures ? 2 : 0); });
        shooter->start();
    }
    return app.exec();
}
