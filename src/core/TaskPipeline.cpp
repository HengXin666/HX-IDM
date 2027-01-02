// add() pipeline and job wiring of TaskManagerImpl.
#include "TaskManagerImpl.h"

#include "Log.h"
#include "MultiJob.h"
#include "ResolvedItems.h"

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
        if (!t->items.isEmpty()) {   // this session's resolve, picked (resolveSelection) or paused while asking
            if (autoSelects(t->snap().spec) || presetWanted(t->snap().spec))
                runItemAccelerators(id, generation, 0);
            else
                fire(*t, StateEvent::RequireSelection);
            return;
        }
        runResolvers(id, generation, m_registry.resolversFor(QUrl(t->snap().spec.source)), 0, {});
        return;
    case PipelineStage::Accelerate:
        runAccelerators(id, generation);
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
    // the user's browser login for the page (CookieSource), unless the caller sent a Cookie; not persisted
    const QUrl source(spec.source);
    r->resolve(source, withCookieFor(m_registry, source, spec.headers))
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
            auto &snap = t->snap();
            const auto preset = presetWanted(snap.spec);
            // Items that are pages or shares of their own become tasks of their own, resolved again with the
            // group name and passwords; the rest stay in this task. A restart keeps the rest only (wantedFiles).
            QList<qsizetype> own, local;
            for (qsizetype i = 0; i < res.items.size(); ++i) {
                if (preset && !preset->contains(qint32(i)))
                    continue;
                (resolveHops(snap.spec) < kMaxResolveHops && needsOwnTask(r, snap.spec, res.items[i]) ? own : local)
                    .append(i);
            }
            if (!own.isEmpty()) {
                const TaskSpec before = snap.spec;
                for (qsizetype k = local.isEmpty() ? 1 : 0; k < own.size(); ++k)
                    add(handoffSpec(before, res.items[own[k]]));
                t = find(id);   // add() may have grown the task table
                if (!t || t->generation != generation)
                    return;
                if (local.isEmpty()) {   // nothing of its own: this task goes on as the first handed-off item
                    const ResolvedItem &item = res.items[own.first()];
                    TaskSpec next = handoffSpec(before, item);
                    next.fileName = before.fileName;
                    next.engine = before.engine;
                    t->snap().spec = next;
                    const QStringList parts = itemPathParts(item.title);
                    t->snap().displayName = parts.isEmpty() ? item.url : parts.last();
                    persist(*t);
                    runResolvers(id, generation, m_registry.resolversFor(QUrl(next.source)), 0, {});
                    return;
                }
                QVariantList keep;
                for (qsizetype i : std::as_const(local))
                    keep.append(qint32(i));
                t->snap().spec.options.insert(QStringLiteral("wantedFiles"), keep);
            }
            if (res.items.size() == 1) {
                liftItemMeta(t->snap().spec, res.items.first());
                applyItem(*t, res.items.first());
                t->rec.stage = PipelineStage::Accelerate;
                persist(*t);
                runStage(id, generation);
                return;
            }
            // Several files: one task downloads them all at once; files are dropped later from the files list
            const auto wanted = presetWanted(t->snap().spec);   // after a hand-off: the items kept here
            QList<FileEntry> files;
            QList<ResolvedItem> wantedItems;
            for (qsizetype i = 0; i < res.items.size(); ++i) {
                const bool keep = !wanted || wanted->contains(qint32(i));
                files.append(FileEntry{qint32(i), res.items[i].title, res.items[i].size, 0, keep, keep ? 4 : 0});
                if (keep)
                    wantedItems.append(res.items[i]);
            }
            liftGroupMeta(snap.spec, wantedItems);
            t->items = res.items;
            snap.files = files;
            snap.displayName = multiItemName(res.items);
            snap.progress.total = multiItemTotal(wantedItems);
            t->rec.resume.clear();
            persist(*t);
            // The caller asked to pick (autoSelect = false) and gave no pick up front: wait for resolveSelection
            if (!autoSelects(snap.spec) && !preset) {
                fire(*t, StateEvent::RequireSelection);
                return;
            }
            runItemAccelerators(id, generation, 0);
        });
}

