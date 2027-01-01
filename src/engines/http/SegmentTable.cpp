#include "SegmentTable.h"

#include <algorithm>

namespace hxidm::http {

namespace {

constexpr qint64 kMiB = 1024 * 1024;

int appendTail(Table &rows, int from, qint64 at)
{
    Row tail;
    tail.seg.begin = at;
    tail.seg.end = rows[from].seg.end;
    rows[from].seg.end = at;
    rows.push_back(tail);
    return int(rows.size()) - 1;
}

void markSlow(Table &rows, const SchedulerConfig &cfg, Clock::time_point now)
{
    // Reference: every warm running row plus finished rows, so a lone straggler is still judged.
    std::vector<qint64> speeds;
    for (const Row &r : rows)
        if (r.lastSpeed > 0 && (r.seg.state == SegmentState::Done || (r.running() && now - r.activeSince >= cfg.warmup)))
            speeds.push_back(r.lastSpeed);
    if (speeds.size() < 2)
        return;
    std::nth_element(speeds.begin(), speeds.begin() + speeds.size() / 2, speeds.end());
    const double threshold = cfg.slowRatio * double(speeds[speeds.size() / 2]);
    for (Row &r : rows) {
        if (!r.running() || now - r.activeSince < cfg.warmup)
            continue;
        if (double(r.lastSpeed) >= threshold) {
            r.slowSince = {};
            r.seg.state = SegmentState::Active;
            continue;
        }
        if (r.slowSince == Clock::time_point{})
            r.slowSince = now;
        if (now - r.slowSince >= cfg.slowFor)
            r.seg.state = SegmentState::Slow;
    }
}

int pickDuePending(const Table &rows, Clock::time_point now)
{
    for (int i = 0; i < int(rows.size()); ++i)
        if (rows[i].seg.state == SegmentState::Pending && rows[i].notBefore <= now)
            return i;
    return -1;
}

int rescueSlow(Table &rows, const SchedulerConfig &cfg)
{
    for (int i = 0; i < int(rows.size()); ++i) {
        Row &r = rows[i];
        if (r.seg.state != SegmentState::Slow)
            continue;
        const qint64 rem = r.remaining();
        const qint64 keep = std::min(std::max(r.lastSpeed * 2, cfg.minKeep), rem / 2);
        if (rem - keep < cfg.minKeep)
            continue;
        r.seg.state = SegmentState::Active;
        r.slowSince = {};
        return appendTail(rows, i, r.pos() + keep);
    }
    return -1;
}

int splitLargest(Table &rows, const SchedulerConfig &cfg)
{
    int best = -1;
    for (int i = 0; i < int(rows.size()); ++i)
        if (rows[i].running() && rows[i].remaining() >= 2 * cfg.minSplit
            && (best < 0 || rows[i].remaining() > rows[best].remaining()))
            best = i;
    if (best < 0)
        return -1;
    return appendTail(rows, best, rows[best].pos() + rows[best].remaining() / 2);
}

} // namespace

Table initialTable(qint64 total, bool ranges, int maxConnections)
{
    Table rows;
    if (total < 0 || !ranges) {
        rows.push_back(Row{.seg = {.begin = 0, .end = total}});
        if (total == 0)
            rows.back().seg.state = SegmentState::Done;
        return rows;
    }
    const qint64 n = std::clamp<qint64>(std::min<qint64>(maxConnections, total / kMiB), 1, maxConnections);
    for (qint64 i = 0; i < n; ++i)
        rows.push_back(Row{.seg = {.begin = total * i / n, .end = total * (i + 1) / n}});
    return rows;
}

std::vector<int> schedule(Table &rows, const SchedulerConfig &cfg, Clock::time_point now)
{
    if (cfg.canSplit)
        markSlow(rows, cfg, now);
    int active = int(std::count_if(rows.begin(), rows.end(), [](const Row &r) { return r.running(); }));
    std::vector<int> start;
    while (active + int(start.size()) < cfg.maxConnections) {
        int i = pickDuePending(rows, now);
        if (i < 0 && cfg.canSplit)
            i = rescueSlow(rows, cfg);
        if (i < 0 && cfg.canSplit)
            i = splitLargest(rows, cfg);
        if (i < 0)
            break;
        rows[i].seg.state = SegmentState::Active;   // reserved; the caller assigns the worker
        rows[i].activeSince = now;
        rows[i].slowSince = {};
        start.push_back(i);
    }
    return start;
}

bool allDone(const Table &rows)
{
    return std::all_of(rows.begin(), rows.end(), [](const Row &r) { return r.seg.state == SegmentState::Done; });
}

qint64 doneBytes(const Table &rows)
{
    qint64 sum = 0;
    for (const Row &r : rows)
        sum += r.seg.done;
    return sum;
}

ProgressMap buildProgressMap(const QList<Segment> &segments, qint64 total, int maxCells)
{
    ProgressMap map;
    if (total <= 0)
        return map;
    map.cells = int(std::min<qint64>(maxCells, total));
    map.levels = QByteArray(map.cells, '\0');
    std::vector<qint64> covered(map.cells, 0);
    for (const Segment &s : segments) {
        qint64 a = std::max<qint64>(0, s.begin), b = std::min(total, s.begin + s.done);
        while (a < b) {
            int cell = int(a * map.cells / total);
            const auto boundary = [&](qint64 c) { return c * total / map.cells; };
            while (boundary(cell + 1) <= a)
                ++cell;
            const qint64 cellEnd = boundary(cell + 1);
            const qint64 upto = std::min(b, cellEnd);
            covered[cell] += upto - a;
            a = upto;
        }
    }
    for (int c = 0; c < map.cells; ++c) {
        const qint64 size = (qint64(c) + 1) * total / map.cells - qint64(c) * total / map.cells;
        map.levels[c] = char(std::min<qint64>(255, covered[c] * 255 / std::max<qint64>(1, size)));
    }
    return map;
}

} // namespace hxidm::http
