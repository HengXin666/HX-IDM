// One task over several resolved files.
#include "MultiJob.h"

#include "SpecJson.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace hxidm::core {

namespace {
const QByteArray kMagic = QByteArrayLiteral("{\"multi\":1");

QJsonArray segmentsJson(const QList<Segment> &segments)
{
    QJsonArray a;
    for (const Segment &s : segments)
        a.append(QJsonArray{double(s.begin), double(s.end), double(s.done)});
    return a;
}

QList<Segment> segmentsFrom(const QJsonArray &a)
{
    QList<Segment> out;
    for (const auto &v : a) {
        const QJsonArray s = v.toArray();
        Segment seg;
        seg.begin = qint64(s.at(0).toDouble());
        seg.end = qint64(s.at(1).toDouble(-1));
        seg.done = qint64(s.at(2).toDouble());
        seg.state = seg.end >= 0 && seg.begin + seg.done >= seg.end ? SegmentState::Done : SegmentState::Pending;
        out.append(seg);
    }
    return out;
}

// Byte ranges of one file for an engine that reports no segments (hls, bt): its piece map resampled to bytes,
// else one range holding the done bytes. The ranges' done always sums to pr.done.
QList<Segment> rangesOf(const TaskProgress &pr, bool active)
{
    const qint64 total = pr.total;
    const qint64 done = std::clamp<qint64>(pr.done, 0, total);
    const auto state = [&](qint64 size, qint64 d) {
        return d >= size ? SegmentState::Done : active && d > 0 ? SegmentState::Active : SegmentState::Pending;
    };
    const int cells = pr.map.cells;
    if (cells <= 0 || pr.map.levels.size() != cells)
        return {Segment{0, total, done, -1, state(total, done), 0}};
    std::vector<qint64> from(cells + 1), d(cells);
    qint64 sum = 0;
    for (int c = 0; c <= cells; ++c)
        from[c] = qint64(c) * total / cells;
    for (int c = 0; c < cells; ++c) {
        const qint64 size = from[c + 1] - from[c];
        d[c] = std::min(size, size * quint8(pr.map.levels[c]) / 255);
        sum += d[c];
    }
    for (int c = 0; c < cells && sum < done; ++c) {   // levels round down: give the rest to the first gaps
        const qint64 add = std::min(done - sum, from[c + 1] - from[c] - d[c]);
        d[c] += add;
        sum += add;
    }
    for (int c = cells - 1; c >= 0 && sum > done; --c) {
        const qint64 cut = std::min(sum - done, d[c]);
        d[c] -= cut;
        sum -= cut;
    }
    QList<Segment> out;
    for (int c = 0; c < cells; ++c) {
        const qint64 size = from[c + 1] - from[c];
        if (size <= 0)
            continue;
        // runs of full or of empty cells merge into one range
        if (!out.isEmpty() && out.last().end == from[c]) {
            Segment &prev = out.last();
            const qint64 prevSize = prev.end - prev.begin;
            const bool prevFull = prev.done == prevSize, prevEmpty = prev.done == 0;
            if ((prevFull && d[c] == size) || (prevEmpty && d[c] == 0)) {
                prev.end = from[c + 1];
                prev.done += d[c];
                prev.state = state(prev.end - prev.begin, prev.done);
                continue;
            }
        }
        out.append(Segment{from[c], from[c + 1], d[c], -1, state(size, d[c]), 0});
    }
    return out;
}
} // namespace

void MultiJob::JobDrop::operator()(Job *job) const
{
    if (!job)
        return;
    job->disconnect();
    job->deleteLater();   // may be called from inside the job's own signal
}

bool MultiJob::isState(const QByteArray &blob) { return blob.startsWith(kMagic); }

