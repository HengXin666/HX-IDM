// TrayPresenter: decides what the tray icon and tooltip show, from the AppController's tasks, and says so only
// when it changes. It owns no timer: it refreshes on tasksChanged (add / remove / state) and on speedSampled,
// which ticks at 1 Hz only while a task moves data (docs/perf-resident.md), so an idle app never wakes for it.
// The icon is re-set only when its key changes (state, or overall progress crossing an eighth).
//   TrayPresenter p(&app, TrayIconCache::resourceBase);
//   connect(&p, &TrayPresenter::iconChanged, tray, &QSystemTrayIcon::setIcon);
#pragma once

#include "TrayIcon.h"

#include <QObject>

namespace hxidm::app {

class AppController;

class TrayPresenter : public QObject {
    Q_OBJECT
public:
    TrayPresenter(AppController *app, TrayIconCache::BaseLoader base, QObject *parent = nullptr);

    const TrayStatus &status() const { return status_; }
    QString iconKey() const { return key_; }
    QString tooltip() const { return tooltip_; }
    QIcon icon() { return cache_.icon(key_); }
    int iconRenders() const { return cache_.renders(); }

    void refresh();

signals:
    void iconChanged(const QIcon &icon);
    void tooltipChanged(const QString &text);

private:
    AppController *app_;
    TrayIconCache cache_;
    TrayStatus status_;
    QString key_;
    QString tooltip_;
};

} // namespace hxidm::app
