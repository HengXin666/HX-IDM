#include "TrayController.h"

#include "AppController.h"
#include "AppSettings.h"
#include "TrayPresenter.h"
#include "UiHost.h"

#include <QActionGroup>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QMenu>
#include <QSystemTrayIcon>
#include <QUrl>

namespace hxidm::app {

namespace {

const QString kLimitKey = QStringLiteral("download/limitDown");

QString limitLabel(int kib)
{
    return kib == 0 ? TrayController::tr("不限速") : TrayController::tr("%1 MB/s").arg(kib / 1024);
}

} // namespace

TrayController::TrayController(AppController *app, AppSettings *settings, UiHost *ui, QObject *parent)
    : QObject(parent), app_(app), settings_(settings), ui_(ui)
{
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;
    presenter_ = new TrayPresenter(app_, &TrayIconCache::resourceBase, this);
    tray_ = new QSystemTrayIcon(this);
    tray_->setIcon(presenter_->icon());
    tray_->setToolTip(presenter_->tooltip());
    connect(presenter_, &TrayPresenter::iconChanged, tray_, &QSystemTrayIcon::setIcon);
    connect(presenter_, &TrayPresenter::tooltipChanged, tray_, &QSystemTrayIcon::setToolTip);
    buildMenu();
    connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger) {
            ui_->toggleWindow();
        } else if (r == QSystemTrayIcon::MiddleClick) {
            if (presenter_->status().downloading > 0)
                app_->pauseAll();
            else
                app_->startAll();
        }
    });
    connect(app_, &AppController::taskFinished, this, [this](const QString &name, bool ok, const QString &message) {
        if (ui_->isShown() || !settings_->value(QStringLiteral("general/notifyOnComplete")).toBool())
            return;   // the window posts its own notice
        tray_->showMessage(ok ? tr("下载完成") : tr("下载失败"), ok ? name : name + QLatin1Char('\n') + message,
                           ok ? QSystemTrayIcon::Information : QSystemTrayIcon::Warning, 6000);
    });
    tray_->show();
}

TrayController::~TrayController()
{
    delete menu_;
}

void TrayController::buildMenu()
{
    menu_ = new QMenu;
    menu_->addAction(tr("显示主窗口"), ui_, &UiHost::showOrCreateWindow);
    menu_->addAction(tr("新建下载…"), this, [this] { ui_->openNewDownload(app_->linkOnClipboard()); });
    menu_->addSeparator();
    menu_->addAction(tr("全部开始"), app_, &AppController::startAll);
    menu_->addAction(tr("全部暂停"), app_, &AppController::pauseAll);
    menu_->addMenu(buildLimitMenu());
    menu_->addSeparator();
    clipboard_ = menu_->addAction(tr("监听剪贴板"));
    clipboard_->setCheckable(true);
    connect(clipboard_, &QAction::toggled, app_, &AppController::setClipboardWatch);
    menu_->addAction(tr("打开下载目录"), this, &TrayController::openDownloadDir);
    menu_->addAction(tr("设置"), this, [this] { ui_->openView(QStringLiteral("settings")); });
    menu_->addSeparator();
    menu_->addAction(tr("退出"), qApp, &QCoreApplication::quit);
    connect(menu_, &QMenu::aboutToShow, this, &TrayController::syncMenu);
    connect(app_, &AppController::clipboardWatchChanged, this, &TrayController::syncMenu);
    connect(app_, &AppController::settingChanged, this, [this](const QString &key) {
        if (key == kLimitKey)
            syncMenu();
    });
    syncMenu();
    tray_->setContextMenu(menu_);
}

QMenu *TrayController::buildLimitMenu()
{
    auto *menu = new QMenu(tr("限速"), menu_);
    limits_ = new QActionGroup(menu);
    limits_->setExclusive(true);
    for (int kib : kLimitsKiB) {
        QAction *a = menu->addAction(limitLabel(kib));
        a->setCheckable(true);
        a->setData(kib);
        limits_->addAction(a);
        connect(a, &QAction::triggered, this, [this, kib] { settings_->setValue(kLimitKey, kib); });
    }
    menu->addSeparator();
    customLimit_ = menu->addAction(tr("自定义…"));
    customLimit_->setCheckable(true);
    limits_->addAction(customLimit_);
    connect(customLimit_, &QAction::triggered, this, [this] {
        syncMenu();   // the check follows the setting, not the click
        ui_->openView(QStringLiteral("settings"));
    });
    return menu;
}

void TrayController::syncMenu()
{
    const QSignalBlocker block(clipboard_);
    clipboard_->setChecked(app_->clipboardWatch());
    const int limit = settings_->value(kLimitKey).toInt();
    bool preset = false;
    for (QAction *a : limits_->actions()) {
        if (a == customLimit_ || a->data().toInt() != limit)
            continue;
        a->setChecked(true);
        preset = true;
    }
    customLimit_->setChecked(!preset);
    customLimit_->setText(preset ? tr("自定义…")
                                 : tr("自定义 (%1 MB/s)…").arg(QString::number(limit / 1024.0, 'f', limit % 1024 ? 1 : 0)));
}

void TrayController::openDownloadDir()
{
    const QString dir = settings_->value(QStringLiteral("download/dir")).toString();
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

} // namespace hxidm::app
