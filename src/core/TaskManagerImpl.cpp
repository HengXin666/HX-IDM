#include "TaskManagerImpl.h"

#include "Log.h"
#include "MultiJob.h"
#include "ResolvedItems.h"
#include "SourceParser.h"

#include <QDir>
#include <QUrl>

namespace hxidm::core {

namespace {
const QString kDefaultQueue = QStringLiteral("default");
} // namespace

void TaskManagerImpl::JobDeleter::operator()(Job *job) const
{
    if (!job)
        return;
    job->disconnect();
    job->deleteLater();   // may be called from inside the job's own signal
}

TaskManagerImpl::TaskManagerImpl(TaskManagerOptions options, QObject *parent)
    : TaskManager(parent), m_options(std::move(options))
{
    if (!m_options.clock)
        m_options.clock = [] { return QDateTime::currentDateTime(); };
    QDir().mkpath(m_options.dataDir);
    // A store that fails to open stays closed and untouched; the app refuses to run on it (store().error()).
    m_store.open(QDir(m_options.dataDir).filePath(QStringLiteral("hxidm.sqlite")));
    m_lastTick = now();
    restore();

    // Nothing ticks while idle: poll and resume saves run only while a job runs (armPoll), the scheduler sleeps
    // on a one-shot timer until the next retry or cron fire (armSchedule).
    m_pollTimer.setInterval(m_options.pollInterval);
    m_resumeTimer.setInterval(m_options.resumeSaveInterval);
    m_scheduleTimer.setSingleShot(true);
    m_scheduleTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_pollTimer, &QTimer::timeout, this, &TaskManagerImpl::pollProgress);
    connect(&m_resumeTimer, &QTimer::timeout, this, &TaskManagerImpl::saveResumeBlobs);
    connect(&m_scheduleTimer, &QTimer::timeout, this, &TaskManagerImpl::tick);
    // Engines are registered after construction; the first tick waits for the event loop.
    scheduleSoon();
}

TaskManagerImpl::~TaskManagerImpl()
{
    for (auto &[id, t] : m_tasks) {
        if (!t->job)
            continue;
        if (holdsSlot(t->snap().state))
            t->job->pause();
        t->rec.resume = t->job->saveState();
        persist(*t);
        Job *job = t->job.release();
        job->disconnect();
        delete job;
    }
}

QDateTime TaskManagerImpl::now() const { return m_options.clock(); }

TaskManagerImpl::Task *TaskManagerImpl::find(TaskId id)
{
    auto it = m_tasks.find(id.value);
    return it == m_tasks.end() ? nullptr : it->second.get();
}

const TaskManagerImpl::Task *TaskManagerImpl::find(TaskId id) const
{
    auto it = m_tasks.find(id.value);
    return it == m_tasks.end() ? nullptr : it->second.get();
}

TaskManagerImpl::Queue &TaskManagerImpl::ensureQueue(const QString &name)
{
    auto it = m_queues.find(name);
    if (it != m_queues.end())
        return it->second;
    Queue q;
    q.config.name = name;
    q.window.configure(q.config, now());
    m_store.saveQueue(q.config);
    return m_queues.emplace(name, std::move(q)).first->second;
}

void TaskManagerImpl::restore()
{
    for (const auto &cfg : m_store.loadQueues()) {
        Queue q{cfg, {}};
        q.window.configure(cfg, now());
        m_bandwidth.setQueueLimit(cfg.name, cfg.speedLimit);
        m_queues.insert_or_assign(cfg.name, std::move(q));
    }
    ensureQueue(kDefaultQueue);
    m_nextId = m_store.maxTaskId() + 1;
    for (auto &rec : m_store.loadTasks()) {
        auto t = std::make_unique<Task>();
        t->rec = std::move(rec);
        auto &s = t->snap();
        if (s.spec.queue.isEmpty())
            s.spec.queue = kDefaultQueue;
        ensureQueue(s.spec.queue);
        m_bandwidth.setTaskQueue(s.id, s.spec.queue);
        // An interrupted active task resumes from its blob; a pending selection is asked again.
        if (holdsSlot(s.state) || s.state == TaskState::Selecting || s.state == TaskState::Seeding) {
            if (s.state == TaskState::Selecting && t->rec.stage == PipelineStage::Accelerate)
                t->rec.stage = PipelineStage::Resolve;
            // Saved before files started at once: it was waiting for the user, so it asks again
            if (s.state == TaskState::Selecting && !s.spec.options.contains(QStringLiteral("autoSelect")))
                s.spec.options.insert(QStringLiteral("autoSelect"), false);
            s.state = TaskState::Queued;
            m_store.saveTask(t->rec);
        }
        if (s.state == TaskState::Failed && s.error.retryable && t->rec.retries < m_options.maxRetries)
            t->retryAt = now();
        m_nextId = std::max<quint64>(m_nextId, s.id.value + 1);
        m_tasks.emplace(s.id.value, std::move(t));
    }
}

