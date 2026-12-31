// hxidm: the HX-IDM desktop app.
//   hxidm [--demo] [--theme dark|light] [--minimized]
//   hxidm [--demo] --screenshot-dir DIR  every page and dialog in dark and light to DIR/*.png, then quit
//                                         (QT_QPA_PLATFORM=offscreen works; motion is reduced for final states;
//                                         without --demo the real core runs on a scratch data dir)
//   hxidm --native-messaging             browser native messaging host (also Chrome / Firefox launch args):
//                                         forwards to the running app's REST API (api/port, api/token)
#include "AppController.h"
#include "DemoTaskManager.h"
#include "Screenshooter.h"
#include "TrayController.h"
#include "wiring.h"

#include <HxUi/HxUi.h>
#include <nativehost.h>

#include <QApplication>
#include <QCommandLineParser>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QTemporaryDir>

using namespace hxidm::app;

namespace {
// Before any GUI: the browser talks to this process over stdin / stdout only.
int runNativeHost(int argc, char *argv[])
{
    QCoreApplication host(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("HX-IDM"));
    QCoreApplication::setOrganizationName(QStringLiteral("HX"));
    const AppSettings settings;
    const QUrl base(QStringLiteral("http://127.0.0.1:%1").arg(settings.value(QStringLiteral("api/port")).toUInt()));
    return hxidm::api::runNativeMessagingHost(
        hxidm::api::ApiClient(base, settings.value(QStringLiteral("api/token")).toString()));
}
} // namespace

int main(int argc, char *argv[])
{
    QStringList args;
    for (int i = 1; i < argc; ++i)
        args.append(QString::fromLocal8Bit(argv[i]));
    if (hxidm::api::isNativeMessagingLaunch(args))
        return runNativeHost(argc, argv);

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("HX-IDM"));
    QApplication::setOrganizationName(QStringLiteral("HX"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));

    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addVersionOption();
    const QCommandLineOption demoOpt(QStringLiteral("demo"), QStringLiteral("animated demo tasks instead of the core"));
    const QCommandLineOption shotsOpt(QStringLiteral("screenshot-dir"),
                                      QStringLiteral("shoot every page and dialog in dark and light, then quit"),
                                      QStringLiteral("dir"));
    const QCommandLineOption themeOpt(QStringLiteral("theme"), QStringLiteral("dark, light or system"),
                                      QStringLiteral("theme"));
    const QCommandLineOption minOpt(QStringLiteral("minimized"), QStringLiteral("start in the tray"));
    cli.addOptions({demoOpt, shotsOpt, themeOpt, minOpt});
    cli.process(app);

    const bool shooting = cli.isSet(shotsOpt);
    if (shooting)
        qputenv("HXUI_REDUCED_MOTION", "1");
    hxui::init(app);

    // A screenshot run never reads or writes the user's settings.
    QTemporaryDir scratch;
    auto settings = shooting ? std::make_unique<AppSettings>(scratch.filePath(QStringLiteral("settings.ini")), nullptr)
                             : std::make_unique<AppSettings>(nullptr);

    AppWiringOptions opts;
    opts.demo = cli.isSet(demoOpt);
    opts.dataDir = shooting ? scratch.filePath(QStringLiteral("data"))
                            : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    auto runtime = AppRuntime::create(opts, settings.get());
    AppController controller(&runtime->tasks(), settings.get(), opts.demo);
    controller.setRss(runtime->rss());
    auto syncPlugins = [&] {
        const AppPluginHost host = runtime->pluginHost();
        controller.pluginList().setPlugins(host.plugins);
        controller.pluginList().onEnabledChanged = host.setEnabled;
        controller.pluginList().onConfigured = host.configure;
    };
    syncPlugins();
    QObject::connect(runtime.get(), &AppRuntime::pluginsChanged, &controller, syncPlugins, Qt::QueuedConnection);

    if (auto *demo = qobject_cast<DemoTaskManager *>(&runtime->tasks()); demo && shooting) {
        demo->setRunning(false);           // a still world: every shot shows the same numbers
        controller.setSampling(false);
        for (int i = 0; i < AppController::kHistory; ++i) {
            demo->advance(1.0);
            controller.sampleSpeed();
        }
    }

    const bool trayAvailable = QSystemTrayIcon::isSystemTrayAvailable();
    QApplication::setQuitOnLastWindowClosed(!trayAvailable);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("app"), &controller);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.setInitialProperties({{QStringLiteral("shooting"), shooting},
                                 {QStringLiteral("trayAvailable"), trayAvailable},
                                 {QStringLiteral("startTheme"), cli.value(themeOpt)},
                                 {QStringLiteral("startHidden"), cli.isSet(minOpt) && trayAvailable}});
    engine.loadFromModule("HxIdm", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());

    TrayController tray(&controller, window);

    if (shooting) {
        auto *shooter = new Screenshooter(window, cli.value(shotsOpt), &app);
        QObject::connect(shooter, &Screenshooter::finished, &app,
                         [](int failures) { QCoreApplication::exit(failures ? 2 : 0); });
        shooter->start();
    }
    return app.exec();
}