bool TaskManagerImpl::needsOwnTask(const Resolver *from, const TaskSpec &task, const ResolvedItem &item) const
{
    const QUrl url(item.url);
    if (url.isEmpty() || item.url == task.source)
        return false;
    const QString scheme = url.scheme().toLower();
    for (const char *own : {"magnet", "ed2k", "thunder"})
        if (scheme == QLatin1String(own))
            return true;   // a link of its own kind on a page, not a file of it
    for (const Resolver *r : m_registry.resolversFor(url)) {
        if (r->priority() < 0)
            continue;   // a catch-all sniffer takes any page
        if (r != from)
            return true;   // another site's or share's resolver takes it
        // its own resolver again (an article on a list page), unless the item is a file it finishes itself at
        // download start through its accelerator (a file of a 蓝奏云 folder)
        if (m_registry.acceleratorsFor(itemSpec(task, item)).isEmpty())
            return true;
    }
    const Engine *engine = m_registry.engineFor(itemSpec(task, item));
    return engine && engine->id().startsWith(QLatin1String("plugin."));   // a share engine (夸克, 百度): its own flow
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
    if (s.spec.fileName.isEmpty()) {   // "Folder/file.mp4" saves as saveDir/Folder/file.mp4
        placeItem(s.spec, item);
        const QStringList parts = itemPathParts(item.title);
        if (!s.spec.fileName.isEmpty())
            s.displayName = s.spec.fileName;
        else if (!parts.isEmpty())
            s.displayName = parts.last();
    }
    if (item.size >= 0)
        s.progress.total = item.size;
}

void TaskManagerImpl::accelerate(TaskId id, quint64 generation, TaskSpec spec, QList<Accelerator *> accs,
                                 qsizetype index, std::function<void(Task &, const TaskSpec &)> done)
{
    Task *t = find(id);
    if (!t || t->generation != generation || t->snap().state != TaskState::Resolving)
        return;
    while (index < accs.size() && !accs[index]->applies(spec))
        ++index;
    if (index >= accs.size()) {
        done(*t, spec);
        return;
    }
    accs[index]->accelerate(spec).then(this, [=, this](const TaskSpec &out) {
        accelerate(id, generation, out, accs, index + 1, done);
    });
}

void TaskManagerImpl::runAccelerators(TaskId id, quint64 generation)
{
    Task *t = find(id);
    if (!t)
        return;
    const TaskSpec spec = t->snap().spec;
    accelerate(id, generation, spec, m_registry.acceleratorsFor(spec), 0,
               [this, id, generation](Task &t, const TaskSpec &out) {
                   const QString queue = t.snap().spec.queue;
                   t.snap().spec = out;
                   t.snap().spec.queue = queue;   // queue membership is ours, not an accelerator's
                   t.rec.stage = PipelineStage::Ready;
                   persist(t);
                   runStage(id, generation);
               });
}

// Each file of a multi-item task goes through the accelerators like a single task would (mirrors, direct links)
void TaskManagerImpl::runItemAccelerators(TaskId id, quint64 generation, qsizetype index)
{
    Task *t = find(id);
    if (!t || t->generation != generation || t->snap().state != TaskState::Resolving)
        return;
    if (index == 0)
        t->plans = planItems(t->snap().spec, t->items);   // every item: files() keeps the resolver's indices
    if (index >= t->plans.size()) {
        t->rec.stage = PipelineStage::Ready;   // persisted by startJob together with the job's state
        runStage(id, generation);
        return;
    }
    const TaskSpec spec = t->plans[index].spec;
    accelerate(id, generation, spec, m_registry.acceleratorsFor(spec), 0,
               [this, id, generation, index](Task &t, const TaskSpec &out) {
                   if (index >= t.plans.size())
                       return;
                   TaskSpec &plan = t.plans[index].spec;
                   const TaskSpec before = plan;
                   plan = out;
                   plan.saveDir = before.saveDir;   // the plan's names are unique within the task
                   plan.fileName = before.fileName;
                   plan.queue = before.queue;
                   runItemAccelerators(id, generation, index + 1);
               });
}

