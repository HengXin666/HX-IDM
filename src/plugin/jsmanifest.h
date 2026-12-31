// manifest.json of a script plugin, parsed and validated at the boundary.
#pragma once

#include <hxidm/plugin.h>

#include <QList>
#include <QRegularExpression>
#include <variant>

namespace hxidm::plugin {

enum class JsKind : std::uint8_t { Resolver = 1, Accelerator = 2, Hook = 4 };

struct JsManifest {
    PluginInfo info;
    QString dir;
    QString mainScript;                 // absolute path of main.js
    unsigned kinds = 0;                 // JsKind bits
    QList<QRegularExpression> matches;  // empty = every url
    int priority = 0;
    QList<Upstream> upstreams;          // "upstreams", see upstreamjson.h

    bool has(JsKind k) const { return kinds & unsigned(k); }
    bool matchesUrl(const QString &url) const;
};

// Returns the manifest or a human-readable error.
std::variant<JsManifest, QString> parseJsManifest(const QString &pluginDir);

} // namespace hxidm::plugin
