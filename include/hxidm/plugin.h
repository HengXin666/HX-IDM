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
    // Matching resolvers run in priority order (higher first, ties in registration order); the first one that
    // returns items wins. A catch-all (a page sniffer) takes a negative one so site resolvers go before it.
    virtual int priority() const { return 0; }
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

// A server a plugin depends on to get a direct link (a netdisk's own API, a third-party parse site).
// The host checks each one and the UI shows 可用 / 不可用 / 需登录 / 限流 / 未知. Contract: ARCHITECTURE §4.1.
enum class UpstreamKind : std::uint8_t {
    OfficialApi,        // the site's own API, works without an account
    NeedsLogin,         // the site's own API with the user's login (cookie)
    ThirdPartyParse,    // someone else's parse server: opt-in, never probed in the background
};

enum class UpstreamHealth : std::uint8_t { Unknown, Ok, Down, NeedsLogin, RateLimited };

// Declarative probe the host runs itself when the plugin does not override probeUpstream().
// Classification: network error / 5xx -> Down, 429 or rateLimitPattern -> RateLimited,
// 401 / 403 or loginPattern -> NeedsLogin, okPattern set but missing -> Down, else 2xx/3xx -> Ok.
struct UpstreamProbe {
    QUrl url;                             // empty = no declarative probe
    QString method = QStringLiteral("GET");
    QHash<QString, QString> headers;
    QString cookieDomain;                 // send the plugin's cookie for this domain (settings.cookies / cookie)
    QString loginPattern;                 // regexes on the response body
    QString rateLimitPattern;
    QString okPattern;
};

struct Upstream {
    QString id;                           // unique within the plugin
    QString name;
    QUrl url;
    UpstreamKind kind = UpstreamKind::OfficialApi;
    QString note;
    UpstreamProbe probe;
};

struct UpstreamStatus {
    UpstreamHealth health = UpstreamHealth::Unknown;
    QString error;                        // why, when not Ok
    QDateTime checkedAt;                  // invalid = never checked
    int latencyMs = -1;
};

// A page open in the user's browser, as a CookieSource that reads a browser session sees it.
struct BrowserPage {
    QString url;
    QString title;
    int window = 0;                       // 0-based window order in the session
    int index = 0;                        // 0-based tab order in its window
    bool active = false;                  // the selected tab of its window
};

// The user's own login state for a url, read from a browser on this machine (Firefox profile, ...). Core asks
// the sources, highest priority first, for a `Cookie` header before Resolver::resolve and before a job starts,
// whenever the headers have none; the first non-empty answer is used and is never persisted by core.
// Thread-safe: may be called from any thread. Values never go to logs. Contract: ARCHITECTURE §4.2.
class CookieSource {
public:
    virtual ~CookieSource() = default;
    virtual QString id() const = 0;
    virtual QString name() const = 0;
    virtual int priority() const { return 0; }
    // "a=1; b=2" for this url (domain / path / secure matched like a browser, expired dropped); empty = none,
    // also when the user switched this site off in the plugin's settings.
    virtual QString cookieHeaderFor(const QUrl &url) const = 0;
    // The pages open in that browser now (window order, tab order); empty when the source has no session.
    virtual QList<BrowserPage> openPages() const { return {}; }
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
    virtual QList<Upstream> upstreams() const { return {}; }
    virtual QList<CookieSource *> cookieSources() { return {}; }   // plugin keeps ownership
    // Custom health check; nullopt lets the host run Upstream::probe.
    virtual std::optional<QFuture<UpstreamStatus>> probeUpstream(const QString &upstreamId)
    {
        Q_UNUSED(upstreamId)
        return std::nullopt;
    }
};

} // namespace hxidm

// 1.1: Plugin::upstreams / probeUpstream (vtable grew, so 1.0 libraries are skipped, not called).
// 1.2: Resolver::priority. 1.3: Plugin::cookieSources / CookieSource (#32).
#define HxIdmPlugin_iid "org.hx.idm.Plugin/1.3"
Q_DECLARE_INTERFACE(hxidm::Plugin, HxIdmPlugin_iid)