MultiJob::MultiJob(const JobContext &ctx, EngineFor engineFor, const QList<ItemPlan> &plans)
    : m_ctx(ctx), m_engineFor(std::move(engineFor))
{
    m_maxConnections = ctx.spec.options.value(QStringLiteral("maxConnections"), 0).toInt();
    m_parallel = std::clamp(ctx.spec.options.value(QStringLiteral("parallelFiles"), kParallel).toInt(), 1, 16);
    m_taskConnections = std::max(0, ctx.spec.options.value(QStringLiteral("taskConnections"), 0).toInt());
    m_tick.setInterval(250);
    connect(&m_tick, &QTimer::timeout, this, &MultiJob::onTick);
    if (!plans.isEmpty()) {
        for (const auto &plan : plans) {
            Part p;
            p.spec = plan.spec;
            p.path = plan.path;
            p.size = plan.size;
            m_parts.push_back(std::move(p));
        }
        return;
    }
    const QJsonObject o = QJsonDocument::fromJson(ctx.resumeState).object();
    for (const auto &v : o.value(QStringLiteral("parts")).toArray()) {
        const QJsonObject j = v.toObject();
        Part p;
        p.spec = specFromJson(j.value(QStringLiteral("spec")).toObject());
        p.path = j.value(QStringLiteral("path")).toString();
        p.size = qint64(j.value(QStringLiteral("size")).toDouble(-1));
        p.wanted = j.value(QStringLiteral("wanted")).toBool(true);
        p.done = j.value(QStringLiteral("done")).toBool();
        p.resume = QByteArray::fromBase64(j.value(QStringLiteral("resume")).toString().toLatin1());
        p.last.total = p.size;
        p.last.done = qint64(j.value(QStringLiteral("doneBytes")).toDouble());
        p.last.segments = segmentsFrom(j.value(QStringLiteral("segments")).toArray());
        m_parts.push_back(std::move(p));
    }
}

MultiJob::~MultiJob()
{
    // Deleted directly, not deleteLater: the manager may delete this after the event loop has ended
    for (auto &p : m_parts) {
        Job *job = p.job.release();
        if (!job)
            continue;
        job->disconnect();
        job->pause();
        delete job;
    }
}

void MultiJob::start()
{
    if (m_running || m_finished)
        return;
    m_running = true;
    m_speed.clear();
    m_windowSpeed = -1;
    m_tick.start();
    for (auto &p : m_parts) {
        p.failed = false;
        if (p.job)
            p.job->start();
    }
    pump();
    QMetaObject::invokeMethod(this, &MultiJob::finishIfDone, Qt::QueuedConnection);
}

void MultiJob::pause()
{
    if (!m_running)
        return;
    m_running = false;
    stopTicking();
    for (auto &p : m_parts) {
        if (p.job)
            p.job->pause();
    }
}

void MultiJob::stopTicking()
{
    m_tick.stop();
    m_speed.clear();
    m_windowSpeed = -1;
}

void MultiJob::cancel(bool deleteFiles)
{
    m_running = false;
    stopTicking();
    const QDir root(m_ctx.spec.saveDir);
    for (auto &p : m_parts) {
        if (p.job) {
            p.job->cancel(deleteFiles);
            p.job.reset();
        } else if (deleteFiles && !p.done && !p.spec.fileName.isEmpty()) {
            // the http engine keeps a part at <name>.hxidm until it is complete
            QFile::remove(QDir(p.spec.saveDir).filePath(p.spec.fileName + QStringLiteral(".hxidm")));
        }
        if (deleteFiles)
            p.resume.clear();
    }
    if (!deleteFiles)
        return;
    QDir(m_ctx.tempDir).removeRecursively();
    QDir().rmdir(QFileInfo(m_ctx.tempDir).absolutePath());   // .hxidm, when no other task uses it
    const QString top = QDir::cleanPath(root.absolutePath());
    for (const auto &p : m_parts) {   // the item folders this task made, when they are empty now
        for (QString d = QDir::cleanPath(QDir(p.spec.saveDir).absolutePath());
             d.startsWith(top + QLatin1Char('/')) && QDir().rmdir(d); d = QFileInfo(d).absolutePath()) {
        }
    }
}

int MultiJob::budget() const
{
    if (m_maxConnections <= 0)
        return 0;
    return m_taskConnections > 0 ? m_taskConnections : m_maxConnections * m_parallel;
}

int MultiJob::moving() const
{
    int n = 0;
    for (const auto &p : m_parts)
        n += p.job && !p.tailing ? 1 : 0;
    return n;
}

int MultiJob::partConnections(int movingFiles) const
{
    return std::clamp(budget() / std::max(1, movingFiles), 1, kMaxPartConnections);
}

int MultiJob::held(const Part &p) const
{
    return p.job ? std::max(p.connections, p.over) : 0;
}

int MultiJob::freeConnections() const
{
    int used = 0;
    for (const auto &p : m_parts)
        used += held(p);
    return budget() - used;
}

void MultiJob::setLimit(Part &p, int n)
{
    if (!p.job || n == p.connections)
        return;
    if (n < p.connections)   // lowering closes nothing: the open ones still count until the job reports them gone
        p.over = std::max(p.over, p.connections);
    p.limitAt = std::chrono::steady_clock::now();
    p.connections = n;
    p.job->setMaxConnections(n);
}