void TaskManagerImpl::startJob(Task &t)
{
    auto &s = t.snap();
    if (!t.job && (!t.plans.isEmpty() || MultiJob::isState(t.rec.resume))) {
        JobContext ctx{s.id, s.spec, t.plans.isEmpty() ? t.rec.resume : QByteArray(), &m_bandwidth,
                       QDir(s.spec.saveDir).filePath(QStringLiteral(".hxidm/%1").arg(s.id.value))};
        auto *job = new MultiJob(ctx, [this](const TaskSpec &spec) { return m_registry.engineFor(spec); }, t.plans);
        job->setSpecFilter([this](TaskSpec spec) { return withBrowserCookie(std::move(spec)); });
        for (const auto &f : s.files)   // choices made while no job ran
            job->setFileWanted(f.index, f.wanted);
        t.items.clear();
        t.plans.clear();
        t.rec.stage = PipelineStage::Ready;
        s.engine = QStringLiteral("multi");
        t.rec.resume = job->saveState();   // the file list survives a restart
        t.job.reset(job);
        connectJob(s.id, job);
    }
    if (!t.job) {
        Engine *engine = m_registry.engineFor(s.spec);
        if (!engine) {
            failTask(t, {TaskError::Kind::Protocol, QStringLiteral("no engine for %1").arg(s.spec.source), false});
            return;
        }
        JobContext ctx{s.id, withBrowserCookie(s.spec), t.rec.resume, &m_bandwidth,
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

TaskSpec TaskManagerImpl::withBrowserCookie(TaskSpec spec) const
{
    spec.headers = withCookieFor(m_registry, QUrl(spec.source), std::move(spec.headers));
    return spec;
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
    t.snap().progress = t.job->progress();   // the last poll may be a beat behind
    t.snap().progress.downSpeed = t.snap().progress.upSpeed = 0;
    if (auto files = t.job->files(); !files.isEmpty())
        t.snap().files = std::move(files);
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
    case TaskState::Paused: {
        // Only a pause the engine made itself. pause() and a closing queue window already moved the task; their
        // late echo must not turn a Queued (or restarted) task into Paused.
        const TaskState now = t->snap().state;
        if ((now == TaskState::Downloading || now == TaskState::Verifying || now == TaskState::Seeding)
            && fire(*t, StateEvent::Pause))
            publish(TaskEvent::Kind::Paused, *t);
        break;
    }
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
    QList<FileEntry> files = options;
    QList<qint32> wanted;
    const auto preset = presetWanted(t->snap().spec);
    for (auto &f : files) {
        if (preset)
            f.wanted = preset->contains(f.index);
        if (f.wanted)
            wanted.append(f.index);
    }
    t->snap().files = files;
    // Ask only when the caller wants to pick, or the engine cannot say what "everything" is (no default)
    if (!autoSelects(t->snap().spec) || wanted.isEmpty()) {
        fire(*t, StateEvent::RequireSelection);
        return;
    }
    persist(*t);
    QTimer::singleShot(0, this, [this, id, wanted, generation = t->generation] {
        Task *t = find(id);
        if (!t || t->generation != generation || !t->job)
            return;
        for (const auto &f : t->snap().files)
            t->job->setFileWanted(f.index, wanted.contains(f.index));
        t->job->start();
    });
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
    if (auto files = t->job->files(); !files.isEmpty())
        t->snap().files = std::move(files);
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
    if (!t->job && !t->items.isEmpty()) {   // a multi-item resolve waiting for the pick
        QVariantList pick;
        QList<ResolvedItem> picked;
        for (auto &f : t->snap().files)
            f.wanted = wanted.contains(f.index);
        for (qint32 i : wanted) {
            pick.append(i);
            if (i >= 0 && i < t->items.size())
                picked.append(t->items[i]);
        }
        t->snap().spec.options.insert(QStringLiteral("wantedFiles"), pick);   // a restart resolves to the same pick
        t->snap().progress.total = multiItemTotal(picked);
        t->rec.stage = PipelineStage::Resolve;   // runStage goes on from t->items while they are in memory
        fire(*t, StateEvent::Requeue);
        return;
    }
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
}

} // namespace hxidm::core
