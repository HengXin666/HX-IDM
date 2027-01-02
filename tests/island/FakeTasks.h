// Minimal in-test TaskManager: a table of snapshots the test edits, recording pauseAll / start.
#pragma once

#include <hxidm/services.h>

namespace test {

using namespace hxidm;

class NullBandwidth : public Bandwidth {
public:
    void setGlobalLimit(qint64, qint64) override {}
    void setTaskLimit(TaskId, qint64) override {}
    qint64 acquire(TaskId, qint64 want) override { return want; }
    std::chrono::milliseconds retryAfter(TaskId) const override { return {}; }
    std::pair<qint64, qint64> globalLimit() const override { return {0, 0}; }
    qint64 taskLimit(TaskId) const override { return 0; }
};

class NullRegistry : public Registry {
public:
    void addEngine(Engine *) override {}
    void addResolver(Resolver *) override {}
    void addAccelerator(Accelerator *) override {}
    void addHook(Hook *) override {}
    Engine *engineFor(const TaskSpec &) const override { return nullptr; }
    QList<Resolver *> resolversFor(const QUrl &) const override { return {}; }
    QList<Accelerator *> acceleratorsFor(const TaskSpec &) const override { return {}; }
    QList<Hook *> hooks() const override { return {}; }
    void addCookieSource(CookieSource *) override {}
    QList<CookieSource *> cookieSources() const override { return {}; }
    QList<Engine *> engines() const override { return {}; }
};

class FakeTasks : public TaskManager {
public:
    QHash<TaskId, TaskSnapshot> table;
    QList<TaskId> started;
    int pauseAllCalls = 0;

    TaskSnapshot &put(std::uint64_t id, TaskState state, const QString &name, qint64 done = 0, qint64 total = -1,
                      qint64 down = 0)
    {
        const bool fresh = !table.contains(TaskId{id});
        TaskSnapshot &t = table[TaskId{id}];
        t.id = TaskId{id};
        t.state = state;
        t.displayName = name;
        t.progress.done = done;
        t.progress.total = total;
        t.progress.downSpeed = down;
        if (fresh)
            emit taskAdded(t.id);
        else
            emit taskChanged(t.id);
        return t;
    }
    void setState(std::uint64_t id, TaskState s)
    {
        table[TaskId{id}].state = s;
        emit taskChanged(TaskId{id});
    }
    void setSpeed(std::uint64_t id, qint64 down)
    {
        table[TaskId{id}].progress.downSpeed = down;
        emit taskChanged(TaskId{id});
    }

    TaskId add(TaskSpec) override { return {}; }
    void start(TaskId id) override
    {
        started.append(id);
        setState(id.value, TaskState::Queued);
    }
    void pause(TaskId) override {}
    void remove(TaskId id, bool) override
    {
        table.remove(id);
        emit taskRemoved(id);
    }
    void startAll() override {}
    void pauseAll() override
    {
        ++pauseAllCalls;
        for (TaskSnapshot &t : table)
            if (t.state == TaskState::Downloading) {
                t.state = TaskState::Paused;
                emit taskChanged(t.id);
            }
    }
    void resolveSelection(TaskId, QList<qint32>) override {}
    void setFileWanted(TaskId, qint32, bool) override {}
    void moveToQueue(TaskId, const QString &) override {}
    void addMirror(TaskId, const QString &) override {}
    QList<TaskSnapshot> tasks() const override
    {
        QList<TaskSnapshot> out = table.values();
        std::sort(out.begin(), out.end(), [](auto &a, auto &b) { return a.id < b.id; });
        return out;
    }
    std::optional<TaskSnapshot> task(TaskId id) const override
    {
        const auto it = table.constFind(id);
        return it == table.constEnd() ? std::nullopt : std::optional<TaskSnapshot>(*it);
    }
    QList<QueueConfig> queues() const override { return {}; }
    void setQueue(const QueueConfig &) override {}
    Registry &registry() override { return m_registry; }
    Bandwidth &bandwidth() override { return m_bandwidth; }

private:
    NullRegistry m_registry;
    NullBandwidth m_bandwidth;
};

} // namespace test
