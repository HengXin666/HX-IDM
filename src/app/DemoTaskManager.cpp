#include "DemoTaskManager.h"

#include "TaskFormat.h"

#include <QDir>
#include <algorithm>
#include <QtMath>

namespace hxidm::app {

namespace {
constexpr qint64 MiB = 1024 * 1024;
constexpr qint64 GiB = 1024 * MiB;
constexpr int kHttpCells = 64;
constexpr int kPieceCells = 240;
constexpr int kFragmentCells = 180;

QString downloads() { return QDir::homePath() + QStringLiteral("/Downloads"); }
} // namespace

DemoTaskManager::DemoTaskManager(QObject *parent) : TaskManager(parent)
{
    epoch_ = QDateTime::currentDateTime();
    registry_.addResolver(&resolver_);
    queues_ = {QueueConfig{QStringLiteral("default"), 3, 0, {}, {}},
               QueueConfig{QStringLiteral("夜间"), 1, 0, QStringLiteral("0 2 * * *"), QStringLiteral("0 7 * * *")}};
    seed();
    timer_.setInterval(250);
    connect(&timer_, &QTimer::timeout, this, [this] {
        const double dt = clock_.restart() / 1000.0;
        tick(qMin(dt, 1.0), true);
    });
    setRunning(true);
}

DemoTaskManager::~DemoTaskManager() = default;

void DemoTaskManager::setRunning(bool on)
{
    if (on) {
        clock_.start();
        timer_.start();
    } else {
        timer_.stop();
    }
}

DemoTaskManager::Sim &DemoTaskManager::make(const QString &source, const QString &name, const QString &engine,
                                            qint64 total, TaskState state)
{
    Sim s;
    s.snap.id = TaskId{nextId_++};
    s.snap.spec.source = source;
    s.snap.spec.saveDir = downloads();
    s.snap.displayName = name;
    s.snap.engine = engine;
    s.snap.state = state;
    s.snap.progress.total = total;
    s.snap.createdAt = epoch_.addSecs(-3600 + qint64(s.snap.id.value) * 120);
    s.phase = rng_.bounded(6.28);
    const quint64 key = s.snap.id.value;
    sims_.insert(key, s);
    return sims_[key];
}

void DemoTaskManager::fillMap(Sim &s)
{
    auto &p = s.snap.progress;
    if (!p.segments.isEmpty()) {
        qint64 done = 0;
        QByteArray levels(kHttpCells, 0);
        for (int c = 0; c < kHttpCells; ++c) {
            const qint64 a = p.total * c / kHttpCells, b = p.total * (c + 1) / kHttpCells;
            qint64 covered = 0;
            for (const auto &seg : p.segments) {
                const qint64 lo = qMax(a, seg.begin), hi = qMin(b, seg.begin + seg.done);
                covered += qMax<qint64>(0, hi - lo);
            }
            levels[c] = char(b > a ? std::clamp<qint64>(covered * 255 / (b - a), 0, 255) : 0);
        }
        for (const auto &seg : p.segments)
            done += seg.done;
        p.done = done;
        p.map = ProgressMap{kHttpCells, levels};
        return;
    }
    if (p.total <= 0)
        return;
    const double frac = double(p.done) / double(p.total);
    const bool pieces = s.snap.engine == QLatin1String("bt");
    const int cells = pieces ? kPieceCells : kFragmentCells;
    QByteArray levels = p.map.levels.size() == cells ? p.map.levels : QByteArray(cells, 0);
    if (pieces) {
        // rarest-first look: pieces land scattered, a few are in flight
        int full = 0;
        for (char c : levels)
            full += static_cast<unsigned char>(c) == 255;
        const int target = qMin(cells, int(frac * cells));
        QRandomGenerator pick(quint32(s.snap.id.value * 7919 + full));
        while (full < target) {
            const int i = int(pick.bounded(cells));
            if (static_cast<unsigned char>(levels[i]) != 255) {
                levels[i] = char(255);
                ++full;
            }
        }
        for (char &c : levels)
            if (static_cast<unsigned char>(c) != 255)
                c = 0;
        if (s.snap.state == TaskState::Downloading)
            for (int k = 0, placed = 0; k < cells && placed < 6; ++k) {
                const int i = int((k * 53 + full * 3) % cells);
                if (levels[i] == 0) {
                    levels[i] = char(60 + placed * 30);
                    ++placed;
                }
            }
    } else {
        const double edge = frac * cells;
        for (int i = 0; i < cells; ++i)
            levels[i] = char(i < int(edge) ? 255 : (i < int(edge) + 4 && s.snap.state == TaskState::Downloading)
                                                       ? 40 + 50 * (int(edge) + 4 - i) : 0);
    }
    p.map = ProgressMap{cells, levels};
    for (auto &f : s.snap.files)
        f.done = f.wanted ? qint64(f.size * frac) : 0;
}

void DemoTaskManager::step(Sim &s, double dt)
{
    auto &p = s.snap.progress;
    if (s.snap.state == TaskState::Resolving) {
        s.resolveLeft -= dt;
        if (s.resolveLeft <= 0)
            setState(s, s.needsSelection ? TaskState::Selecting : TaskState::Downloading);
        return;
    }
    if (s.snap.state == TaskState::Seeding) {
        s.phase += dt * 0.7;
        p.upSpeed = qint64(s.upRate * (0.7 + 0.3 * qSin(s.phase)));
        return;
    }
    if (s.snap.state != TaskState::Downloading) {
        p.downSpeed = p.upSpeed = 0;
        p.connections = p.seeds = 0;
        for (auto &seg : p.segments) {
            seg.speed = 0;
            seg.worker = -1;
            if (seg.state != SegmentState::Done)
                seg.state = SegmentState::Pending;
        }
        return;
    }
    s.phase += dt * 0.45;
    const double wobble = 0.82 + 0.18 * qSin(s.phase) + 0.08 * qSin(s.phase * 3.1) + rng_.bounded(0.06);
    qint64 rate = qint64(s.baseRate * wobble);
    if (const qint64 cap = bandwidth_.downLimit(); cap > 0)
        rate = qMin(rate, cap);
    p.downSpeed = rate;
    qint64 add = qint64(rate * dt);

    if (!p.segments.isEmpty()) {
        int active = 0;
        for (const auto &seg : p.segments)
            active += seg.done < seg.end - seg.begin;
        int k = 0;
        for (int i = 0; i < p.segments.size(); ++i) {
            auto &seg = p.segments[i];
            const qint64 left = seg.end - seg.begin - seg.done;
            if (left <= 0) {
                seg.state = SegmentState::Done;
                seg.speed = 0;
                seg.worker = -1;
                continue;
            }
            const bool slow = (i % 5) == 3;
            const double share = slow ? 0.25 : 1.0 + 0.3 * qSin(s.phase + i);
            const qint64 segRate = qint64(rate / qMax(1, active) * share);
            const qint64 got = qMin(left, qint64(segRate * dt));
            seg.done += got;
            seg.speed = segRate;
            seg.worker = k++;
            seg.state = slow ? SegmentState::Slow : SegmentState::Active;
        }
        p.connections = k;
        fillMap(s);
    } else {
        p.done = qMin(p.total, p.done + add);
        if (s.snap.engine == QLatin1String("bt")) {
            p.connections = 34 + int(6 * qSin(s.phase * 0.6));
            p.seeds = 15 + int(3 * qSin(s.phase * 0.4));
            p.upSpeed = qint64(s.upRate * (0.75 + 0.25 * qSin(s.phase * 1.3)));
        } else {
            p.connections = 4;
        }
        fillMap(s);
    }
    if (p.total > 0 && p.done >= p.total) {
        p.downSpeed = 0;
        s.snap.finishedAt = QDateTime::currentDateTime();
        setState(s, s.snap.engine == QLatin1String("bt") ? TaskState::Seeding : TaskState::Completed);
        emitEvent(TaskEvent::Kind::Completed, s);
    }
}

void DemoTaskManager::tick(double dt, bool notify)
{
    for (auto it = sims_.begin(); it != sims_.end(); ++it) {
        const TaskState before = it->snap.state;
        const bool moving = before == TaskState::Downloading || before == TaskState::Resolving
            || before == TaskState::Seeding;
        step(*it, dt);
        if (notify && (moving || before != it->snap.state))
            emit taskChanged(it->snap.id);
    }
}

void DemoTaskManager::advance(double seconds)
{
    for (double t = 0; t < seconds; t += 0.25)
        tick(0.25, false);
    for (const auto &s : std::as_const(sims_))
        emit taskChanged(s.snap.id);
}

void DemoTaskManager::setState(Sim &s, TaskState state)
{
    if (s.snap.state == state)
        return;
    s.snap.state = state;
    if (state == TaskState::Downloading)
        emitEvent(TaskEvent::Kind::Started, s);
    else if (state == TaskState::Paused)
        emitEvent(TaskEvent::Kind::Paused, s);
    step(s, 0);
}

void DemoTaskManager::emitEvent(TaskEvent::Kind kind, const Sim &s)
{
    emit event(TaskEvent{kind, s.snap});
}

DemoTaskManager::Sim *DemoTaskManager::find(TaskId id)
{
    auto it = sims_.find(id.value);
    return it == sims_.end() ? nullptr : &*it;
}

TaskId DemoTaskManager::add(TaskSpec spec)
{
    const bool torrent = spec.source.startsWith(QLatin1String("magnet:")) || spec.source.endsWith(QLatin1String(".torrent"));
    const QString name = spec.fileName.isEmpty() ? nameFromSource(spec.source) : spec.fileName;
    const QString engine = torrent ? QStringLiteral("bt")
        : spec.source.contains(QLatin1String(".m3u8")) ? QStringLiteral("hls") : QStringLiteral("http");
    Sim &s = make(spec.source, name, engine, -1, TaskState::Resolving);
    s.snap.spec = spec;
    if (s.snap.spec.saveDir.isEmpty())
        s.snap.spec.saveDir = downloads();
    s.snap.createdAt = QDateTime::currentDateTime();
    s.resolveLeft = 1.5;
    s.needsSelection = torrent;
    s.baseRate = (3 + rng_.bounded(9.0)) * MiB;
    if (torrent) {
        const auto items = DemoResolver::torrentFiles(name);
        for (int i = 0; i < items.size(); ++i)
            s.snap.files.append(FileEntry{i, items[i].title, items[i].size, 0, true, 4});
        s.upRate = 200 * 1024;
    } else {
        const qint64 total = MiB * (8 + qint64(qHash(spec.source) % 4000));
        s.snap.progress.total = total;
        const int n = qBound(1, spec.options.value(QStringLiteral("maxConnections"), 8).toInt(), 32);
        if (engine == QLatin1String("http"))
            for (int i = 0; i < n; ++i)
                s.snap.progress.segments.append(Segment{total * i / n, total * (i + 1) / n, 0, -1,
                                                        SegmentState::Pending, 0});
    }
    const TaskId id = s.snap.id;
    emit taskAdded(id);
    emitEvent(TaskEvent::Kind::Added, s);
    return id;
}

void DemoTaskManager::start(TaskId id)
{
    if (Sim *s = find(id)) {
        if (s->snap.state == TaskState::Failed)
            s->snap.error = {};
        if (s->snap.state == TaskState::Paused || s->snap.state == TaskState::Queued
            || s->snap.state == TaskState::Failed) {
            if (s->snap.state == TaskState::Failed)
                s->baseRate = 9 * MiB;
            setState(*s, TaskState::Downloading);
            emit taskChanged(id);
        }
    }
}

void DemoTaskManager::pause(TaskId id)
{
    if (Sim *s = find(id)) {
        const auto st = s->snap.state;
        if (st == TaskState::Downloading || st == TaskState::Queued || st == TaskState::Resolving
            || st == TaskState::Seeding) {
            setState(*s, st == TaskState::Seeding ? TaskState::Completed : TaskState::Paused);
            emit taskChanged(id);
        }
    }
}

void DemoTaskManager::remove(TaskId id, bool)
{
    if (Sim *s = find(id)) {
        emitEvent(TaskEvent::Kind::Removed, *s);
        sims_.remove(id.value);
        emit taskRemoved(id);
    }
}

void DemoTaskManager::startAll()
{
    for (const auto &key : sims_.keys())
        start(TaskId{key});
}

void DemoTaskManager::pauseAll()
{
    for (const auto &key : sims_.keys())
        pause(TaskId{key});
}

void DemoTaskManager::resolveSelection(TaskId id, QList<qint32> wanted)
{
    Sim *s = find(id);
    if (!s || s->snap.state != TaskState::Selecting)
        return;
    s->snap.progress.total = 0;
    for (auto &f : s->snap.files) {
        f.wanted = wanted.contains(f.index);
        if (f.wanted)
            s->snap.progress.total += f.size;
    }
    s->needsSelection = false;
    if (s->baseRate <= 0)
        s->baseRate = 5 * MiB;
    s->upRate = qMax(s->upRate, 150.0 * 1024);
    setState(*s, TaskState::Downloading);
    emit taskChanged(id);
}

void DemoTaskManager::setFileWanted(TaskId id, qint32 index, bool wanted)
{
    Sim *s = find(id);
    if (!s)
        return;
    qint64 total = 0;
    for (auto &f : s->snap.files) {
        if (f.index == index)
            f.wanted = wanted;
        if (f.wanted)
            total += f.size;
    }
    if (s->snap.state != TaskState::Selecting)
        s->snap.progress.total = qMax(total, s->snap.progress.done);
    emit taskChanged(id);
}

void DemoTaskManager::moveToQueue(TaskId id, const QString &queue)
{
    if (Sim *s = find(id)) {
        s->snap.spec.queue = queue;
        emit taskChanged(id);
    }
}

void DemoTaskManager::addMirror(TaskId id, const QString &url)
{
    if (Sim *s = find(id); s && !s->snap.spec.mirrors.contains(url)) {
        s->snap.spec.mirrors.append(url);
        s->baseRate *= 1.3;
        emit taskChanged(id);
    }
}

QList<TaskSnapshot> DemoTaskManager::tasks() const
{
    QList<TaskSnapshot> out;
    for (const auto &s : sims_)
        out.append(s.snap);
    return out;
}

std::optional<TaskSnapshot> DemoTaskManager::task(TaskId id) const
{
    auto it = sims_.find(id.value);
    if (it == sims_.end())
        return std::nullopt;
    return it->snap;
}

void DemoTaskManager::setQueue(const QueueConfig &q)
{
    for (auto &existing : queues_)
        if (existing.name == q.name) {
            existing = q;
            return;
        }
    queues_.append(q);
}

} // namespace hxidm::app