TaskId TaskManagerImpl::add(TaskSpec spec)
{
    const ParsedSource parsed = SourceParser::parse(spec.source);
    spec.source = parsed.source;
    if (spec.fileName.isEmpty())
        spec.fileName = parsed.fileName;
    if (spec.saveDir.isEmpty())
        spec.saveDir = parsed.saveDir;
    spec.mirrors += parsed.mirrors;
    if (autoSelects(spec)) {   // start right away: every file, the best variant; files are dropped later
        if (!presetWanted(spec) && !spec.options.contains(QStringLiteral("autoSelectAll")))
            spec.options.insert(QStringLiteral("autoSelectAll"), true);
        if (!presetWanted(spec) && !spec.options.contains(QStringLiteral("variant")))   // a preset names it
            spec.options.insert(QStringLiteral("variant"), QStringLiteral("best"));
    }
    const TaskId id = insertTask(std::move(spec), PipelineStage::Resolve, parsed.displayName);
    if (parsed.size >= 0)
        find(id)->snap().progress.total = parsed.size;
    return id;
}

TaskId TaskManagerImpl::insertTask(TaskSpec spec, PipelineStage stage, const QString &displayName)
{
    if (spec.queue.isEmpty())
        spec.queue = kDefaultQueue;
    ensureQueue(spec.queue);
    auto t = std::make_unique<Task>();
    auto &s = t->snap();
    s.id = TaskId{m_nextId++};
    s.displayName = spec.fileName.isEmpty() ? displayName : spec.fileName;
    s.spec = std::move(spec);
    s.state = TaskState::Queued;
    s.createdAt = now();
    t->rec.stage = stage;
    const TaskId id = s.id;
    m_bandwidth.setTaskQueue(id, s.spec.queue);
    Task &ref = *m_tasks.emplace(id.value, std::move(t)).first->second;
    persist(ref);
    emit taskAdded(id);
    publish(TaskEvent::Kind::Added, ref);
    scheduleSoon();
    return id;
}

bool TaskManagerImpl::fire(Task &t, StateEvent ev)
{
    const auto to = transition(t.snap().id, t.snap().state, ev);
    if (!to)
        return false;
    t.snap().state = *to;
    if (*to == TaskState::Completed || *to == TaskState::Seeding)
        t.snap().finishedAt = now();
    persist(t);
    if (!holdsSlot(*to))
        scheduleSoon();
    return true;
}

void TaskManagerImpl::persist(Task &t)
{
    t.dirty = true;
    m_store.saveTask(t.rec);
    armPoll();
}

void TaskManagerImpl::publish(TaskEvent::Kind kind, Task &t)
{
    const TaskEvent e{kind, t.snap()};
    for (Hook *h : m_registry.hooks())
        h->onEvent(e);
    emit event(e);
}

void TaskManagerImpl::start(TaskId id)
{
    Task *t = find(id);
    if (!t)
        return;
    const TaskState s = t->snap().state;
    if (s != TaskState::Paused && s != TaskState::Failed)
        return;
    t->rec.retries = 0;
    t->retryAt.reset();
    t->snap().error = {};
    fire(*t, StateEvent::Requeue);
}

void TaskManagerImpl::pause(TaskId id)
{
    Task *t = find(id);
    if (!t || !fire(*t, StateEvent::Pause))
        return;
    ++t->generation;
    if (t->job) {
        t->job->pause();
        t->rec.resume = t->job->saveState();
        persist(*t);
    }
    publish(TaskEvent::Kind::Paused, *t);
}

void TaskManagerImpl::remove(TaskId id, bool deleteFiles)
{
    auto it = m_tasks.find(id.value);
    if (it == m_tasks.end())
        return;
    std::unique_ptr<Task> t = std::move(it->second);
    m_tasks.erase(it);
    if (!t->job && deleteFiles && MultiJob::isState(t->rec.resume)) {   // its part files outlive the job
        const auto &s = t->snap();
        JobContext ctx{s.id, s.spec, t->rec.resume, &m_bandwidth,
                       QDir(s.spec.saveDir).filePath(QStringLiteral(".hxidm/%1").arg(s.id.value))};
        MultiJob(ctx, [](const TaskSpec &) -> Engine * { return nullptr; }).cancel(true);
    }
    if (t->job)
        t->job->cancel(deleteFiles);
    t->job.reset();
    m_store.removeTask(id);
    m_bandwidth.removeTask(id);
    publish(TaskEvent::Kind::Removed, *t);
    emit taskRemoved(id);
    scheduleSoon();
}

void TaskManagerImpl::startAll()
{
    for (auto &[id, t] : m_tasks)
        start(t->snap().id);
}

void TaskManagerImpl::pauseAll()
{
    for (auto &[id, t] : m_tasks) {
        const TaskState s = t->snap().state;
        if (s != TaskState::Completed && s != TaskState::Failed && s != TaskState::Paused)
            pause(t->snap().id);
    }
}

