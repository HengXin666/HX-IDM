// TrayController: the system tray entry (StatusNotifierItem on KDE) with HX-IDM's own icon, so closing the window
// keeps downloads running. TrayPresenter picks the icon and tooltip; this class wires the clicks and the menu:
//   left click   show and raise the window, or hide it when it has focus
//   middle click 全部暂停 while something downloads, else 全部开始
//   menu         显示主窗口 / 新建下载… / 全部开始 / 全部暂停 / 限速 ▸ / 监听剪贴板 / 打开下载目录 / 设置 / 退出
// While the window is gone it posts completion notices itself. Does nothing where there is no tray.
#pragma once

#include <QObject>

class QSystemTrayIcon;
class QMenu;
class QAction;
class QActionGroup;

namespace hxidm::app {

class AppController;
class AppSettings;
class TrayPresenter;
class UiHost;

class TrayController : public QObject {
    Q_OBJECT
public:
    // Download limits the 限速 menu offers, in KiB/s (the unit of download/limitDown); 0 = unlimited.
    static constexpr int kLimitsKiB[] = {0, 1024, 2 * 1024, 5 * 1024, 10 * 1024};

    TrayController(AppController *app, AppSettings *settings, UiHost *ui, QObject *parent = nullptr);
    ~TrayController() override;
    bool available() const { return tray_ != nullptr; }

private:
    void buildMenu();
    QMenu *buildLimitMenu();
    void syncMenu();
    void openDownloadDir();

    AppController *app_;
    AppSettings *settings_;
    UiHost *ui_;
    TrayPresenter *presenter_ = nullptr;
    QSystemTrayIcon *tray_ = nullptr;
    QMenu *menu_ = nullptr;
    QActionGroup *limits_ = nullptr;
    QAction *customLimit_ = nullptr;
    QAction *clipboard_ = nullptr;
};

} // namespace hxidm::app
