#include "BtOptions.h"

#include <QRegularExpression>

namespace hxidm::bt {
namespace {

QStringList stringList(const QVariant &v)
{
    if (v.typeId() == QMetaType::QString)
        return v.toString().split(QRegularExpression(QStringLiteral("[\\s,]+")), Qt::SkipEmptyParts);
    return v.toStringList();
}

bool flag(const QVariantMap &m, const char *key, bool fallback)
{
    const auto it = m.find(QLatin1String(key));
    return it == m.end() ? fallback : it->toBool();
}

} // namespace

SessionOptions SessionOptions::parse(const QVariantMap &s)
{
    SessionOptions o;
    const int port = s.value(QStringLiteral("listenPort"), 6881).toInt();
    o.listenInterfaces = s.value(QStringLiteral("listenInterfaces"),
                                 QStringLiteral("0.0.0.0:%1,[::]:%1").arg(port)).toString();
    o.dht = flag(s, "dht", true);
    o.lsd = flag(s, "lsd", true);
    o.upnp = flag(s, "upnp", true);
    o.natpmp = flag(s, "natpmp", true);
    o.pex = flag(s, "pex", true);
    o.extraTrackers = stringList(s.value(QStringLiteral("extraTrackers")));
    o.downloadRateLimit = s.value(QStringLiteral("downloadRateLimit")).toLongLong();
    o.uploadRateLimit = s.value(QStringLiteral("uploadRateLimit")).toLongLong();
    return o;
}

TaskOptions TaskOptions::parse(const TaskSpec &spec)
{
    const QVariantMap &m = spec.options;
    TaskOptions o;
    o.autoSelectAll = flag(m, "autoSelectAll", false);
    o.seedRatio = m.value(QStringLiteral("seedRatio"), 1.0).toDouble();
    o.seedMinutes = m.value(QStringLiteral("seedMinutes"), 0).toInt();
    o.webSeeds = spec.mirrors + stringList(m.value(QStringLiteral("webSeeds")));
    o.webSeeds.removeDuplicates();
    o.trackers = stringList(m.value(QStringLiteral("trackers")));
    o.peers = stringList(m.value(QStringLiteral("peers")));
    o.downloadLimit = m.value(QStringLiteral("downloadLimit")).toLongLong();
    o.uploadLimit = m.value(QStringLiteral("uploadLimit")).toLongLong();
    return o;
}

} // namespace hxidm::bt
