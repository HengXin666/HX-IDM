#include "AppSettings.h"

#include <QDir>

namespace hxidm::app {

AppSettings::AppSettings(QObject *parent)
    : QObject(parent), store_(QStringLiteral("HX"), QStringLiteral("HX-IDM")) {}

AppSettings::AppSettings(const QString &file, QObject *parent)
    : QObject(parent), store_(file, QSettings::IniFormat) {}

const QVariantMap &AppSettings::defaults()
{
    static const QVariantMap d = {
        {QStringLiteral("general/startMinimized"), false},
        {QStringLiteral("general/closeToTray"), true},
        {QStringLiteral("general/notifyOnComplete"), true},
        {QStringLiteral("general/clipboardWatch"), false},
        {QStringLiteral("general/pasteOnNew"), true},         // new-download dialog takes the clipboard's links
        {QStringLiteral("island/enabled"), true},             // HX-Island: show transfers on the island
        {QStringLiteral("island/notifyOnComplete"), true},
        {QStringLiteral("download/connections"), 16},   // aria2 -x16 level: per-connection CDN limits (#24)
        {QStringLiteral("download/dir"), QDir::homePath() + QStringLiteral("/Downloads")},
        {QStringLiteral("download/limitDown"), 0},       // KiB/s, 0 = unlimited
        {QStringLiteral("download/limitUp"), 0},
        {QStringLiteral("download/retries"), 5},
        {QStringLiteral("bt/port"), 6881},
        {QStringLiteral("bt/seedRatio"), 1.0},
        {QStringLiteral("bt/seedMinutes"), 60},
        {QStringLiteral("bt/dht"), true},
        {QStringLiteral("queue/scheduleOn"), false},
        {QStringLiteral("api/enabled"), false},
        {QStringLiteral("api/port"), 17800},
        {QStringLiteral("api/token"), QString()},
        {QStringLiteral("hooks/webhookUrl"), QString()},      // POST on every task event when set
        {QStringLiteral("hooks/webhookSecret"), QString()},
        {QStringLiteral("hooks/moveByCategory"), false},
        {QStringLiteral("hooks/categoryRoot"), QString()},
        {QStringLiteral("hooks/command"), QString()},         // run after completion: {path} {name} {dir}
        {QStringLiteral("hooks/remux"), true},
        {QStringLiteral("appearance/theme"), QStringLiteral("system")},
        {QStringLiteral("ui/groupBySeries"), false},
    };
    return d;
}

QVariant AppSettings::value(const QString &key, const QVariant &fallback) const
{
    return store_.value(key, fallback.isValid() ? fallback : defaults().value(key));
}

void AppSettings::setValue(const QString &key, const QVariant &value)
{
    if (store_.value(key) == value && store_.contains(key))
        return;
    store_.setValue(key, value);
    emit changed(key, value);
}

} // namespace hxidm::app
