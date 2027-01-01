#include "TrayController.h"

#include "AppController.h"
#include "AppSettings.h"
#include "UiHost.h"

#include <desktop/trayindicator.h>

#include <QApplication>
#include <QMenu>
#include <QSystemTrayIcon>

namespace hxidm::app {

TrayController::TrayController(AppController *app, AppSettings *settings, UiHost *ui, QObject *parent)
    : QObject(parent), app_(app), settings_(settings), ui_(ui)
{
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;
    menu_ = new QMenu;
    menu_->addAction(tr("显示窗口"), ui_, &UiHost::showOrCreateWindow);
    menu_->addSeparator();
    menu_->addAction(tr("全部开始"), app_, &AppController::startAll);
    menu_->addAction(tr("全部暂停"), app_, &AppController::pauseAll);
    menu_->addSeparator();
    menu_->addAction(tr("退出"), qApp, &QCoreApplication::quit);
    tray_ = new QSystemTrayIcon(this);
    tray_->setContextMenu(menu_);
    connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick)
            ui_->showOrCreateWindow();
    });
    connect(app_, &AppController::taskFinished, this, [this](const QString &name, bool ok, const QString &message) {
        if (ui_->isShown() || !settings_->value(QStringLiteral("general/notifyOnComplete")).toBool())
            return;   // the window posts its own notice
        tray_->showMessage(ok ? tr("下载完成") : tr("下载失败"), ok ? name : name + QLatin1Char('\n') + message,
                           ok ? QSystemTrayIcon::Information : QSystemTrayIcon::Warning, 6000);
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

} // namespace hxidm::app
