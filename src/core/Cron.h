// 5-field cron subset (minute hour day-of-month month day-of-week) with * , - / and a queue's
// start/stop window built on it. Pure; time is always passed in.
#pragma once

#include <hxidm/services.h>

#include <bitset>

namespace hxidm::core {

class CronExpr {
public:
    static std::optional<CronExpr> parse(const QString &text);
    bool matches(const QDateTime &t) const;
    // Latest matching minute at or before t, searched back at most maxDays.
    std::optional<QDateTime> previousFire(const QDateTime &t, int maxDays = 400) const;
    // Earliest matching minute strictly after t, searched ahead at most maxDays.
    std::optional<QDateTime> nextFire(const QDateTime &t, int maxDays = 400) const;

private:
    bool dayMatches(const QDate &d) const;
    std::bitset<60> m_minute;
    std::bitset<24> m_hour;
    std::bitset<32> m_dom;
    std::bitset<13> m_month;
    std::bitset<7> m_dow;     // 0 = Sunday
    bool m_domAny = true;
    bool m_dowAny = true;
};

// Whether a queue may start tasks.
// - no scheduleCron: always open (stopCron ignored).
// - scheduleCron + stopCron: open between a start fire and the next stop fire.
// - scheduleCron only: opens at a start fire and closes again once the queue has no work left.
class QueueWindow {
public:
    void configure(const QueueConfig &q, const QDateTime &now);
    bool update(const QDateTime &previousTick, const QDateTime &now, bool hasWork);
    bool isOpen() const { return m_open; }
    // The next start or stop fire after now; nullopt for a queue without a schedule.
    std::optional<QDateTime> nextFire(const QDateTime &now) const;

private:
    std::optional<CronExpr> m_start;
    std::optional<CronExpr> m_stop;
    bool m_open = true;
};

} // namespace hxidm::core
