// Fixtures for tst_upstreams: script plugins whose upstreams point at the fake server's health routes.
#pragma once

#include "testdata.h"

namespace testupstreams {

// %1 = fake server origin (http://127.0.0.1:port)
inline constexpr auto kDeclManifest = R"({
  "id": "t.decl", "name": "声明式", "kind": "resolver", "matches": ["^https?://pan\\.decl\\.test/s/"],
  "upstreams": [
    {"id": "ok", "name": "官方 API", "url": "%1", "kind": "official-api",
     "probe": {"url": "/health/ok", "okPattern": "\"code\":\\s*0"}},
    {"id": "down", "url": "%1", "probe": {"url": "/health/down"}},
    {"id": "login", "url": "%1", "kind": "needs-login", "probe": {"url": "/health/login", "loginPattern": "31001"}},
    {"id": "limited", "url": "%1", "probe": {"url": "/health/limited"}},
    {"id": "cookie", "url": "%1", "kind": "needs-login", "probe": {"url": "/health/cookie", "cookieDomain": "decl.test"}},
    {"id": "garbled", "url": "%1", "probe": {"url": "/health/garbled", "okPattern": "\"code\":\\s*0"}},
    {"id": "nothing", "url": "%1"},
    {"id": "third", "name": "第三方解析", "url": "%1", "kind": "third-party-parse", "probe": {"url": "/health/third"}}
  ]
})";

inline constexpr auto kDeclJs = "function resolve(url) { return []; }";

inline constexpr auto kCustomManifest = R"({
  "id": "t.custom", "kind": "resolver", "matches": ["^https?://pan\\.custom\\.test/"],
  "settings": {"properties": {"base": {"type": "string", "default": "%1"}}},
  "upstreams": [{"id": "api", "url": "%1", "kind": "needs-login"}, {"id": "broken", "url": "%1"}]
})";

inline constexpr auto kCustomJs = R"JS(
function resolve(url) { return []; }
function* probe(id) {
  if (id === 'broken') throw new Error('boom');
  const res = yield hx.fetch(hx.settings.base + '/health/limited');
  return res.status === 429 ? { health: 'rate-limited', error: '慢点' } : 'ok';
}
)JS";

inline constexpr auto kBadManifest = R"({"id": "t.bad", "kind": "resolver", "upstreams": [{"id": "a", "kind": "magic"}]})";

inline void writePlugin(const QString &root, const QString &dir, const QString &manifest, const QByteArray &js)
{
    QDir(root).mkpath(dir);
    testdata::writeFile(root + '/' + dir + "/manifest.json", manifest.toUtf8());
    testdata::writeFile(root + '/' + dir + "/main.js", js);
}

} // namespace testupstreams
