// hxidm: the HX-IDM desktop app.
//   hxidm [--demo] [--theme dark|light] [--minimized]
//   hxidm --demo --screenshot-dir DIR    every page and dialog in dark and light to DIR/*.png, then quit
//                                         (QT_QPA_PLATFORM=offscreen works; motion is reduced for final states)
#include "AppController.h"
#include "DemoTaskManager.h"
#include "Screenshooter.h"
#include "TrayController.h"
#include "wiring.h"

#include <HxUi/HxUi.h>

#include <QApplication>
#include <QCommandLineParser>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QTemporaryDir>

using namespace hxidm::app;

int main(int argc, char *argv[])
{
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
    opts.demo = cli.isSet(demoOpt) || shooting;
    opts.dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    auto tasks = makeAppTaskManager(opts, nullptr);
    AppController controller(tasks.get(), settings.get(), opts.demo);
    AppPluginHost pluginHost = makeAppPluginHost(*tasks, opts);
    controller.pluginList().setPlugins(pluginHost.plugins);
    controller.pluginList().onEnabledChanged = pluginHost.setEnabled;
    controller.pluginList().onConfigured = pluginHost.configure;

    if (auto *demo = qobject_cast<DemoTaskManager *>(tasks.get()); demo && shooting) {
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
