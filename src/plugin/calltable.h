// Pending script calls with deadlines. A watchdog thread (independent of any Qt event loop) fails a
// call with a timeout error at its deadline and fires onTimeout, which interrupts the JS engine.
// Whoever finishes a call first wins; late completions are dropped.
#pragma once

#include <QFuture>
#include <QJsonValue>
#include <QPromise>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace hxidm::plugin {

struct CallResult {
    bool ok = false;
    QJsonValue value;
    QString error;
};

class CallTable {
public:
    explicit CallTable(std::function<void()> onTimeout);
    ~CallTable();
    CallTable(const CallTable &) = delete;
    CallTable &operator=(const CallTable &) = delete;

    struct Opened {
        int id;
        QFuture<CallResult> future;
    };
    Opened open(std::chrono::milliseconds timeout);
    void finish(int id, CallResult result);
    void stop();   // fails every pending call; idempotent

private:
    using Clock = std::chrono::steady_clock;
    struct Pending {
        QPromise<CallResult> promise;
        Clock::time_point deadline;
    };
    void watch();
    static void complete(Pending &p, CallResult r);

    std::function<void()> m_onTimeout;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::map<int, Pending> m_pending;
    int m_nextId = 1;
    bool m_stopping = false;
    std::thread m_watchdog;
};

} // namespace hxidm::plugin
