// Registry has no remove(): the host registers one long-lived proxy per plugin object and points it at
// the live object while the plugin is enabled. A closed gate or a detached target makes the proxy inert
// (matches/applies false, score 0, hooks dropped), which removes the plugin from effect at runtime.
#pragma once

#include <hxidm/plugin.h>

#include <QReadWriteLock>
#include <atomic>
#include <memory>

namespace hxidm::plugin {

struct PluginGate {
    std::atomic<bool> open{false};
};

template<class T>
class ProxyTarget {
public:
    void attach(T *target, std::shared_ptr<PluginGate> gate)
    {
        QWriteLocker lock(&m_lock);
        m_target = target;
        m_gate = std::move(gate);
    }
    void detach()
    {
        QWriteLocker lock(&m_lock);
        m_target = nullptr;
    }
    // Runs fn(target) under a read lock when live, else returns fallback.
    template<class R, class Fn>
    R with(R fallback, Fn &&fn) const
    {
        QReadLocker lock(&m_lock);
        if (!m_target || !m_gate || !m_gate->open.load())
            return fallback;
        return fn(m_target);
    }

private:
    mutable QReadWriteLock m_lock;
    T *m_target = nullptr;
    std::shared_ptr<PluginGate> m_gate;
};

class ResolverProxy final : public Resolver, public ProxyTarget<Resolver> {
public:
    ResolverProxy(QString id, QString name, int priority)
        : m_id(std::move(id)), m_name(std::move(name)), m_priority(priority) {}
    QString id() const override { return m_id; }
    QString name() const override { return m_name; }
    int priority() const override { return m_priority; }
    void setPriority(int p) { m_priority = p; }
    bool matches(const QUrl &url) const override;
    QFuture<ResolveResult> resolve(const QUrl &url, const QHash<QString, QString> &headers) override;

private:
    QString m_id, m_name;
    std::atomic<int> m_priority;
};

class AcceleratorProxy final : public Accelerator, public ProxyTarget<Accelerator> {
public:
    AcceleratorProxy(QString id, int priority) : m_id(std::move(id)), m_priority(priority) {}
    QString id() const override { return m_id; }
    int priority() const override { return m_priority; }
    void setPriority(int p) { m_priority = p; }
    bool applies(const TaskSpec &spec) const override;
    QFuture<TaskSpec> accelerate(TaskSpec spec) override;

private:
    QString m_id;
    std::atomic<int> m_priority;
};

class HookProxy final : public Hook, public ProxyTarget<Hook> {
public:
    explicit HookProxy(QString id) : m_id(std::move(id)) {}
    QString id() const override { return m_id; }
    void onEvent(const TaskEvent &event) override;

private:
    QString m_id;
};

// A switched-off plugin answers no cookie and no pages.
class CookieSourceProxy final : public CookieSource, public ProxyTarget<CookieSource> {
public:
    CookieSourceProxy(QString id, QString name, int priority)
        : m_id(std::move(id)), m_name(std::move(name)), m_priority(priority) {}
    QString id() const override { return m_id; }
    QString name() const override { return m_name; }
    int priority() const override { return m_priority; }
    void setPriority(int p) { m_priority = p; }
    QString cookieHeaderFor(const QUrl &url) const override;
    QList<BrowserPage> openPages() const override;

private:
    QString m_id, m_name;
    std::atomic<int> m_priority;
};

class EngineProxy final : public Engine, public ProxyTarget<Engine> {
public:
    EngineProxy(QString id, QStringList schemes) : m_id(std::move(id)), m_schemes(std::move(schemes)) {}
    QString id() const override { return m_id; }
    QStringList schemes() const override { return m_schemes; }
    int score(const TaskSpec &spec) const override;
    std::unique_ptr<Job> createJob(const JobContext &ctx) override;
    QFuture<SourceInfo> inspect(const TaskSpec &spec) override;
    QList<TaskAction> actions(const TaskSnapshot &task) const override;
    QFuture<TaskActionResult> runAction(const TaskSnapshot &task, const QString &actionId,
                                        const QVariantMap &args) override;

private:
    QString m_id;
    QStringList m_schemes;
};

} // namespace hxidm::plugin
