// Upstreams at the JSON boundary: the manifest's "upstreams" array, a script's probe() answer, and the
// names the UI and API use for kinds and health states.
#pragma once

#include <hxidm/plugin.h>

#include <variant>

namespace hxidm::plugin {

// manifest.json "upstreams": [{ id, name, url, kind: official-api | needs-login | third-party-parse, note,
//   probe: { url, method, headers, cookieDomain, loginPattern, rateLimitPattern, okPattern } }]
std::variant<QList<Upstream>, QString> parseUpstreams(const QJsonValue &value);

// probe(upstreamId) answer: "ok" | "down" | "needs-login" | "rate-limited" | "unknown",
// or { health, error }.
UpstreamStatus upstreamStatusFromJson(const QJsonValue &value);

QString upstreamKindName(UpstreamKind kind);
QString upstreamHealthName(UpstreamHealth health);
std::optional<UpstreamHealth> upstreamHealthFromName(const QString &name);

} // namespace hxidm::plugin
