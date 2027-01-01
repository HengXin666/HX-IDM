// TrayController: the system tray icon (live speed glyph from HxUi's TrayIndicator) and its menu, so closing
// the window keeps downloads running. While the window is gone it posts completion notices itself.
// Does nothing where the platform has no tray (offscreen, some Wayland).
#pragma once

#include <QObject>

class QSystemTrayIcon;
class QMenu;

namespace hxidm::app {

class AppController;
class AppSettings;
class UiHost;

class TrayController : public QObject {
    Q_OBJECT
public:
    TrayController(AppController *app, AppSettings *settings, UiHost *ui, QObject *parent = nullptr);
    ~TrayController() override;
    bool available() const { return tray_ != nullptr; }

private:
    void refresh();

    AppController *app_;
    AppSettings *settings_;
    UiHost *ui_;
    QSystemTrayIcon *tray_ = nullptr;
    QMenu *menu_ = nullptr;
};

} // namespace hxidm::app
