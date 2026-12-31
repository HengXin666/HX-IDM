// Public entry points of the streaming media engines (HLS, DASH). Owner: W8. Contract: docs/ARCHITECTURE.md §3.
// Usage: registry.addEngine(hxidm::media::makeHlsEngine().release());
//
// Options read from TaskSpec::options:
//   mediaType      "hls" | "dash"      force this engine (score 100)
//   maxConnections int, default 8       parallel fragment downloads
//   variant        "best" | "worst" | index   HLS master playlist choice; absent = selectionRequired
//   retries        int, default 4       attempts per fragment
#pragma once

#include <hxidm/engine.h>

#include <memory>

namespace hxidm::media {

std::unique_ptr<hxidm::Engine> makeHlsEngine();   // id "hls"
std::unique_ptr<hxidm::Engine> makeDashEngine();  // id "dash"

} // namespace hxidm::media
