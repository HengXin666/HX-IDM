// add() pipeline and job wiring of TaskManagerImpl.
#include "TaskManagerImpl.h"

#include "Log.h"

#include <QDir>

namespace hxidm::core {

void TaskManagerImpl::activate(Task &t)
{
    if (!fire(t, StateEvent::Activate))
        return;
    runStage(t.snap().id, ++t.generation);
}

void TaskManagerImpl::runStage(TaskId id, quint64 generation)
{
    Task *t = find(id);
    if (!t || t->generation != generation || t->snap().state != TaskState::Resolving)
        return;
    switch (t->rec.stage) {
    case PipelineStage::Resolve:
        runResolvers(id, generation, m_registry.resolversFor(QUrl(t->snap().spec.source)), 0, {});
        return;
    case PipelineStage::Accelerate:
        runAccelerators(id, generation, m_registry.acceleratorsFor(t->snap().spec), 0);
        return;
    case PipelineStage::Ready:
        startJob(*t);
        return;
    }
}

void TaskManagerImpl::runResolvers(TaskId id, quint64 generation, QList<Resolver *> resolvers, qsizetype index,
                                   QString lastError)
{
    Task *t = find(id);
    if (!t || t->generation != generation)
        return;
    if (index >= resolvers.size()) {
        if (!lastError.isEmpty()) {
            failTask(*t, {TaskError::Kind::Plugin, lastError, false});
            return;
        }
        t->rec.stage = PipelineStage::Accelerate;   // nothing matched or every resolver declined
        runStage(id, generation);
        return;
    }
    Resolver *r = resolvers[index];
    const auto &spec = t->snap().spec;
    r->resolve(QUrl(spec.source), spec.headers)
        .then(this, [=, this](const ResolveResult &res) {
            Task *t = find(id);
            if (!t || t->generation != generation)
                return;
            if (!res.error.isEmpty() || res.items.isEmpty()) {
                QString error = lastError;
                if (!res.error.isEmpty())
                    error = res.needsLogin ? QStringLiteral("%1 needs login: %2").arg(r->name(), res.error)
                                           : QStringLiteral("%1: %2").arg(r->name(), res.error);
                runResolvers(id, generation, resolvers, index + 1, error);
                return;
            }
            if (res.items.size() == 1) {
                applyItem(*t, res.items.first());
                t->rec.stage = PipelineStage::Accelerate;
                persist(*t);
                runStage(id, generation);
                return;
            }
            t->items = res.items;
            QList<FileEntry> files;
            for (qsizetype i = 0; i < res.items.size(); ++i)
                files.append(FileEntry{qint32(i), res.items[i].title, res.items[i].size, 0, true, 4});
            t->snap().files = files;
            fire(*t, StateEvent::RequireSelection);
        });
}

namespace {
void mergeItem(TaskSpec &spec, const ResolvedItem &item)
{
    spec.source = item.url;
    for (auto it = item.headers.begin(); it != item.headers.end(); ++it)
        spec.headers.insert(it.key(), it.value());
    for (const auto &m : item.mirrors) {
        if (!spec.mirrors.contains(m))
            spec.mirrors.append(m);
    }
}
} // namespace

void TaskManagerImpl::applyItem(Task &t, const ResolvedItem &item)
{
    auto &s = t.snap();
    mergeItem(s.spec, item);
    if (!item.title.isEmpty() && s.spec.fileName.isEmpty())
        s.displayName = item.title;
    if (item.size >= 0)
        s.progress.total = item.size;
}

void TaskManagerImpl::runAccelerators(TaskId id, quint64 generation, QList<Accelerator *> accs, qsizetype index)
{
    Task *t = find(id);
    if (!t || t->generation != generation)
        return;
    while (index < accs.size() && !accs[index]->applies(t->snap().spec))
        ++index;
    if (index >= accs.size()) {
        t->rec.stage = PipelineStage::Ready;
        persist(*t);
        runStage(id, generation);
        return;
    }
    accs[index]->accelerate(t->snap().spec).then(this, [=, this](const TaskSpec &spec) {
        Task *t = find(id);
        if (!t || t->generation != generation)
            return;
        const QString queue = t->snap().spec.queue;
        t->snap().spec = spec;
        t->snap().spec.queue = queue;   // queue membership is ours, not an accelerator's
        runAccelerators(id, generation, accs, index + 1);
    });
}

void TaskManagerImpl::startJob(Task &t)
{
    auto &s = t.snap();
    if (!t.job) {
        Engine *engine = m_registry.engineFor(s.spec);
        if (!engine) {
            failTask(t, {TaskError::Kind::Protocol, QStringLiteral("no engine for %1").arg(s.spec.source), false});
            return;
        }
        JobContext ctx{s.id, s.spec, t.rec.resume, &m_bandwidth,
                       QDir(s.spec.saveDir).filePath(QStringLiteral(".hxidm/%1").arg(s.id.value)), &m_registry};
        std::unique_ptr<Job> job = engine->createJob(ctx);
        if (!job) {
            failTask(t, {TaskError::Kind::Protocol, QStringLiteral("%1 refused the task").arg(engine->id()), false});
            return;
        }
        s.engine = engine->id();
        t.job.reset(job.release());
        connectJob(s.id, t.job.get());
    }
    if (!fire(t, StateEvent::Resolve))
        return;
    publish(TaskEvent::Kind::Started, t);
    t.job->start();   // may emit synchronously; t must not be used after this
}

void TaskManagerImpl::connectJob(TaskId id, Job *job)
{
    connect(job, &Job::stateChanged, this, [this, id](TaskState s) { onJobState(id, s); });
    connect(job, &Job::metadataReady, this, [this, id](const QString &n, qint64 total) { onJobMetadata(id, n, total); });
    connect(job, &Job::selectionRequired, this, [this, id](const QList<FileEntry> &o) { onJobSelection(id, o); });
    connect(job, &Job::failed, this, [this, id](const TaskError &e) { onJobFailed(id, e); });
    connect(job, &Job::finished, this, [this, id] { onJobFinished(id); });
}

void TaskManagerImpl::dropJob(Task &t)
{
    if (!t.job)
        return;
    t.rec.resume = t.job->saveState();
    t.job.reset();
}

void TaskManagerImpl::failTask(Task &t, TaskError error)
{
    t.snap().error = error;
    if (t.job)
        t.snap().progress = t.job->progress();   // the step it failed in stays on the row
    dropJob(t);
    if (!fire(t, StateEvent::Fail))
        return;
    if (error.retryable && t.rec.retries < m_options.maxRetries) {
        t.retryAt = now().addMSecs(m_options.retryBase.count() << t.rec.retries);
        ++t.rec.retries;
        persist(t);
    }
    qCInfo(lcCore) << "task" << t.snap().id.value << "failed:" << error.message
                   << (t.retryAt ? QStringLiteral("retry %1").arg(t.rec.retries) : QString());
    publish(TaskEvent::Kind::Failed, t);
}

void TaskManagerImpl::onJobState(TaskId id, TaskState s)
{
    Task *t = find(id);
    if (!t)
        return;
    switch (s) {
    case TaskState::Verifying: fire(*t, StateEvent::Verify); break;
    case TaskState::Seeding: {
        const bool announced = t->snap().state == TaskState::Completed;   // finished() came first
        if (fire(*t, StateEvent::Seed) && !announced)
            publish(TaskEvent::Kind::Completed, *t);
        break;
    }
    case TaskState::Completed:
        if (t->snap().state == TaskState::Seeding) {   // seed ratio / time reached
            if (t->job)
                t->rec.resume = t->job->saveState();
            if (fire(*t, StateEvent::Complete))
                t->job.reset();
        } else if (t->snap().state != TaskState::Completed) {
            onJobFinished(id);
        }
        break;
    case TaskState::Paused:
        if (fire(*t, StateEvent::Pause))
            publish(TaskEvent::Kind::Paused, *t);
        break;
    default: break;   // Downloading is set by startJob; Failed arrives through failed()
    }
}

void TaskManagerImpl::onJobMetadata(TaskId id, const QString &name, qint64 total)
{
    Task *t = find(id);
    if (!t)
        return;
    if (!name.isEmpty() && t->snap().spec.fileName.isEmpty())
        t->snap().displayName = name;
    if (total >= 0)
        t->snap().progress.total = total;
    persist(*t);
}

void TaskManagerImpl::onJobSelection(TaskId id, const QList<FileEntry> &options)
{
    Task *t = find(id);
    if (!t)
        return;
    t->items.clear();
    t->snap().files = options;
    fire(*t, StateEvent::RequireSelection);
}

void TaskManagerImpl::onJobFailed(TaskId id, const TaskError &error)
{
    if (Task *t = find(id))
        failTask(*t, error);
}

void TaskManagerImpl::onJobFinished(TaskId id)
{
    Task *t = find(id);
    if (!t || !t->job)
        return;
    t->rec.resume = t->job->saveState();
    t->snap().progress = t->job->progress();
    if (t->snap().state == TaskState::Seeding) {
        persist(*t);   // payload done, keep seeding with the job alive
        return;
    }
    if (!fire(*t, StateEvent::Complete))
        return;
    publish(TaskEvent::Kind::Completed, *t);
    // Keep the job for this turn: a seeding engine follows finished() with stateChanged(Seeding) at once.
    QTimer::singleShot(0, this, [this, id, generation = t->generation] {
        Task *t = find(id);
        if (t && t->generation == generation && t->snap().state == TaskState::Completed)
            t->job.reset();
    });
}

void TaskManagerImpl::resolveSelection(TaskId id, QList<qint32> wanted)
{
    Task *t = find(id);
    if (!t || t->snap().state != TaskState::Selecting)
        return;
    if (wanted.isEmpty()) {
        failTask(*t, {TaskError::Kind::Cancelled, QStringLiteral("nothing selected"), false});
        return;
    }
    if (t->items.isEmpty()) {   // engine-level selection: torrent files, HLS/DASH variant
        for (auto &f : t->snap().files) {
            f.wanted = wanted.contains(f.index);
            if (t->job && !f.wanted)
                t->job->setFileWanted(f.index, false);
        }
        for (qint32 i : wanted) {   // in the user's order: a variant job takes the first wanted index
            if (t->job)
                t->job->setFileWanted(i, true);
        }
        if (t->job && fire(*t, StateEvent::SelectFiles))
            t->job->start();
        else if (!t->job)
            fire(*t, StateEvent::Requeue);
        return;
    }
    // Resolver-level: the first pick rewrites this task, every further pick becomes its own task.
    QList<ResolvedItem> picks;
    for (qint32 i : wanted) {
        if (i >= 0 && i < t->items.size())
            picks.append(t->items[i]);
    }
    if (picks.isEmpty()) {
        failTask(*t, {TaskError::Kind::Cancelled, QStringLiteral("nothing selected"), false});
        return;
    }
    const TaskSpec base = t->snap().spec;
    t->items.clear();
    t->snap().files.clear();
    applyItem(*t, picks.first());
    t->rec.stage = PipelineStage::Accelerate;
    fire(*t, StateEvent::Requeue);
    for (qsizetype i = 1; i < picks.size(); ++i) {
        TaskSpec child = base;
        child.fileName.clear();
        child.mirrors.clear();
        mergeItem(child, picks[i]);
        const TaskId childId = insertTask(child, PipelineStage::Accelerate, picks[i].title);
        if (Task *c = find(childId); c && picks[i].size >= 0) {
            c->snap().progress.total = picks[i].size;
            persist(*c);
        }
    }
}

} // namespace hxidm::core