// Gives every moving file its even share of the budget, out of what the others do not hold; a tailing file keeps
// what it has (it cannot split any more, and lowering it would not close its connections anyway) until it ends.
void MultiJob::rebalance()
{
    if (m_maxConnections <= 0)
        return;
    const int share = partConnections(moving());
    for (auto &p : m_parts) {
        if (p.job && !p.tailing && p.connections > share)
            setLimit(p, share);
    }
    int spare = freeConnections();
    for (auto &p : m_parts) {
        if (spare <= 0)
            break;
        if (!p.job || p.tailing || p.connections >= share)
            continue;
        const int add = std::min(share - p.connections, spare);
        setLimit(p, p.connections + add);
        spare -= add;
    }
}

void MultiJob::onTick()
{
    if (!m_running)
        return stopTicking();
    qint64 done = 0;
    bool changed = false;
    const auto now = std::chrono::steady_clock::now();
    for (auto &p : m_parts) {
        if (!p.wanted)
            continue;
        const TaskProgress pr = partProgress(p);
        done += pr.done;
        if (!p.job)
            continue;
        // After a lowering: what it still has open, once its report was made under the new limit
        if (p.over > 0 && now - p.limitAt >= kReportLag) {
            const int over = std::min(p.over, pr.connections);
            changed = changed || over < p.over;
            p.over = over > p.connections ? over : 0;
        }
        if (p.tailing)
            continue;
        // In its last bytes: a file that moves bytes and has less left than 4 MiB or ~2 s of its speed
        const qint64 left = pr.total - pr.done;
        if (pr.total > 0 && pr.done > 0 && left <= std::max(kTailBytes, pr.downSpeed * 2)) {
            p.tailing = true;
            changed = true;
        }
    }
    m_speed.add(SpeedWindow::Clock::now(), done);
    m_windowSpeed = m_speed.ready() ? m_speed.bytesPerSecond() : -1;
    if (changed)
        pump();
}

void MultiJob::pump()
{
    if (m_pumping) {   // a job that finishes or fails inside start() calls back in here
        m_pumpAgain = true;
        return;
    }
    m_pumping = true;
    do {
        m_pumpAgain = false;
        pumpOnce();
    } while (m_pumpAgain && m_running);
    m_pumping = false;
}

void MultiJob::pumpOnce()
{
    if (!m_running)
        return;
    int running = 0;
    for (const auto &p : m_parts)
        running += p.job ? 1 : 0;
    int active = moving();
    // Files that will start now share the budget with the moving ones from the first byte on
    int starting = 0;
    for (const auto &p : m_parts)
        starting += p.wanted && !p.done && !p.failed && !p.job ? 1 : 0;
    const int fair = partConnections(active + std::min(starting, std::max(0, m_parallel - active)));
    int spare = freeConnections();
    // at most m_parallel moving files, plus one successor per file in its tail, each out of what is left
    for (int i = 0; i < int(m_parts.size()) && active < m_parallel && running < 2 * m_parallel; ++i) {
        Part &p = m_parts[i];
        if (!p.wanted || p.done || p.failed || p.job)
            continue;
        if (m_maxConnections > 0 && spare <= 0)
            break;
        const int share = std::min(fair, std::max(1, spare));
        spare -= share;
        Engine *engine = m_engineFor(p.spec);
        if (!engine) {
            markFailed(i, {TaskError::Kind::Protocol, QStringLiteral("no engine for %1").arg(p.spec.source), false});
            continue;
        }
        TaskSpec spec = m_specFilter ? m_specFilter(p.spec) : p.spec;
        if (m_maxConnections > 0)
            spec.options.insert(QStringLiteral("maxConnections"), share);
        JobContext ctx{m_ctx.id, spec, p.resume, m_ctx.bandwidth, QDir(m_ctx.tempDir).filePath(QString::number(i))};
        std::unique_ptr<Job> job = engine->createJob(ctx);
        if (!job) {
            markFailed(i, {TaskError::Kind::Protocol, QStringLiteral("%1 refused %2").arg(engine->id(), p.path), false});
            continue;
        }
        p.job.reset(job.release());
        p.tailing = false;
        p.connections = m_maxConnections > 0 ? share : 0;
        p.over = 0;
        p.limitAt = std::chrono::steady_clock::now();
        Job *j = p.job.get();
        // Each handler checks it still belongs to the part's current job: a stopped job may still have posted
        auto mine = [this, i, j] { return m_parts[i].job.get() == j; };
        connect(j, &Job::finished, this, [this, i, mine] {
            if (mine())
                onPartFinished(i);
        });
        connect(j, &Job::failed, this, [this, i, mine](const TaskError &e) {
            if (mine())
                onPartFailed(i, e);
        });
        connect(j, &Job::selectionRequired, this, [this, i, mine](const QList<FileEntry> &o) {
            if (mine())
                onPartSelection(i, o);
        });
        connect(j, &Job::metadataReady, this, [this, i, mine](const QString &name, qint64 total) {
            if (!mine())
                return;
            if (total >= 0)
                m_parts[i].size = total;
            onPartRenamed(i, name);
        });
        connect(j, &Job::stateChanged, this, [this, i, mine](TaskState s) {
            if (mine() && s == TaskState::Completed)
                onPartFinished(i);
        });
        if (m_maxConnections > 0)
            j->setMaxConnections(share);
        ++active;
        ++running;
        j->start();   // may finish or fail synchronously
        if (!m_running)
            return;
    }
    rebalance();
}

