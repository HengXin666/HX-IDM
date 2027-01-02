// In-memory TaskManager for API tests: implements the services.h contract with simple state moves.
#pragma once

#include <hxidm/services.h>

#include <QMap>

class FakeEngine : public hxidm::Engine {
public:
    explicit FakeEngine(QString id, QStringList schemes) : m_id(std::move(id)), m_schemes(std::move(schemes)) {}
    QString id() const override { return m_id; }
    QStringList schemes() const override { return m_schemes; }
    int score(const hxidm::TaskSpec &) const override { return 1; }
    std::unique_ptr<hxidm::Job> createJob(const hxidm::JobContext &) override { return nullptr; }

private:
    QString m_id;
    QStringList m_schemes;
};

class FakeRegistry : public hxidm::Registry {
public:
    FakeRegistry() : m_http("http", {"http", "https", "ftp"}), m_bt("bt", {"magnet"}) {}
    void addEngine(hxidm::Engine *) override {}
    void addResolver(hxidm::Resolver *) override {}
    void addAccelerator(hxidm::Accelerator *) override {}
    void addHook(hxidm::Hook *) override {}
    hxidm::Engine *engineFor(const hxidm::TaskSpec &) const override { return nullptr; }
    QList<hxidm::Resolver *> resolversFor(const QUrl &) const override { return {}; }
    QList<hxidm::Accelerator *> acceleratorsFor(const hxidm::TaskSpec &) const override { return {}; }
    QList<hxidm::Hook *> hooks() const override { return {}; }
    void addCookieSource(hxidm::CookieSource *) override {}
    QList<hxidm::CookieSource *> cookieSources() const override { return {}; }
    QList<hxidm::Engine *> engines() const override
    {
        return {const_cast<FakeEngine *>(&m_http), const_cast<FakeEngine *>(&m_bt)};
    }

private:
    FakeEngine m_http, m_bt;
};

class FakeBandwidth : public hxidm::Bandwidth {
public:
    void setGlobalLimit(qint64 down, qint64 up) override { downLimit = down, upLimit = up; }
    void setTaskLimit(hxidm::TaskId, qint64) override {}
    qint64 acquire(hxidm::TaskId, qint64 want) override { return want; }
    std::chrono::milliseconds retryAfter(hxidm::TaskId) const override { return {}; }
    std::pair<qint64, qint64> globalLimit() const override { return {downLimit, upLimit}; }
    qint64 taskLimit(hxidm::TaskId) const override { return 0; }
    qint64 downLimit = 0, upLimit = 0;
};

class FakeTaskManager : public hxidm::TaskManager {
public:
    using TaskManager::TaskManager;

    hxidm::TaskId add(hxidm::TaskSpec spec) override
    {
        if (spec.source.isEmpty() || spec.source.startsWith(QLatin1String("bad:")))
            return {};
        hxidm::TaskSnapshot t;
        t.id = hxidm::TaskId{m_next++};
        t.engine = spec.source.startsWith(QLatin1String("magnet:")) || spec.source.endsWith(QLatin1String(".torrent"))
                       ? QStringLiteral("bt")
                       : QStringLiteral("http");
        t.displayName = spec.fileName.isEmpty() ? QUrl(spec.source).fileName() : spec.fileName;
        t.spec = std::move(spec);
        t.createdAt = QDateTime::currentDateTimeUtc();
        m_tasks.insert(t.id.value, t);
        emit taskAdded(t.id);
        return t.id;
    }
    void start(hxidm::TaskId id) override { setState(id, hxidm::TaskState::Downloading); }
    void pause(hxidm::TaskId id) override { setState(id, hxidm::TaskState::Paused); }
    void remove(hxidm::TaskId id, bool deleteFiles) override
    {
        lastRemoveDeletedFiles = deleteFiles;
        if (m_tasks.remove(id.value))
            emit taskRemoved(id);
    }
    void startAll() override
    {
        for (auto &t : m_tasks)
            if (t.state == hxidm::TaskState::Paused || t.state == hxidm::TaskState::Queued)
                t.state = hxidm::TaskState::Downloading;
    }
    void pauseAll() override
    {
        for (auto &t : m_tasks)
            if (t.state == hxidm::TaskState::Downloading || t.state == hxidm::TaskState::Queued)
                t.state = hxidm::TaskState::Paused;
    }
    void resolveSelection(hxidm::TaskId id, QList<qint32> wanted) override
    {
        auto it = m_tasks.find(id.value);
        if (it == m_tasks.end())
            return;
        for (auto &f : it->files)
            f.wanted = wanted.contains(f.index);
        lastSelection = wanted;
        it->state = hxidm::TaskState::Downloading;
    }
    void setFileWanted(hxidm::TaskId, qint32, bool) override {}
    void moveToQueue(hxidm::TaskId id, const QString &q) override { m_tasks[id.value].spec.queue = q; }
    void addMirror(hxidm::TaskId id, const QString &url) override { m_tasks[id.value].spec.mirrors.append(url); }

    QList<hxidm::TaskSnapshot> tasks() const override { return m_tasks.values(); }
    std::optional<hxidm::TaskSnapshot> task(hxidm::TaskId id) const override
    {
        const auto it = m_tasks.find(id.value);
        return it == m_tasks.end() ? std::nullopt : std::optional(*it);
    }
    QList<hxidm::QueueConfig> queues() const override { return m_queues.values(); }
    void setQueue(const hxidm::QueueConfig &q) override { m_queues.insert(q.name, q); }
    hxidm::Registry &registry() override { return m_registry; }
    hxidm::Bandwidth &bandwidth() override { return m_bandwidth; }

    hxidm::TaskSnapshot &raw(hxidm::TaskId id) { return m_tasks[id.value]; }
    void fire(hxidm::TaskEvent::Kind kind, hxidm::TaskId id) { emit event(hxidm::TaskEvent{kind, *task(id)}); }

    FakeBandwidth m_bandwidth;
    QList<qint32> lastSelection;
    bool lastRemoveDeletedFiles = false;

private:
    void setState(hxidm::TaskId id, hxidm::TaskState s)
    {
        if (auto it = m_tasks.find(id.value); it != m_tasks.end()) {
            it->state = s;
            emit taskChanged(id);
        }
    }

    std::uint64_t m_next = 1;
    QMap<std::uint64_t, hxidm::TaskSnapshot> m_tasks;
    QMap<QString, hxidm::QueueConfig> m_queues{{"default", {"default", 3, 0, {}, {}}}};
    FakeRegistry m_registry;
};
