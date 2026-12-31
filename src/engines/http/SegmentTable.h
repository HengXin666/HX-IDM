// The segment table: a vector of rows (contract Segment + scheduling facts) and one scheduler function.
// Rows are only appended, so a row index is a stable handle for a running transfer.
#pragma once

#include <hxidm/types.h>

#include <chrono>
#include <vector>

namespace hxidm::http {

using Clock = std::chrono::steady_clock;

struct Row {
    Segment seg;
    int retries = 0;
    Clock::time_point notBefore{};      // retry backoff: Pending rows wait until then
    Clock::time_point slowSince{};      // epoch = currently not slow
    Clock::time_point activeSince{};
    int source = -1;                    // index into the job's source list while Active
    qint64 lastSpeed = 0;               // last measured speed, kept after the row is done

    qint64 pos() const { return seg.begin + seg.done; }
    qint64 remaining() const { return seg.end < 0 ? -1 : seg.end - pos(); }
    bool running() const { return seg.state == SegmentState::Active || seg.state == SegmentState::Slow; }
};

struct SchedulerConfig {
    int maxConnections = 8;
    bool canSplit = true;                       // false without range support
    qint64 minSplit = 256 * 1024;               // never create a new range below this
    qint64 minKeep = 16 * 1024;                 // a rescued slow segment keeps at least this much
    double slowRatio = 0.3;
    std::chrono::milliseconds slowFor{5000};
    std::chrono::milliseconds warmup{1000};     // speed is not judged before a segment ran this long
};

using Table = std::vector<Row>;

// Initial ranges: min(maxConnections, size / 1 MiB), at least one. total < 0 or !ranges -> one open range.
Table initialTable(qint64 total, bool ranges, int maxConnections);

// Marks slow rows, then fills free connections: due Pending rows first, then the tail of a Slow row,
// then half of the largest remaining range. Mutates `rows` (splits append) and returns rows to start.
std::vector<int> schedule(Table &rows, const SchedulerConfig &cfg, Clock::time_point now);

bool allDone(const Table &rows);
qint64 doneBytes(const Table &rows);
ProgressMap buildProgressMap(const QList<Segment> &segments, qint64 total, int maxCells = 100);

} // namespace hxidm::http
