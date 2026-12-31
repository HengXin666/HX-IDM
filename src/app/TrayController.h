// TrayController: the system tray icon (live speed glyph from HxUi's TrayIndicator) and its menu, so closing
// the window keeps downloads running. Does nothing where the platform has no tray (offscreen, some Wayland).
#pragma once

#include <QObject>
#include <QPointer>

class QSystemTrayIcon;
class QMenu;
class QWindow;

namespace hxidm::app {

class AppController;

class TrayController : public QObject {
    Q_OBJECT
public:
    TrayController(AppController *app, QWindow *window, QObject *parent = nullptr);
    ~TrayController() override;
    bool available() const { return tray_ != nullptr; }

private:
    void refresh();
    void showWindow();

    AppController *app_;
    QPointer<QWindow> window_;
    QSystemTrayIcon *tray_ = nullptr;
    QMenu *menu_ = nullptr;
};

} // namespace hxidm::app