void TaskManagerImpl::setFileWanted(TaskId id, qint32 index, bool wanted)
{
    Task *t = find(id);
    if (!t)
        return;
    bool pending = false;   // ticked a file that is not on disk yet
    for (auto &f : t->snap().files) {
        if (f.index == index) {
            pending = wanted && !f.wanted && (f.size < 0 || f.done < f.size);
            f.wanted = wanted;
        }
    }
    if (t->job)
        t->job->setFileWanted(index, wanted);
    persist(*t);
    // A finished multi-file task runs again for it (the job restarts from its saved state, done files stay)
    if (pending && !t->job && t->snap().state == TaskState::Completed && MultiJob::isState(t->rec.resume)) {
        t->snap().finishedAt = {};
        fire(*t, StateEvent::Requeue);
    }
}

void TaskManagerImpl::moveToQueue(TaskId id, const QString &queue)
{
    Task *t = find(id);
    const QString name = queue.isEmpty() ? kDefaultQueue : queue;
    if (!t || t->snap().spec.queue == name)
        return;
    ensureQueue(name);
    t->snap().spec.queue = name;
    m_bandwidth.setTaskQueue(id, name);
    persist(*t);
    scheduleSoon();
}

void TaskManagerImpl::addMirror(TaskId id, const QString &url)
{
    Task *t = find(id);
    if (!t || url.isEmpty() || t->snap().spec.mirrors.contains(url))
        return;
    t->snap().spec.mirrors.append(url);
    if (t->job)
        t->job->addMirror(url);   // live source; the spec keeps it for a job built later
    persist(*t);
}

bool TaskManagerImpl::relink(qulonglong rawId, const QString &rawUrl)
{
    const TaskId id{rawId};
    Task *t = find(id);
    const QString url = rawUrl.trimmed();
    const QUrl parsed(url, QUrl::StrictMode);
    static const QStringList kSchemes{QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("ftp"),
                                      QStringLiteral("ftps")};
    if (!t || !parsed.isValid() || parsed.host().isEmpty() || !kSchemes.contains(parsed.scheme().toLower()))
        return false;
    auto &s = t->snap();
    const bool multi = !t->items.isEmpty() || MultiJob::isState(t->rec.resume) || s.engine == QStringLiteral("multi")
                       || s.files.size() > 1;
    if (multi || s.engine == QStringLiteral("bt"))
        return false;
    switch (s.state) {
    case TaskState::Queued:
    case TaskState::Paused:
    case TaskState::Failed:
        break;
    case TaskState::Resolving:
    case TaskState::Downloading:
        pause(id);   // stops the worker and saves its segment table
        if (t->snap().state != TaskState::Paused)
            return false;
        break;
    default:   // Selecting, Verifying, Completed, Seeding: nothing to fetch from a link
        return false;
    }
    const QString old = s.spec.source;
    dropJob(*t);   // the next job is built from the new spec, resuming from the saved blob
    ++t->generation;
    s.spec.source = url;
    s.spec.mirrors.removeAll(old);   // the stale link is no source any more
    s.spec.mirrors.removeAll(url);
    if (t->rec.stage != PipelineStage::Resolve)
        t->rec.stage = PipelineStage::Accelerate;   // accelerators see the new link; resolvers already ran
    t->rec.retries = 0;
    t->retryAt.reset();
    s.error = {};
    qCInfo(lcCore) << "task" << id.value << "relinked";
    if (s.state == TaskState::Paused || s.state == TaskState::Failed)
        fire(*t, StateEvent::Requeue);
    persist(*t);
    scheduleSoon();
    return true;
}

QList<TaskSnapshot> TaskManagerImpl::tasks() const
{
    QList<TaskSnapshot> out;
    out.reserve(qsizetype(m_tasks.size()));
    for (const auto &[id, t] : m_tasks)
        out.append(t->rec.snapshot);
    return out;
}

std::optional<TaskSnapshot> TaskManagerImpl::task(TaskId id) const
{
    const Task *t = find(id);
    return t ? std::optional(t->rec.snapshot) : std::nullopt;
}

QList<QueueConfig> TaskManagerImpl::queues() const
{
    QList<QueueConfig> out;
    for (const auto &[name, q] : m_queues)
        out.append(q.config);
    return out;
}

void TaskManagerImpl::setQueue(const QueueConfig &cfg)
{
    if (cfg.name.isEmpty())
        return;
    Queue &q = ensureQueue(cfg.name);
    q.config = cfg;
    q.config.maxActive = std::max(cfg.maxActive, 1);
    q.window.configure(q.config, now());
    m_bandwidth.setQueueLimit(cfg.name, cfg.speedLimit);
    m_store.saveQueue(q.config);
    scheduleSoon();
}

} // namespace hxidm::core
