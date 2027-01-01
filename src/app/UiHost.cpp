#include "UiHost.h"

#include "AppController.h"
#include "BuildInfo.h"
#include "AppSettings.h"
#include "FilePicker.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>

#ifdef __GLIBC__
#include <malloc.h>
#endif

namespace hxidm::app {

UiHost::UiHost(AppController *app, AppSettings *settings, Options options, QObject *parent)
    : QObject(parent), app_(app), settings_(settings), options_(std::move(options))
{
}

UiHost::~UiHost()
{
    if (window_)
        window_->removeEventFilter(this);
    engine_.reset();
}

bool UiHost::create()
{
    engine_ = std::make_unique<QQmlApplicationEngine>();
    engine_->rootContext()->setContextProperty(QStringLiteral("app"), app_);
    engine_->rootContext()->setContextProperty(QStringLiteral("build"), buildInfo());
    engine_->rootContext()->setContextProperty(QStringLiteral("picker"), new FilePicker(engine_.get()));
    engine_->setInitialProperties({{QStringLiteral("shooting"), options_.shooting},
                                   {QStringLiteral("trayAvailable"), options_.trayAvailable},
                                   {QStringLiteral("startTheme"), options_.startTheme}});
    engine_->loadFromModule("HxIdm", "Main");
    window_ = engine_->rootObjects().isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(engine_->rootObjects().constFirst());
    if (!window_) {
        engine_.reset();
        emit loadFailed();
        return false;
    }
    window_->installEventFilter(this);
    emit shownChanged(true);
    return true;
}

void UiHost::showOrCreateWindow()
{
    if (!engine_ && !create())
        return;
    if (window_->visibility() == QWindow::Minimized)
        window_->showNormal();
    else
        window_->show();
    window_->raise();
    window_->requestActivate();
}

void UiHost::toggleWindow()
{
    if (window_ && window_->isVisible() && window_->visibility() != QWindow::Minimized && window_->isActive())
        sendToBackground();
    else
        showOrCreateWindow();
}

void UiHost::openNewDownload(const QString &text)
{
    showOrCreateWindow();
    if (window_)
        QMetaObject::invokeMethod(window_, "newDownload", Q_ARG(QVariant, text));
}

void UiHost::openView(const QString &view)
{
    showOrCreateWindow();
    if (window_)
        QMetaObject::invokeMethod(window_, "showView", Q_ARG(QVariant, view));
}

void UiHost::sendToBackground()
{
    if (!engine_ || options_.shooting)
        return;
    if (window_)
        window_->hide();
    QMetaObject::invokeMethod(this, &UiHost::destroy, Qt::QueuedConnection);
}

void UiHost::destroy()
{
    if (!engine_ || (window_ && window_->isVisible()))   // shown again before this turn came
        return;
    if (window_)
        window_->removeEventFilter(this);
    engine_.reset();
    emit shownChanged(false);
#ifdef __GLIBC__
    malloc_trim(0);   // the freed QML heap goes back to the system instead of staying in the arena
#endif
}

bool UiHost::backgroundOnClose() const
{
    return settings_->value(QStringLiteral("general/closeToTray")).toBool()
        && (options_.trayAvailable || options_.backgroundWithoutTray);
}

bool UiHost::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != window_ || event->type() != QEvent::Close || options_.shooting)
        return QObject::eventFilter(watched, event);
    if (backgroundOnClose()) {
        event->ignore();
        sendToBackground();
        return true;
    }
    QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
    return false;
}

} // namespace hxidm::app
