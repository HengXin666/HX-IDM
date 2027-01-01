#include "TrayPresenter.h"

#include "AppController.h"

namespace hxidm::app {

TrayPresenter::TrayPresenter(AppController *app, TrayIconCache::BaseLoader base, QObject *parent)
    : QObject(parent), app_(app), cache_(std::move(base))
{
    connect(app_, &AppController::tasksChanged, this, &TrayPresenter::refresh);
    connect(app_, &AppController::speedSampled, this, &TrayPresenter::refresh);
    status_ = trayStatus(app_->snapshots());
    key_ = trayIconKey(status_);
    tooltip_ = trayTooltip(status_);
}

void TrayPresenter::refresh()
{
    status_ = trayStatus(app_->snapshots());
    if (const QString key = trayIconKey(status_); key != key_) {
        key_ = key;
        emit iconChanged(cache_.icon(key_));
    }
    if (const QString tip = trayTooltip(status_); tip != tooltip_) {
        tooltip_ = tip;
        emit tooltipChanged(tooltip_);
    }
}

} // namespace hxidm::app
