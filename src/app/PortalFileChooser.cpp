#include "PortalFileChooser.h"

#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFile>
#include <QLoggingCategory>
#include <QUrl>

Q_LOGGING_CATEGORY(lcPortal, "hxidm.picker.portal")

namespace hxidm::app {

namespace {
constexpr auto kService = "org.freedesktop.portal.Desktop";
constexpr auto kPath = "/org/freedesktop/portal/desktop";
constexpr auto kInterface = "org.freedesktop.portal.FileChooser";
constexpr auto kRequestInterface = "org.freedesktop.portal.Request";
constexpr int kCallTimeoutMs = 25000;   // the method returns the request handle at once; the dialog answers later

enum PortalResponse : uint { Success = 0, Cancelled = 1 };

QString nextToken()
{
    static uint counter = 0;
    return QStringLiteral("hxidm%1").arg(++counter);
}

QString requestPath(const QDBusConnection &bus, const QString &token)
{
    QString sender = bus.baseService().mid(1);   // ":1.42" -> "1_42"
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    return QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
}
} // namespace

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilterPattern &p)
{
    arg.beginStructure();
    arg << p.type << p.pattern;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilterPattern &p)
{
    arg.beginStructure();
    arg >> p.type >> p.pattern;
    arg.endStructure();
    return arg;
}

QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilter &f)
{
    arg.beginStructure();
    arg << f.name << f.patterns;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilter &f)
{
    arg.beginStructure();
    arg >> f.name >> f.patterns;
    arg.endStructure();
    return arg;
}

void registerPortalTypes()
{
    static const bool once = [] {
        qDBusRegisterMetaType<PortalFilterPattern>();
        qDBusRegisterMetaType<QList<PortalFilterPattern>>();
        qDBusRegisterMetaType<PortalFilter>();
        qDBusRegisterMetaType<QList<PortalFilter>>();
        return true;
    }();
    Q_UNUSED(once);
}

QVariantMap portalOptions(const PickRequest &request, const QString &handleToken)
{
    using Kind = PickRequest::Kind;
    QVariantMap o{{QStringLiteral("handle_token"), handleToken}, {QStringLiteral("modal"), true}};
    if (request.kind == Kind::OpenFiles)
        o.insert(QStringLiteral("multiple"), true);
    if (request.kind == Kind::Folder)
        o.insert(QStringLiteral("directory"), true);
    if (!request.folder.isEmpty())
        o.insert(QStringLiteral("current_folder"), QFile::encodeName(request.folder) + '\0');
    if (request.kind == Kind::SaveFile && !request.name.isEmpty())
        o.insert(QStringLiteral("current_name"), request.name);
    if (!request.acceptLabel.isEmpty())
        o.insert(QStringLiteral("accept_label"), request.acceptLabel);
    if (!request.filters.isEmpty() && request.kind != Kind::Folder) {
        QList<PortalFilter> filters;
        for (const PickFilter &f : request.filters) {
            PortalFilter pf{f.name, {}};
            for (const QString &glob : f.patterns)
                pf.patterns.append({0, glob});
            filters.append(pf);
        }
        o.insert(QStringLiteral("filters"), QVariant::fromValue(filters));
    }
    return o;
}

void PortalFileChooser::start(QDBusConnection bus, const PickRequest &request, QObject *owner, PickDone done)
{
    auto *chooser = new PortalFileChooser(std::move(bus), std::move(done), owner);
    chooser->call(request);
}

PortalFileChooser::PortalFileChooser(QDBusConnection bus, PickDone done, QObject *owner)
    : QObject(owner), bus_(std::move(bus)), done_(std::move(done))
{
}

void PortalFileChooser::call(const PickRequest &request)
{
    if (!bus_.isConnected())
        return finish(PickOutcome::Unavailable);
    registerPortalTypes();
    const QString token = nextToken();
    watch(requestPath(bus_, token));
    const bool save = request.kind == PickRequest::Kind::SaveFile;
    QDBusMessage msg = QDBusMessage::createMethodCall(QLatin1String(kService), QLatin1String(kPath),
                                                      QLatin1String(kInterface),
                                                      save ? QStringLiteral("SaveFile") : QStringLiteral("OpenFile"));
    msg << QString() << request.title << portalOptions(request, token);
    auto *watcher = new QDBusPendingCallWatcher(bus_.asyncCall(msg, kCallTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusPendingReply<QDBusObjectPath> reply = *w;
        if (reply.isError()) {
            qCInfo(lcPortal) << "portal FileChooser unavailable:" << reply.error().name() << reply.error().message();
            return finish(PickOutcome::Unavailable);
        }
        if (const QString handle = reply.value().path(); handle != watched_)
            watch(handle);   // an old portal that ignores handle_token
    });
}

void PortalFileChooser::watch(const QString &path)
{
    if (!watched_.isEmpty())
        bus_.disconnect(QString(), watched_, QLatin1String(kRequestInterface), QStringLiteral("Response"), this,
                        SLOT(onResponse(uint, QVariantMap)));
    watched_ = path;
    bus_.connect(QString(), watched_, QLatin1String(kRequestInterface), QStringLiteral("Response"), this,
                 SLOT(onResponse(uint, QVariantMap)));
}

void PortalFileChooser::onResponse(uint response, const QVariantMap &results)
{
    if (response == Cancelled)
        return finish(PickOutcome::Picked);
    if (response != Success) {
        qCInfo(lcPortal) << "portal request ended with response" << response;
        return finish(PickOutcome::Unavailable);
    }
    QStringList paths;
    for (const QString &uri : results.value(QStringLiteral("uris")).toStringList())
        if (const QString local = QUrl(uri).toLocalFile(); !local.isEmpty())
            paths.append(local);
    finish(PickOutcome::Picked, paths);
}

void PortalFileChooser::finish(PickOutcome outcome, const QStringList &paths)
{
    if (finished_)
        return;
    finished_ = true;
    if (!watched_.isEmpty())
        bus_.disconnect(QString(), watched_, QLatin1String(kRequestInterface), QStringLiteral("Response"), this,
                        SLOT(onResponse(uint, QVariantMap)));
    deleteLater();
    done_(outcome, paths);
}

} // namespace hxidm::app