void MultiJob::stopPart(Part &p)
{
    if (!p.job)
        return;
    p.job->pause();
    p.resume = p.job->saveState();
    p.last = p.job->progress();
    p.job.reset();
    p.tailing = false;
    p.connections = 0;
}

void MultiJob::markFailed(int index, const TaskError &error)
{
    Part &p = m_parts[index];
    stopPart(p);
    p.last.downSpeed = 0;
    p.last.connections = 0;
    p.failed = true;
    p.error = error;
}

void MultiJob::onPartFinished(int index)
{
    Part &p = m_parts[index];
    if (!p.job || p.done)
        return;
    p.last = p.job->progress();
    p.resume = p.job->saveState();
    p.job.reset();
    p.tailing = false;
    p.connections = 0;
    if (p.last.total >= 0)
        p.size = p.last.total;
    else if (p.size < 0)
        p.size = p.last.done;   // a stream of unknown length: what arrived is the file
    p.last.total = p.size;
    p.last.done = std::max<qint64>(0, p.size);
    p.last.downSpeed = 0;
    p.last.connections = 0;
    p.last.segments = {Segment{0, p.size, p.last.done, -1, SegmentState::Done, 0}};
    p.done = true;
    pump();
    QMetaObject::invokeMethod(this, &MultiJob::finishIfDone, Qt::QueuedConnection);
}

void MultiJob::onPartFailed(int index, const TaskError &error)
{
    if (m_parts[index].failed)
        return;
    markFailed(index, error);   // the other files go on
    pump();
    QMetaObject::invokeMethod(this, &MultiJob::finishIfDone, Qt::QueuedConnection);
}

void MultiJob::onPartSelection(int index, const QList<FileEntry> &options)
{
    // A nested choice (magnet, HLS master) has no user to ask: take what the engine marks wanted, else the first
    Job *job = m_parts[index].job.get();
    if (!job || options.isEmpty())
        return;
    bool any = false;
    for (const auto &f : options)
        any = any || f.wanted;
    for (const auto &f : options) {
        const bool take = any ? f.wanted : f.index == options.first().index;
        job->setFileWanted(f.index, take);
    }
    QMetaObject::invokeMethod(this, [this, index, job] {
        if (m_running && m_parts[index].job.get() == job)   // not a job stopped meanwhile
            job->start();
    }, Qt::QueuedConnection);
}

void MultiJob::onPartRenamed(int index, const QString &name)
{
    const QStringList parts = itemPathParts(name);
    if (parts.isEmpty())
        return;
    Part &p = m_parts[index];
    if (p.spec.fileName == parts.last())
        return;
    p.spec.fileName = parts.last();   // e.g. "a (1).mp3" when a.mp3 was on disk already
    p.path = QDir(m_ctx.spec.saveDir).relativeFilePath(QDir(p.spec.saveDir).filePath(p.spec.fileName));
}

