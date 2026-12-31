#include "Screenshooter.h"

#include <QDir>
#include <QImage>
#include <QQuickWindow>
#include <QTimer>

namespace hxidm::app {

Screenshooter::Screenshooter(QQuickWindow *window, QString dir, QObject *parent)
    : QObject(parent), window_(window), dir_(std::move(dir)) {}

void Screenshooter::start(int firstDelayMs)
{
    QDir().mkpath(dir_);
    QVariant list;
    QMetaObject::invokeMethod(window_, "shotList", Q_RETURN_ARG(QVariant, list));
    shots_ = list.toList();
    QTimer::singleShot(firstDelayMs, this, &Screenshooter::next);
}

void Screenshooter::next()
{
    if (index_ >= shots_.size()) {
        qInfo("[shots] %d written, %d failed", int(shots_.size()) - failures_, failures_);
        emit finished(failures_);
        return;
    }
    const QVariantMap shot = shots_.at(index_).toMap();
    QMetaObject::invokeMethod(window_, "prepareShot", Q_ARG(QVariant, shot));
    QTimer::singleShot(shot.value(QStringLiteral("wait"), 500).toInt(), this, [this, shot] {
        const QImage img = window_->grabWindow();
        const QString path = dir_ + QLatin1Char('/') + shot.value(QStringLiteral("file")).toString() + QStringLiteral(".png");
        if (img.isNull() || !img.save(path)) {
            ++failures_;
            qWarning("[shots] failed: %s", qPrintable(path));
        } else {
            qInfo("[shots] %s", qPrintable(path));
        }
        QMetaObject::invokeMethod(window_, "finishShot", Q_ARG(QVariant, shot));
        ++index_;
        QTimer::singleShot(80, this, &Screenshooter::next);
    });
}

} // namespace hxidm::app
