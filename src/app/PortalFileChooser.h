// PortalFileChooser: org.freedesktop.portal.FileChooser OpenFile / SaveFile over QtDBus. The portal routes the
// request to whatever backend the desktop configured (HX-Erabu on the owner's machine, else KDE / GNOME).
// Subscribes to the Request object's Response before calling (handle_token), so no answer is lost.
//   PortalFileChooser::start(QDBusConnection::sessionBus(), request, this, [](PickOutcome o, QStringList paths) {});
// Unavailable: no session bus, no portal, no FileChooser backend, or the backend ended the request abnormally.
#pragma once

#include "PickRequest.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QMetaType>
#include <QObject>
#include <QVariantMap>

namespace hxidm::app {

// The portal's filter wire format a(sa(us)): (name, [(0 = glob | 1 = mime, pattern)]).
struct PortalFilterPattern {
    uint type = 0;
    QString pattern;
};
struct PortalFilter {
    QString name;
    QList<PortalFilterPattern> patterns;
};
QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilterPattern &p);
const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilterPattern &p);
QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilter &f);
const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilter &f);
void registerPortalTypes();

QVariantMap portalOptions(const PickRequest &request, const QString &handleToken);

class PortalFileChooser : public QObject {
    Q_OBJECT
public:
    static void start(QDBusConnection bus, const PickRequest &request, QObject *owner, PickDone done);

private slots:
    void onResponse(uint response, const QVariantMap &results);

private:
    PortalFileChooser(QDBusConnection bus, PickDone done, QObject *owner);
    void call(const PickRequest &request);
    void watch(const QString &path);
    void finish(PickOutcome outcome, const QStringList &paths = {});

    QDBusConnection bus_;
    PickDone done_;
    QString watched_;
    bool finished_ = false;
};

} // namespace hxidm::app

Q_DECLARE_METATYPE(hxidm::app::PortalFilterPattern)
Q_DECLARE_METATYPE(hxidm::app::PortalFilter)
