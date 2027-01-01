// HTTP/HTTPS/FTP segmented download engine (W1). Contract: docs/ARCHITECTURE.md §3.
// Usage: registry.addEngine(hxidm::http::makeEngine().release());
// Engine id "http", schemes http/https/ftp/ftps. Options (TaskSpec::options): maxConnections (1..32, default 16),
// sha256, md5, proxy, userAgent, maxRetries (default 5), caFile (extra CA bundle, PEM).
#pragma once

#include <hxidm/engine.h>

#include <memory>

namespace hxidm::http {

std::unique_ptr<hxidm::Engine> makeEngine();

} // namespace hxidm::http
