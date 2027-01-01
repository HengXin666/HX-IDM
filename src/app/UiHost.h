// UiHost: the window's whole lifecycle. The QML engine and every QML object exist only while the window is shown;
// sending the app to the background destroys them (memory goes back to the system) while AppRuntime, the
// AppController and the tray keep running headless. Showing again builds a fresh engine.
//   UiHost ui(&controller, &settings, {.trayAvailable = tray});
//   ui.showOrCreateWindow();                 // tray 显示, a second `hxidm` / `hxidm --show`, the island's 打开
//   QObject::connect(runtime, &AppRuntime::showRequested, &ui, &UiHost::showOrCreateWindow);
// Closing the window goes to the background when 关闭窗口时最小化到托盘 is on and there is a way back (a tray, or
// the app was started with --start-hidden); otherwise it quits.
#pragma once

#include <QObject>
#include <QPointer>
#include <QQuickWindow>
#include <memory>

class QQmlApplicationEngine;

namespace hxidm::app {

class AppController;
class AppSettings;

class UiHost : public QObject {
    Q_OBJECT
public:
    struct Options {
        bool shooting = false;         // --screenshot-dir: the window never leaves
        bool trayAvailable = false;
        bool backgroundWithoutTray = false;   // --start-hidden: closing keeps running even with no tray
        QString startTheme;
    };

    UiHost(AppController *app, AppSettings *settings, Options options, QObject *parent = nullptr);
    ~UiHost() override;

    bool isShown() const { return engine_ != nullptr; }
    QQuickWindow *window() const { return window_; }

public slots:
    void showOrCreateWindow();
    // Hides the window and destroys the engine on the next event-loop turn (safe from inside a QML handler).
    void sendToBackground();
    // The tray's left click: hides a window that has focus, otherwise shows and raises it.
    void toggleWindow();
    // Shows the window with the new-download dialog open on `text` (may be empty).
    void openNewDownload(const QString &text);
    // Shows the window on a sidebar view: tasks | rss | plugins | settings.
    void openView(const QString &view);

signals:
    void shownChanged(bool shown);
    void loadFailed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool create();
    void destroy();
    bool backgroundOnClose() const;

    AppController *app_;
    AppSettings *settings_;
    Options options_;
    std::unique_ptr<QQmlApplicationEngine> engine_;
    QPointer<QQuickWindow> window_;
};

} // namespace hxidm::app