void MultiJob::finishIfDone()
{
    if (!m_running || m_finished)
        return;
    bool anyWanted = false;
    QStringList failed;
    const TaskError *first = nullptr;
    bool retryable = false;
    for (const auto &p : m_parts) {
        if (!p.wanted)
            continue;
        anyWanted = true;
        if (p.failed) {
            failed.append(p.path);
            first = first ? first : &p.error;
            retryable = retryable || p.error.retryable;
        } else if (!p.done) {
            return;
        }
    }
    m_running = false;
    stopTicking();
    if (!anyWanted) {   // everything deselected: nothing to fetch, hold the task
        emit stateChanged(TaskState::Paused);
        return;
    }
    if (first) {
        TaskError e{first->kind, {}, retryable};
        if (failed.size() == 1) {
            e.message = QStringLiteral("%1：%2").arg(failed.first(), first->message);
        } else {
            const QStringList shown = failed.mid(0, 5);
            e.message = QStringLiteral("%1 个文件失败：%2%3（%4）")
                            .arg(failed.size())
                            .arg(shown.join(QStringLiteral("、")),
                                 failed.size() > shown.size() ? QStringLiteral(" 等") : QString(), first->message);
        }
        emit this->failed(e);
        return;
    }
    m_finished = true;
    emit finished();
}

TaskProgress MultiJob::partProgress(const Part &p) const
{
    TaskProgress pr = p.job ? p.job->progress() : p.last;
    if (pr.total < 0)
        pr.total = p.size;
    return pr;
}

TaskProgress MultiJob::progress() const
{
    TaskProgress out;
    qint64 offset = 0;
    bool laidOut = true;   // false after a wanted file of unknown size: later offsets are unknown
    for (const auto &p : m_parts) {
        if (!p.wanted)
            continue;
        const TaskProgress pr = partProgress(p);
        out.done += pr.done;
        out.downSpeed += pr.downSpeed;
        out.upSpeed += pr.upSpeed;
        out.connections += pr.connections;
        out.seeds += pr.seeds;
        if (!laidOut)
            continue;
        if (pr.total < 0) {
            laidOut = false;
            continue;
        }
        const QList<Segment> ranges = !pr.segments.isEmpty() ? pr.segments
                                      : pr.total > 0          ? rangesOf(pr, p.job != nullptr)
                                                              : QList<Segment>{};
        for (Segment s : ranges) {
            s.begin += offset;
            if (s.end >= 0)
                s.end += offset;
            out.segments.append(s);
        }
        offset += pr.total;
    }
    if (m_windowSpeed >= 0)
        out.downSpeed = m_windowSpeed;   // the files' bytes over the last seconds: no dip when one hands over
    out.total = laidOut ? offset : -1;
    out.map = coverageMap(out.segments, out.total);
    return out;
}

QList<FileEntry> MultiJob::files() const
{
    QList<FileEntry> out;
    for (int i = 0; i < int(m_parts.size()); ++i) {
        const Part &p = m_parts[i];
        const TaskProgress pr = partProgress(p);
        out.append(FileEntry{i, p.path, pr.total, pr.done, p.wanted, p.wanted ? 4 : 0});
    }
    return out;
}

void MultiJob::setFileWanted(qint32 index, bool wanted)
{
    if (index < 0 || index >= qint32(m_parts.size()) || m_parts[index].wanted == wanted)
        return;
    Part &p = m_parts[index];
    p.wanted = wanted;
    p.failed = false;   // re-ticked: try it again
    if (!wanted)
        stopPart(p);   // keeps the partial file and its resume state for a later re-pick
    pump();
    QMetaObject::invokeMethod(this, &MultiJob::finishIfDone, Qt::QueuedConnection);
}

void MultiJob::setMaxConnections(int n)
{
    m_maxConnections = n;
    for (auto &p : m_parts) {
        if (!p.job || p.tailing)
            continue;
        p.over = std::max(p.over, p.connections);   // still open until the job reports otherwise
        p.limitAt = std::chrono::steady_clock::now();
        p.connections = 0;   // every moving file gets the new share
    }
    rebalance();
}

QByteArray MultiJob::saveState() const
{
    QJsonArray parts;
    for (const auto &p : m_parts) {
        const TaskProgress pr = partProgress(p);
        parts.append(QJsonObject{
            {QStringLiteral("spec"), toJson(p.spec)},
            {QStringLiteral("path"), p.path},
            {QStringLiteral("size"), double(pr.total)},
            {QStringLiteral("wanted"), p.wanted},
            {QStringLiteral("done"), p.done},
            {QStringLiteral("resume"), QString::fromLatin1((p.job ? p.job->saveState() : p.resume).toBase64())},
            {QStringLiteral("doneBytes"), double(pr.done)},
            {QStringLiteral("segments"), segmentsJson(pr.segments)},
        });
    }
    return QJsonDocument(QJsonObject{{QStringLiteral("multi"), 1}, {QStringLiteral("parts"), parts}})
        .toJson(QJsonDocument::Compact);
}

} // namespace hxidm::core
