// Speed over a sliding window of (time, total bytes) samples: what a download really moved in the last few
// seconds, not the last 250 ms. A sampled speed jumps (2 MB/s <-> 200 KB/s, #24) whenever a connection stalls
// for a moment, a segment is split or one file hands over to the next.
#pragma once

#include <QtGlobal>

#include <chrono>
#include <deque>

namespace hxidm::core {

class SpeedWindow {
public:
    using Clock = std::chrono::steady_clock;
    explicit SpeedWindow(std::chrono::milliseconds span = std::chrono::milliseconds(3000)) : span_(span) {}

    // total must only grow; a drop (a file dropped, a restart) starts the window again
    void add(Clock::time_point at, qint64 total)
    {
        if (!samples_.empty() && total < samples_.back().second)
            samples_.clear();
        samples_.emplace_back(at, total);
        while (samples_.size() > 2 && at - samples_[1].first >= span_)
            samples_.pop_front();
    }
    void clear() { samples_.clear(); }
    bool ready() const { return samples_.size() >= 2 && samples_.back().first - samples_.front().first >= span_ / 3; }
    qint64 bytesPerSecond() const
    {
        if (samples_.size() < 2)
            return 0;
        const double secs = std::chrono::duration<double>(samples_.back().first - samples_.front().first).count();
        return secs <= 0 ? 0 : qint64(double(samples_.back().second - samples_.front().second) / secs);
    }

private:
    std::chrono::milliseconds span_;
    std::deque<std::pair<Clock::time_point, qint64>> samples_;
};

} // namespace hxidm::core
