#include "TrayController.h"

#include "AppController.h"

#include <desktop/trayindicator.h>

#include <QApplication>
#include <QMenu>
#include <QSystemTrayIcon>
#include <QWindow>

namespace hxidm::app {

TrayController::TrayController(AppController *app, QWindow *window, QObject *parent)
    : QObject(parent), app_(app), window_(window)
{
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;
    menu_ = new QMenu;
    menu_->addAction(tr("显示窗口"), this, &TrayController::showWindow);
    menu_->addSeparator();
    menu_->addAction(tr("全部开始"), app_, &AppController::startAll);
    menu_->addAction(tr("全部暂停"), app_, &AppController::pauseAll);
    menu_->addSeparator();
    menu_->addAction(tr("退出"), qApp, &QCoreApplication::quit);
    tray_ = new QSystemTrayIcon(this);
    tray_->setContextMenu(menu_);
    connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick)
            showWindow();
    });
    connect(app_, &AppController::speedSampled, this, &TrayController::refresh);
    refresh();
    tray_->show();
}

TrayController::~TrayController()
{
    delete menu_;
}

void TrayController::refresh()
{
    using hxui::TrayIndicator;
    const auto state = app_->activeCount() > 0 ? TrayIndicator::Busy : TrayIndicator::Idle;
    tray_->setIcon(TrayIndicator::icon(app_->upSpeed(), app_->downSpeed(), state));
    tray_->setToolTip(QStringLiteral("HX-IDM\n") + TrayIndicator::tooltip(app_->upSpeed(), app_->downSpeed(), state));
}

void TrayController::showWindow()
{
    if (!window_)
        return;
    window_->show();
    window_->raise();
    window_->requestActivate();
}

} // namespace hxidm::app
