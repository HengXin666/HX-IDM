// Core services every module may call. Implementations live in src/core (owner: W3).
// Contract: docs/ARCHITECTURE.md §2, §5.
#pragma once

#include <hxidm/plugin.h>

#include <QObject>
#include <chrono>
#include <utility>

namespace hxidm {

// Global + per-task token bucket. Engines call acquire() before writing/reading payload bytes and
// read the grant; 0 limit = unlimited. Thread-safe.
class Bandwidth {
public:
    virtual ~Bandwidth() = default;
    virtual void setGlobalLimit(qint64 downBytesPerSec, qint64 upBytesPerSec) = 0;
    virtual void setTaskLimit(TaskId id, qint64 downBytesPerSec) = 0;
    // Returns how many of `want` bytes may be consumed now (>= 0). Never blocks.
    virtual qint64 acquire(TaskId id, qint64 want) = 0;
    virtual std::chrono::milliseconds retryAfter(TaskId id) const = 0;
    // Read-back of what is set, so an engine with its own shaper (libtorrent) mirrors it exactly. 0 = unlimited.
    virtual std::pair<qint64, qint64> globalLimit() const = 0;   // {down, up} bytes/s
    virtual qint64 taskLimit(TaskId id) const = 0;               // down bytes/s
};

// Every engine, resolver, accelerator and hook, built-in or plugin.
class Registry {
public:
    virtual ~Registry() = default;
    virtual void addEngine(Engine *e) = 0;
    virtual void addResolver(Resolver *r) = 0;
    virtual void addAccelerator(Accelerator *a) = 0;
    virtual void addHook(Hook *h) = 0;
    virtual Engine *engineFor(const TaskSpec &spec) const = 0;  // highest score, or spec.engine
    virtual QList<Resolver *> resolversFor(const QUrl &url) const = 0;   // by Resolver::priority(), ties in add order
    virtual QList<Accelerator *> acceleratorsFor(const TaskSpec &spec) const = 0;
    virtual QList<Hook *> hooks() const = 0;
    virtual QList<Engine *> engines() const = 0;
    virtual void addCookieSource(CookieSource *c) = 0;
    virtual QList<CookieSource *> cookieSources() const = 0;   // by CookieSource::priority(), ties in add order
};

// The Cookie header the registry's cookie sources give for url (first non-empty, by priority); empty = none.
inline QString cookieHeaderFor(const Registry &registry, const QUrl &url)
{
    if (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https"))
        return {};
    for (CookieSource *c : registry.cookieSources()) {
        QString v = c->cookieHeaderFor(url);
        if (!v.isEmpty())
            return v;
    }
    return {};
}

// headers plus the registry's Cookie for url, unless they already carry one (any letter case).
inline QHash<QString, QString> withCookieFor(const Registry &registry, const QUrl &url, QHash<QString, QString> headers)
{
    for (auto it = headers.cbegin(); it != headers.cend(); ++it) {
        if (it.key().compare(QLatin1String("cookie"), Qt::CaseInsensitive) == 0)
            return headers;
    }
    if (QString c = cookieHeaderFor(registry, url); !c.isEmpty())
        headers.insert(QStringLiteral("Cookie"), c);
    return headers;
}

struct QueueConfig {
    QString name;
    int maxActive = 3;
    qint64 speedLimit = 0;                  // bytes/s, 0 = none
    QString scheduleCron;                   // empty = always; "0 2 * * *" = start at 02:00
    QString stopCron;
};

// The only writer of task state. UI (W5), API (W7), CLI and plugins go through this.
class TaskManager : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual TaskId add(TaskSpec spec) = 0;                       // runs resolvers + accelerators first
    virtual void start(TaskId id) = 0;
    virtual void pause(TaskId id) = 0;
    virtual void remove(TaskId id, bool deleteFiles) = 0;
    virtual void startAll() = 0;
    virtual void pauseAll() = 0;
    virtual void resolveSelection(TaskId id, QList<qint32> wantedIndices) = 0;
    virtual void setFileWanted(TaskId id, qint32 index, bool wanted) = 0;
    virtual void moveToQueue(TaskId id, const QString &queue) = 0;
    virtual void addMirror(TaskId id, const QString &url) = 0;   // also BEP 19 web seed for bt

    virtual QList<TaskSnapshot> tasks() const = 0;
    virtual std::optional<TaskSnapshot> task(TaskId id) const = 0;
    virtual QList<QueueConfig> queues() const = 0;
    virtual void setQueue(const QueueConfig &q) = 0;

    virtual Registry &registry() = 0;
    virtual Bandwidth &bandwidth() = 0;

signals:
    void taskAdded(hxidm::TaskId id);
    void taskChanged(hxidm::TaskId id);          // coalesced, at most 4 Hz per task
    void taskRemoved(hxidm::TaskId id);
    void event(const hxidm::TaskEvent &e);
};

} // namespace hxidm
