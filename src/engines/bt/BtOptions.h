// Parsed engine settings and per-task options. QVariantMap is read here only (parse at the boundary).
#pragma once

#include <hxidm/types.h>

#include <QStringList>

namespace hxidm::bt {

struct SessionOptions {
    QString listenInterfaces;   // libtorrent "ip:port,..." form
    bool dht = true;
    bool lsd = true;
    bool upnp = true;
    bool natpmp = true;
    bool pex = true;
    QStringList extraTrackers;
    qint64 downloadRateLimit = 0;
    qint64 uploadRateLimit = 0;

    static SessionOptions parse(const QVariantMap &settings);
};

struct TaskOptions {
    bool autoSelectAll = false;
    double seedRatio = 1.0;     // < 0 = unlimited, 0 = no seeding
    int seedMinutes = 0;        // 0 = no time limit
    QStringList webSeeds;       // spec.mirrors + options.webSeeds
    QStringList trackers;
    QStringList peers;          // "ip:port", connected directly after add
    qint64 downloadLimit = 0;
    qint64 uploadLimit = 0;

    static TaskOptions parse(const TaskSpec &spec);
};

} // namespace hxidm::bt
