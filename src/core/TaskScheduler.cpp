// Scheduling side of TaskManagerImpl: queue slots and windows, retries, progress polling, resume saves.
#include "TaskManagerImpl.h"

namespace hxidm::core {

namespace {
bool progressDiffers(const TaskProgress &a, const TaskProgress &b)
{
    return a.done != b.done || a.total != b.total || a.downSpeed != b.downSpeed || a.upSpeed != b.upSpeed
        || a.connections != b.connections || a.seeds != b.seeds || a.map.levels != b.map.levels;
}

bool filesDiffer(const QList<FileEntry> &a, const QList<FileEntry> &b)
{
    if (a.size() != b.size())
        return true;
    for (qsizetype i = 0; i < a.size(); ++i) {
        const auto &x = a[i], &y = b[i];
        if (x.index != y.index || x.path != y.path || x.size != y.size || x.done != y.done || x.wanted != y.wanted
            || x.priority != y.priority)
            return true;
    }
    return false;
}
} // namespace

void TaskManagerImpl::scheduleSoon()
{
    if (m_tickPending)
        return;
    m_tickPending = true;
    QTimer::singleShot(0, this, [this] { tick(); });
}

void TaskManagerImpl::tick()
{
    m_tickPending = false;
    if (m_inTick) {
        scheduleSoon();
        return;
    }
    m_inTick = true;
    const QDateTime current = now();
    QList<TaskId> due;
    for (auto &[id, t] : m_tasks) {
        if (t->snap().state == TaskState::Failed && t->retryAt && *t->retryAt <= current)
            due.append(t->snap().id);
    }
    for (TaskId id : due) {
        Task *t = find(id);
        t->retryAt.reset();
        t->snap().error = {};
        fire(*t, StateEvent::Requeue);
    }
    for (auto &[name, q] : m_queues) {
        bool hasWork = false;
        for (const auto &[id, t] : m_tasks) {
            const auto &s = t->rec.snapshot;
            hasWork = hasWork || (s.spec.queue == name && (s.state == TaskState::Queued || holdsSlot(s.state)));
        }
        fillQueue(q, q.window.update(m_lastTick, current, hasWork));
    }
    m_lastTick = current;
    m_inTick = false;
}

void TaskManagerImpl::fillQueue(Queue &q, bool open)
{
    QList<TaskId> active, queued;
    for (const auto &[id, t] : m_tasks) {
        const auto &s = t->rec.snapshot;
        if (s.spec.queue != q.config.name)
            continue;
        if (holdsSlot(s.state))
            active.append(s.id);
        else if (s.state == TaskState::Queued)
            queued.append(s.id);
    }
    if (!open) {
        for (TaskId id : active)
            requeueActive(*find(id));
        return;
    }
    qsizetype running = active.size();
    for (TaskId id : queued) {
        if (running >= q.config.maxActive)
            break;
        if (Task *t = find(id); t && t->snap().state == TaskState::Queued) {
            activate(*t);
            ++running;
        }
    }
}

void TaskManagerImpl::requeueActive(Task &t)
{
    if (!fire(t, StateEvent::Requeue))
        return;
    ++t.generation;
    if (t.job) {
        t.job->pause();
        t.rec.resume = t.job->saveState();
        persist(t);
    }
}

void TaskManagerImpl::pollProgress()
{
    for (auto &[id, t] : m_tasks) {
        if (t->job) {
            const TaskProgress p = t->job->progress();
            if (progressDiffers(p, t->snap().progress)) {
                t->snap().progress = p;
                t->dirty = true;
            }
            auto files = t->job->files();
            if (!files.isEmpty() && filesDiffer(files, t->snap().files)) {
                t->snap().files = std::move(files);
                t->dirty = true;
            }
        }
    }
    QList<TaskId> changed;
    for (auto &[id, t] : m_tasks) {
        if (t->dirty) {
            t->dirty = false;
            changed.append(t->snap().id);
        }
    }
    for (TaskId id : changed)
        emit taskChanged(id);
}

void TaskManagerImpl::saveResumeBlobs()
{
    for (auto &[id, t] : m_tasks) {
        const TaskState s = t->snap().state;
        if (!t->job || !(holdsSlot(s) || s == TaskState::Seeding))
            continue;
        t->rec.resume = t->job->saveState();
        m_store.saveResume(t->snap().id, t->rec.resume, t->snap().progress.done, t->snap().progress.total);
    }
}

} // namespace hxidm::core
