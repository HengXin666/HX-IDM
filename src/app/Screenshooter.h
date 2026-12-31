// Screenshooter: walks the shots the QML root lists (shotList(): [{ file, theme, page, extra, wait }]), lets each
// settle (prepareShot(shot) → wait → grabWindow → finishShot(shot)) and writes <dir>/<file>.png, then finished().
#pragma once

#include <QObject>
#include <QVariantList>

class QQuickWindow;

namespace hxidm::app {

class Screenshooter : public QObject {
    Q_OBJECT
public:
    Screenshooter(QQuickWindow *window, QString dir, QObject *parent = nullptr);
    void start(int firstDelayMs = 1200);

signals:
    void finished(int failures);

private:
    void next();
    QQuickWindow *window_;
    QString dir_;
    QVariantList shots_;
    int index_ = 0;
    int failures_ = 0;
};

} // namespace hxidm::app
