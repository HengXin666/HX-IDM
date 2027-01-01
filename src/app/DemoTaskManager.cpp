#include "DemoTaskManager.h"

#include "TaskFormat.h"

#include <QDir>
#include <algorithm>
#include <numeric>
#include <QtMath>

namespace hxidm::app {

namespace {
constexpr qint64 KiB = 1024;
constexpr qint64 MiB = 1024 * KiB;
constexpr int kHttpCells = 64;
constexpr int kFragments = 240;          // a 24 min episode in 6 s fragments
constexpr int kPiecesInFlight = 6;

QString downloads() { return QDir::homePath() + QStringLiteral("/Downloads"); }

// Byte offset of each file in a multi-file task's space (files laid end to end, in index order).
qint64 fileBase(const TaskSnapshot &t, int fileRow)
{
    qint64 base = 0;
    for (int i = 0; i < fileRow; ++i)
        base += qMax<qint64>(0, t.files.at(i).size);
    return base;
}

// The file row a byte offset falls in, -1 for a single-file task.
int fileAt(const TaskSnapshot &t, qint64 offset)
{
    qint64 base = 0;
    for (int i = 0; i < t.files.size(); ++i) {
        base += qMax<qint64>(0, t.files.at(i).size);
        if (offset < base)
            return i;
    }
    return t.files.isEmpty() ? -1 : int(t.files.size()) - 1;
}

bool segmentWanted(const TaskSnapshot &t, const Segment &seg)
{
    const int f = fileAt(t, seg.begin);
    return f < 0 || t.files.at(f).wanted;
}

bool isBt(const TaskSnapshot &t) { return t.engine == QLatin1String("bt"); }
bool isHls(const TaskSnapshot &t) { return t.engine == QLatin1String("hls") || t.engine == QLatin1String("dash"); }

// Segments as core publishes a multi-file task: wanted files end to end, unticked files left out.
QList<Segment> wantedSpace(const TaskSnapshot &t)
{
    if (t.files.size() < 2)
        return t.progress.segments;
    QList<Segment> out;
    for (Segment seg : t.progress.segments) {
        const int f = fileAt(t, seg.begin);
        if (f < 0 || !t.files.at(f).wanted)
            continue;
        qint64 skipped = 0;
        for (int i = 0; i < f; ++i)
            if (!t.files.at(i).wanted)
                skipped += qMax<qint64>(0, t.files.at(i).size);
        seg.begin -= skipped;
        seg.end -= skipped;
        out.append(seg);
    }
    return out;
}

TaskSnapshot published(TaskSnapshot t)
{
    t.progress.segments = wantedSpace(t);
    return t;
}

qint64 wantedBytes(const TaskSnapshot &t)
{
    qint64 sum = 0;
    for (const auto &f : t.files)
        if (f.wanted)
            sum += qMax<qint64>(0, f.size);
    return sum;
}

qint64 spaceOf(const TaskSnapshot &t)
{
    qint64 sum = 0;
    for (const auto &f : t.files)
        sum += qMax<qint64>(0, f.size);
    return sum;
}

// "M H * * *" → minutes into the day; -1 when it is not a plain daily time.
int cronMinute(const QString &cron)
{
    const QStringList f = cron.simplified().split(QLatin1Char(' '));
    bool okM = false, okH = false;
    const int m = f.value(0).toInt(&okM), h = f.value(1).toInt(&okH);
    return f.size() == 5 && okM && okH && m >= 0 && m < 60 && h >= 0 && h < 24 ? h * 60 + m : -1;
}
} // namespace

// Splits a multi-file task into real byte ranges: each file gets its own segments (big files several), so the
// map and the per-file progress come from the same bytes. Used by the seed too.
void splitFileSegments(TaskSnapshot &t)
{
    t.progress.segments.clear();
    for (int i = 0; i < t.files.size(); ++i) {
        const qint64 size = qMax<qint64>(0, t.files.at(i).size), base = fileBase(t, i);
        const int parts = size >= 256 * MiB ? 4 : size >= 32 * MiB ? 2 : 1;
        for (int k = 0; k < parts; ++k)
            t.progress.segments.append(Segment{base + size * k / parts, base + size * (k + 1) / parts, 0, -1,
                                               SegmentState::Pending, 0});
    }
    t.progress.total = wantedBytes(t);
}

DemoTaskManager::DemoTaskManager(QObject *parent) : TaskManager(parent)
{
    epoch_ = QDateTime::currentDateTime();
    wallClock_ = [] { return QDateTime::currentDateTime(); };
    registry_.addResolver(&resolver_);
    queues_ = {QueueConfig{QStringLiteral("default"), 3, 0, {}, {}},
               QueueConfig{QStringLiteral("视频"), 2, 0, {}, {}},
               QueueConfig{QStringLiteral("夜间"), 1, 0, QStringLiteral("0 2 * * *"), QStringLiteral("0 7 * * *")}};
    seed();
    schedule(false);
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

void DemoTaskManager::setClock(std::function<QDateTime()> clock)
{
    wallClock_ = clock ? std::move(clock) : [] { return QDateTime::currentDateTime(); };
    schedule();
}

void DemoTaskManager::setScheduleEnabled(bool on)
{
    if (scheduleOn_ == on)
        return;
    scheduleOn_ = on;
    schedule();
}

QDateTime DemoTaskManager::now() const
{
    return wallClock_();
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

// ---- torrents: a real per-piece bitfield, pieces picked rarest first ----

void DemoTaskManager::initPieces(Sim &s)
{
    const qint64 space = spaceOf(s.snap);
    qint64 len = 256 * KiB;
    while (space / len > 1200)
        len *= 2;
    s.pieceLen = len;
    const int n = int((space + len - 1) / len);
    s.pieceDone = QList<qint64>(n, 0);
    s.avail.resize(n);
    QRandomGenerator swarm(quint32(s.snap.id.value * 7919 + 17));   // how many peers hold each piece
    for (int i = 0; i < n; ++i)
        s.avail[i] = quint8(1 + swarm.bounded(40));
    s.inFlight.clear();
    s.snap.progress.total = wantedBytes(s.snap);
}

qint64 DemoTaskManager::pieceSize(const Sim &s, int piece) const
{
    return qMin(s.pieceLen, spaceOf(s.snap) - qint64(piece) * s.pieceLen);
}

bool DemoTaskManager::pieceWanted(const Sim &s, int piece) const
{
    const qint64 a = qint64(piece) * s.pieceLen, b = a + pieceSize(s, piece);
    qint64 base = 0;
    for (const auto &f : s.snap.files) {
        const qint64 size = qMax<qint64>(0, f.size);
        if (f.wanted && base < b && base + size > a)
            return true;
        base += size;
    }
    return false;
}

// Rarest first: the wanted, missing, idle piece the fewest peers have (ties by a fixed scatter).
int DemoTaskManager::nextPiece(const Sim &s) const
{
    int best = -1;
    quint32 bestKey = 0;
    for (int i = 0; i < s.pieceDone.size(); ++i) {
        if (s.pieceDone[i] >= pieceSize(s, i) || s.inFlight.contains(i) || !pieceWanted(s, i))
            continue;
        const quint32 key = (quint32(s.avail[i]) << 24) | ((quint32(i) * 2654435761u) >> 8);
        if (best < 0 || key < bestKey) {
            best = i;
            bestKey = key;
        }
    }
    return best;
}

void DemoTaskManager::fetchPieces(Sim &s, qint64 bytes)
{
    for (int guard = 0; bytes > 0 && guard < 4096; ++guard) {
        while (s.inFlight.size() < kPiecesInFlight) {
            const int p = nextPiece(s);
            if (p < 0)
                break;
            s.inFlight.append(p);
        }
        if (s.inFlight.isEmpty())
            break;
        const qint64 share = qMax<qint64>(1, bytes / s.inFlight.size());
        for (int k = 0; k < s.inFlight.size() && bytes > 0; ++k) {
            const int p = s.inFlight[k];
            const qint64 got = std::min<qint64>({share, bytes, pieceSize(s, p) - s.pieceDone[p]});
            s.pieceDone[p] += got;
            bytes -= got;
        }
        s.inFlight.removeIf([&](int p) { return s.pieceDone[p] >= pieceSize(s, p); });
    }
    syncPieceFiles(s);
}

void DemoTaskManager::prefillPieces(Sim &s, double fraction)
{
    const qint64 goal = qint64(double(wantedBytes(s.snap)) * fraction);
    qint64 have = 0;
    while (have < goal) {
        const int p = nextPiece(s);
        if (p < 0)
            break;
        s.pieceDone[p] = pieceSize(s, p);
        have += s.pieceDone[p];
    }
    for (int k = 0; k < kPiecesInFlight; ++k) {   // the pieces on the wire right now, partly there
        const int p = nextPiece(s);
        if (p < 0)
            break;
        s.inFlight.append(p);
        s.pieceDone[p] = pieceSize(s, p) * qint64(1 + rng_.bounded(9)) / 10;
    }
    syncPieceFiles(s);
}

// Files, done and the map from the pieces: a partial piece holds its bytes from its start.
void DemoTaskManager::syncPieceFiles(Sim &s)
{
    auto &p = s.snap.progress;
    for (auto &f : s.snap.files)
        f.done = 0;
    QByteArray levels(s.pieceDone.size(), 0);
    for (int i = 0; i < s.pieceDone.size(); ++i) {
        const qint64 got = s.pieceDone[i];
        if (got <= 0)
            continue;
        const qint64 size = pieceSize(s, i);
        levels[i] = char(std::clamp<qint64>(got * 255 / qMax<qint64>(1, size), 1, 255));
        const qint64 a = qint64(i) * s.pieceLen, b = a + got;
        qint64 base = 0;
        for (auto &f : s.snap.files) {
            const qint64 fs = qMax<qint64>(0, f.size);
            f.done += qMax<qint64>(0, qMin(b, base + fs) - qMax(a, base));
            base += fs;
        }
    }
    qint64 done = 0;
    for (const auto &f : s.snap.files)
        done += f.wanted ? f.done : 0;
    p.done = done;
    p.total = wantedBytes(s.snap);
    p.map = ProgressMap{int(levels.size()), levels};
}

// ---- HLS: fragments in playlist order, a few at a time, each with its own size ----

void DemoTaskManager::initFragments(Sim &s, qint64 trueTotal)
{
    QRandomGenerator bitrate(quint32(s.snap.id.value * 104729 + 3));
    QList<double> w(kFragments);
    double sum = 0;
    for (auto &x : w) {
        x = 0.7 + bitrate.bounded(0.6);   // scenes differ in bitrate
        sum += x;
    }
    s.fragSize.resize(kFragments);
    qint64 placed = 0;
    for (int i = 0; i < kFragments; ++i) {
        s.fragSize[i] = i + 1 == kFragments ? trueTotal - placed : qint64(double(trueTotal) * w[i] / sum);
        placed += s.fragSize[i];
    }
    s.fragDone = QList<qint64>(kFragments, 0);
    syncFragments(s);
}

void DemoTaskManager::fetchFragments(Sim &s, qint64 bytes)
{
    constexpr int parallel = 3;
    for (int guard = 0; bytes > 0 && guard < 1024; ++guard) {
        QList<int> open;
        for (int i = 0; i < s.fragSize.size() && open.size() < parallel; ++i)
            if (s.fragDone[i] < s.fragSize[i])
                open.append(i);
        if (open.isEmpty())
            break;
        const qint64 share = qMax<qint64>(1, bytes / open.size());
        for (int i : open) {
            const qint64 got = std::min<qint64>({share, bytes, s.fragSize[i] - s.fragDone[i]});
            s.fragDone[i] += got;
            bytes -= got;
        }
    }
    syncFragments(s);
}

void DemoTaskManager::prefillFragments(Sim &s, double fraction)
{
    const qint64 all = std::accumulate(s.fragSize.cbegin(), s.fragSize.cend(), qint64(0));
    fetchFragments(s, qint64(double(all) * fraction));
}

// done = fetched bytes; total = extrapolated from the finished fragments (core does the same until the end).
void DemoTaskManager::syncFragments(Sim &s)
{
    auto &p = s.snap.progress;
    qint64 done = 0, finishedBytes = 0;
    int finished = 0;
    QByteArray levels(s.fragSize.size(), 0);
    for (int i = 0; i < s.fragSize.size(); ++i) {
        done += s.fragDone[i];
        if (s.fragDone[i] >= s.fragSize[i]) {
            ++finished;
            finishedBytes += s.fragSize[i];
        }
        if (s.fragDone[i] > 0)
            levels[i] = char(std::clamp<qint64>(s.fragDone[i] * 255 / qMax<qint64>(1, s.fragSize[i]), 1, 255));
    }
    p.done = done;
    if (finished == s.fragSize.size())
        p.total = done;
    else if (finished > 0)
        p.total = qMax(done + 1, finishedBytes * s.fragSize.size() / finished);
    p.map = ProgressMap{int(levels.size()), levels};
}

// ---- segments (HTTP, QQ 闪传 shares) ----

void DemoTaskManager::fillMap(Sim &s)
{
    auto &p = s.snap.progress;
    if (!s.pieceDone.isEmpty())
        return syncPieceFiles(s);
    if (!s.fragSize.isEmpty())
        return syncFragments(s);
    if (p.segments.isEmpty())
        return;
    qint64 done = 0, space = 0;
    const QList<Segment> shown = wantedSpace(s.snap);   // the map covers what will be downloaded
    for (const auto &seg : shown)
        space = qMax(space, seg.end);
    QByteArray levels(kHttpCells, 0);
    for (int c = 0; c < kHttpCells; ++c) {
        const qint64 a = space * c / kHttpCells, b = space * (c + 1) / kHttpCells;
        qint64 covered = 0;
        for (const auto &seg : shown) {
            const qint64 lo = qMax(a, seg.begin), hi = qMin(b, seg.begin + seg.done);
            covered += qMax<qint64>(0, hi - lo);
        }
        levels[c] = char(b > a ? std::clamp<qint64>(covered * 255 / (b - a), 0, 255) : 0);
    }
    for (auto &f : s.snap.files)
        f.done = 0;
    for (const auto &seg : p.segments) {
        const int f = fileAt(s.snap, seg.begin);
        if (f >= 0)
            s.snap.files[f].done += seg.done;
        if (segmentWanted(s.snap, seg))
            done += seg.done;
    }
    p.done = done;
    p.map = ProgressMap{kHttpCells, levels};
}

void DemoTaskManager::step(Sim &s, double dt)
{
    auto &p = s.snap.progress;
    if (s.snap.state == TaskState::Resolving) {
        s.resolveLeft -= dt;
        if (s.resolveLeft <= 0) {
            s.resolved = true;
            setState(s, s.needsSelection ? TaskState::Selecting : TaskState::Downloading);
        }
        return;
    }
    if (s.snap.state == TaskState::Seeding) {
        s.phase += dt * 0.7;
        p.upSpeed = qint64(s.upRate * (0.7 + 0.3 * qSin(s.phase)));
        p.downSpeed = 0;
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
    const qint64 before = p.done;
    const qint64 add = qint64(rate * dt);

    if (!p.segments.isEmpty()) {
        const int maxConn = qBound(1, s.snap.spec.options.value(QStringLiteral("maxConnections"), 8).toInt(), 32);
        int active = 0;
        for (const auto &seg : p.segments)
            active += seg.done < seg.end - seg.begin && segmentWanted(s.snap, seg);
        active = qMin(active, maxConn);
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
            if (k >= maxConn || !segmentWanted(s.snap, seg)) {   // waits for a free connection, or skipped
                seg.state = SegmentState::Pending;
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
    } else if (!s.pieceDone.isEmpty()) {
        fetchPieces(s, add);
        p.connections = 34 + int(6 * qSin(s.phase * 0.6));
        p.seeds = 15 + int(3 * qSin(s.phase * 0.4));
        p.upSpeed = qint64(s.upRate * (0.75 + 0.25 * qSin(s.phase * 1.3)));
    } else if (!s.fragSize.isEmpty()) {
        fetchFragments(s, add);
        p.connections = 3;
    } else {
        p.done = p.total > 0 ? qMin(p.total, p.done + add) : p.done + add;
        p.connections = 1;
    }
    // The speed shown is what actually arrived this step (a finishing task slows down, a stalled one shows 0).
    if (dt > 0)
        p.downSpeed = qMax<qint64>(0, qint64(double(p.done - before) / dt));
    if (p.total > 0 && p.done >= p.total) {
        p.downSpeed = 0;
        s.snap.finishedAt = now();
        setState(s, isBt(s.snap) ? TaskState::Seeding : TaskState::Completed);
        emitEvent(TaskEvent::Kind::Completed, s);
    }
}

// ---- queues: as core's scheduler ----

QueueConfig &DemoTaskManager::queueOf(const QString &name)
{
    for (auto &q : queues_)
        if (q.name == name)
            return q;
    queues_.append(QueueConfig{name, 3, 0, {}, {}});
    return queues_.last();
}

bool DemoTaskManager::windowOpen(const QueueConfig &q) const
{
    if (!scheduleOn_ || q.scheduleCron.isEmpty())
        return true;
    const int start = cronMinute(q.scheduleCron), stop = cronMinute(q.stopCron);
    if (start < 0)
        return true;
    const QTime t = now().time();
    const int m = t.hour() * 60 + t.minute();
    if (stop < 0)
        return m >= start;
    return start < stop ? (m >= start && m < stop) : (m >= start || m < stop);
}

void DemoTaskManager::schedule(bool notify)
{
    if (inSchedule_)
        return;
    inSchedule_ = true;
    QList<TaskId> touched;
    for (auto &s : sims_)
        queueOf(s.snap.spec.queue);   // a task's queue always exists (core makes it too)
    for (const QueueConfig &q : std::as_const(queues_)) {
        int taken = 0;
        for (auto &s : sims_)
            taken += s.snap.spec.queue == q.name && holdsQueueSlot(s.snap.state);
        const bool open = windowOpen(q);
        for (auto it = sims_.begin(); it != sims_.end(); ++it) {   // id order = arrival order
            Sim &s = *it;
            if (s.snap.spec.queue != q.name)
                continue;
            if (!open && holdsQueueSlot(s.snap.state)) {   // the window closed: back to waiting
                setState(s, TaskState::Queued);
                touched.append(s.snap.id);
            } else if (open && s.snap.state == TaskState::Queued && taken < qMax(1, q.maxActive)) {
                setState(s, s.resolved ? TaskState::Downloading : TaskState::Resolving);
                ++taken;
                touched.append(s.snap.id);
            }
        }
    }
    inSchedule_ = false;
    if (notify)
        for (TaskId id : touched)
            emit taskChanged(id);
}

void DemoTaskManager::tick(double dt, bool notify)
{
    QList<TaskId> changed;
    bool stateMoved = false;
    for (auto it = sims_.begin(); it != sims_.end(); ++it) {
        const TaskState before = it->snap.state;
        const bool moving = before == TaskState::Downloading || before == TaskState::Resolving
            || before == TaskState::Seeding;
        step(*it, dt);
        stateMoved = stateMoved || before != it->snap.state;
        if (moving || before != it->snap.state)
            changed.append(it->snap.id);
    }
    if (stateMoved)
        schedule(notify);
    if (notify)
        for (TaskId id : changed)
            emit taskChanged(id);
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
    emit event(TaskEvent{kind, published(s.snap)});
}

DemoTaskManager::Sim *DemoTaskManager::find(TaskId id)
{
    auto it = sims_.find(id.value);
    return it == sims_.end() ? nullptr : &*it;
}

// ---- TaskManager calls ----

TaskId DemoTaskManager::add(TaskSpec spec)
{
    const bool torrent = spec.source.startsWith(QLatin1String("magnet:")) || spec.source.endsWith(QLatin1String(".torrent"));
    const QString name = spec.fileName.isEmpty() ? nameFromSource(spec.source) : spec.fileName;
    const bool share = spec.source.contains(QLatin1String("qfile.qq.com/q/"));
    const bool hls = spec.source.contains(QLatin1String(".m3u8"));
    const QString engine = torrent ? QStringLiteral("bt") : share ? QStringLiteral("multi")
        : hls ? QStringLiteral("hls") : QStringLiteral("http");
    Sim &s = make(spec.source, name, engine, -1, TaskState::Queued);
    s.snap.spec = spec;
    if (s.snap.spec.saveDir.isEmpty())
        s.snap.spec.saveDir = downloads();
    queueOf(s.snap.spec.queue);
    s.snap.createdAt = QDateTime::currentDateTime();
    s.resolved = false;
    s.resolveLeft = 1.5;
    // options.wantedFiles: the preview's pick, applied here as core does; absent means every file. Only a task
    // that truly cannot decide asks (askSelection, and no pick).
    const QVariantList pick = spec.options.value(QStringLiteral("wantedFiles")).toList();
    s.needsSelection = spec.options.value(QStringLiteral("askSelection")).toBool() && pick.isEmpty();
    s.baseRate = (3 + rng_.bounded(9.0)) * MiB;
    if (torrent || share) {
        const auto items = torrent ? DemoResolver::torrentFiles(spec.source)
                                   : DemoResolver::shareFiles(spec.source.section(QLatin1Char('/'), -1));
        for (int i = 0; i < items.size(); ++i)
            s.snap.files.append(FileEntry{i, items[i].title, items[i].size, 0,
                                          pick.isEmpty() || pick.contains(QVariant(i)), 4});
        if (torrent) {
            initPieces(s);
            s.upRate = 200 * 1024;
        } else {
            splitFileSegments(s.snap);
        }
    } else {
        const qint64 total = DemoResolver::httpSize(spec.source);
        if (hls) {
            initFragments(s, total);
        } else {
            s.snap.progress.total = total;
            const int n = qBound(1, spec.options.value(QStringLiteral("maxConnections"), 8).toInt(), 32);
            for (int i = 0; i < n; ++i)
                s.snap.progress.segments.append(Segment{total * i / n, total * (i + 1) / n, 0, -1,
                                                        SegmentState::Pending, 0});
        }
    }
    fillMap(s);
    const TaskId id = s.snap.id;
    emit taskAdded(id);
    emitEvent(TaskEvent::Kind::Added, s);
    schedule();
    return id;
}

void DemoTaskManager::start(TaskId id)
{
    Sim *s = find(id);
    if (!s)
        return;
    const TaskState st = s->snap.state;
    if (st != TaskState::Paused && st != TaskState::Failed)
        return;
    if (st == TaskState::Failed) {
        s->snap.error = {};
        s->baseRate = qMax(s->baseRate, 9.0 * MiB);
    }
    setState(*s, TaskState::Queued);   // core's Requeue: the queue decides when it runs
    emit taskChanged(id);
    schedule();
}

void DemoTaskManager::pause(TaskId id)
{
    if (Sim *s = find(id)) {
        const auto st = s->snap.state;
        if (st == TaskState::Downloading || st == TaskState::Queued || st == TaskState::Resolving
            || st == TaskState::Seeding) {
            setState(*s, st == TaskState::Seeding ? TaskState::Completed : TaskState::Paused);
            emit taskChanged(id);
            schedule();
        }
    }
}

void DemoTaskManager::remove(TaskId id, bool)
{
    if (Sim *s = find(id)) {
        emitEvent(TaskEvent::Kind::Removed, *s);
        sims_.remove(id.value);
        emit taskRemoved(id);
        schedule();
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
    for (auto &f : s->snap.files)
        f.wanted = wanted.contains(f.index);
    s->snap.progress.total = wantedBytes(s->snap);
    s->needsSelection = false;
    if (s->baseRate <= 0)
        s->baseRate = 5 * MiB;
    s->upRate = qMax(s->upRate, 150.0 * 1024);
    fillMap(*s);
    setState(*s, TaskState::Downloading);
    emit taskChanged(id);
}

void DemoTaskManager::setFileWanted(TaskId id, qint32 index, bool wanted)
{
    Sim *s = find(id);
    if (!s)
        return;
    for (auto &f : s->snap.files)
        if (f.index == index)
            f.wanted = wanted;
    if (s->snap.state != TaskState::Selecting) {
        auto &p = s->snap.progress;
        p.total = wantedBytes(s->snap);
        s->inFlight.removeIf([&](int piece) { return !pieceWanted(*s, piece); });   // libtorrent drops them too
        fillMap(*s);
        // A file wanted again after the task finished sends it back to its queue.
        if ((s->snap.state == TaskState::Completed || s->snap.state == TaskState::Seeding) && p.done < p.total)
            setState(*s, TaskState::Queued);
    }
    emit taskChanged(id);
    schedule();
}

void DemoTaskManager::moveToQueue(TaskId id, const QString &queue)
{
    if (Sim *s = find(id)) {
        s->snap.spec.queue = queue;
        queueOf(queue);
        emit taskChanged(id);
        schedule();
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

bool DemoTaskManager::relink(qulonglong id, const QString &url)
{
    Sim *s = find(TaskId{id});
    const QString link = url.trimmed();
    if (!s || link.isEmpty() || link == s->snap.spec.source || s->snap.state == TaskState::Completed)
        return false;
    s->snap.spec.source = link;             // the same file from a fresh link: the bytes on disk stay
    s->snap.error = {};
    s->baseRate = qMax(s->baseRate, 9.0 * MiB);
    if (s->snap.state == TaskState::Failed || s->snap.state == TaskState::Paused)
        setState(*s, TaskState::Queued);
    emit taskChanged(TaskId{id});
    schedule();
    return true;
}

QList<TaskSnapshot> DemoTaskManager::tasks() const
{
    QList<TaskSnapshot> out;
    for (const auto &s : sims_)
        out.append(published(s.snap));
    return out;
}

std::optional<TaskSnapshot> DemoTaskManager::task(TaskId id) const
{
    auto it = sims_.find(id.value);
    if (it == sims_.end())
        return std::nullopt;
    return published(it->snap);
}

QList<QueueConfig> DemoTaskManager::queues() const
{
    if (scheduleOn_)
        return queues_;
    QList<QueueConfig> out = queues_;   // the switch is off: no queue has a schedule in force
    for (auto &q : out)
        q.scheduleCron.clear(), q.stopCron.clear();
    return out;
}

void DemoTaskManager::setQueue(const QueueConfig &q)
{
    QueueConfig &existing = queueOf(q.name);
    const bool keepSchedule = !scheduleOn_ && q.scheduleCron.isEmpty() && q.stopCron.isEmpty();
    const QString start = existing.scheduleCron, stop = existing.stopCron;
    existing = q;
    existing.maxActive = qMax(1, q.maxActive);
    if (keepSchedule) {   // parked while the switch is off, as the real wiring parks it
        existing.scheduleCron = start;
        existing.stopCron = stop;
    }
    schedule();
}

} // namespace hxidm::app
