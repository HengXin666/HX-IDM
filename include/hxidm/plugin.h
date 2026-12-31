// Extension contract: engines, resolvers (site sniffing + parsing), accelerators (netdisk / mirror),
// and event hooks. Contract: docs/ARCHITECTURE.md §4.
// C++ plugins: a Qt plugin (.so/.dll) implementing hxidm::Plugin, loaded from <data>/plugins and ./plugins.
// Script plugins: a folder with manifest.json + main.js, wrapped by plugin/JsPlugin into the same interfaces.
#pragma once

#include <hxidm/engine.h>

#include <QFuture>
#include <QJsonObject>
#include <QtPlugin>

namespace hxidm {

// One downloadable thing a resolver found on a page or behind a share link.
struct ResolvedItem {
    QString title;
    QString url;                          // direct url, magnet, or another resolvable url
    qint64 size = -1;
    QHash<QString, QString> headers;      // cookies / referer the direct url needs
    QStringList mirrors;
    QString mime;
    QVariantMap extra;                    // quality, duration, expiry, ...
};

struct ResolveResult {
    QList<ResolvedItem> items;
    QString error;                        // empty on success
    bool needsLogin = false;              // resolver wants credentials (plugin settings page)
};

// Turns a page / share url into downloadable items. Examples: a video site sniffer, a netdisk share parser.
class Resolver {
public:
    virtual ~Resolver() = default;
    virtual QString id() const = 0;
    virtual QString name() const = 0;
    virtual bool matches(const QUrl &url) const = 0;     // cheap, called on every added url
    virtual QFuture<ResolveResult> resolve(const QUrl &url, const QHash<QString, QString> &headers) = 0;
};

// Rewrites or augments a spec before it starts: extra mirrors, a faster direct link from a
// netdisk accelerator, CDN node choice, auth headers. Runs after resolvers, in priority order.
class Accelerator {
public:
    virtual ~Accelerator() = default;
    virtual QString id() const = 0;
    virtual int priority() const { return 0; }
    virtual bool applies(const TaskSpec &spec) const = 0;
    virtual QFuture<TaskSpec> accelerate(TaskSpec spec) = 0;
};

// Task lifecycle events, for webhooks, notifications, post-processing (unzip, move, ffmpeg merge).
struct TaskEvent {
    enum class Kind : std::uint8_t { Added, Started, Paused, Completed, Failed, Removed };
    Kind kind;
    TaskSnapshot task;
};

class Hook {
public:
    virtual ~Hook() = default;
    virtual QString id() const = 0;
    virtual void onEvent(const TaskEvent &event) = 0;
};

struct PluginInfo {
    QString id;                           // reverse-dns-ish, unique: "hx.baidu-netdisk"
    QString name;
    QString version;
    QString description;
    QJsonObject settingsSchema;           // JSON-schema-like; rendered by the settings page
};

class Plugin {
public:
    virtual ~Plugin() = default;
    virtual PluginInfo info() const = 0;
    virtual void configure(const QJsonObject &settings) { Q_UNUSED(settings) }
    virtual QList<Engine *> engines() { return {}; }          // plugin keeps ownership
    virtual QList<Resolver *> resolvers() { return {}; }
    virtual QList<Accelerator *> accelerators() { return {}; }
    virtual QList<Hook *> hooks() { return {}; }
};

} // namespace hxidm

#define HxIdmPlugin_iid "org.hx.idm.Plugin/1.0"
Q_DECLARE_INTERFACE(hxidm::Plugin, HxIdmPlugin_iid)
