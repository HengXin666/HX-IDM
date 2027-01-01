// BitTorrent / magnet engine (id "bt") on libtorrent-rasterbar 2.x. Contract: docs/ARCHITECTURE.md §3.
// Usage: registry.addEngine(hxidm::bt::makeEngine(stateDir).release());
// settings (optional, session-wide): listenPort (int, 0 = random, default 6881), listenInterfaces ("ip:port,..."),
// dht / lsd / upnp / natpmp / pex (bool, default true), extraTrackers (QStringList),
// downloadRateLimit / uploadRateLimit (bytes/s, 0 = unlimited).
// Per task (TaskSpec::options): autoSelectAll, seedRatio (default 1.0, < 0 = unlimited), seedMinutes (0 = no time
// limit), webSeeds, trackers, peers ("ip:port"), downloadLimit / uploadLimit (bytes/s).
#pragma once

#include <hxidm/engine.h>

#include <QVariantMap>
#include <memory>

namespace hxidm::bt {

std::unique_ptr<hxidm::Engine> makeEngine(const QString &stateDir, const QVariantMap &settings = {});

} // namespace hxidm::bt
