#include "plugin/calltable.h"

#include <vector>

namespace hxidm::plugin {

CallTable::CallTable(std::function<void()> onTimeout)
    : m_onTimeout(std::move(onTimeout))
    , m_watchdog([this] { watch(); })
{
}

CallTable::~CallTable()
{
    stop();
}

CallTable::Opened CallTable::open(std::chrono::milliseconds timeout)
{
    std::lock_guard lock(m_mutex);
    const int id = m_nextId++;
    Pending p;
    p.deadline = Clock::now() + timeout;
    p.promise.start();
    QFuture<CallResult> future = p.promise.future();
    if (m_stopping) {
        complete(p, {false, {}, QStringLiteral("plugin runtime stopped")});
        return {id, future};
    }
    m_pending.emplace(id, std::move(p));
    m_cv.notify_all();
    return {id, future};
}

void CallTable::finish(int id, CallResult result)
{
    std::unique_lock lock(m_mutex);
    auto node = m_pending.extract(id);
    lock.unlock();
    if (!node.empty())
        complete(node.mapped(), std::move(result));
}

void CallTable::stop()
{
    std::map<int, Pending> rest;
    {
        std::lock_guard lock(m_mutex);
        if (m_stopping && !m_watchdog.joinable())
            return;
        m_stopping = true;
        rest.swap(m_pending);
        m_cv.notify_all();
    }
    if (m_watchdog.joinable() && m_watchdog.get_id() != std::this_thread::get_id())
        m_watchdog.join();
    for (auto &[id, p] : rest)
        complete(p, {false, {}, QStringLiteral("plugin runtime stopped")});
}

void CallTable::watch()
{
    std::unique_lock lock(m_mutex);
    while (!m_stopping) {
        if (m_pending.empty()) {
            m_cv.wait(lock);
            continue;
        }
        auto earliest = Clock::time_point::max();
        for (const auto &[id, p] : m_pending)
            earliest = std::min(earliest, p.deadline);
        if (m_cv.wait_until(lock, earliest) == std::cv_status::no_timeout && Clock::now() < earliest)
            continue;
        std::vector<Pending> expired;
        const auto now = Clock::now();
        for (auto it = m_pending.begin(); it != m_pending.end();) {
            if (it->second.deadline <= now) {
                expired.push_back(std::move(it->second));
                it = m_pending.erase(it);
            } else {
                ++it;
            }
        }
        if (expired.empty())
            continue;
        lock.unlock();
        if (m_onTimeout)
            m_onTimeout();
        for (auto &p : expired)
            complete(p, {false, {}, QStringLiteral("plugin call timed out")});
        lock.lock();
    }
}

void CallTable::complete(Pending &p, CallResult r)
{
    p.promise.addResult(std::move(r));
    p.promise.finish();
}

} // namespace hxidm::plugin
