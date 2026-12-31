#include "Cron.h"

#include "Log.h"

#include <QTimeZone>

namespace hxidm::core {

namespace {
// Parses one field into bits [lo, hi]. Returns false on syntax or range errors.
template <size_t N>
bool parseField(const QString &field, int lo, int hi, std::bitset<N> &bits, bool &any)
{
    any = field == QLatin1String("*");
    for (const QString &item : field.split(u',')) {
        QString range = item;
        int step = 1;
        if (const int slash = item.indexOf(u'/'); slash >= 0) {
            bool ok = false;
            step = item.mid(slash + 1).toInt(&ok);
            if (!ok || step <= 0)
                return false;
            range = item.left(slash);
        }
        int from = lo, to = hi;
        if (range != QLatin1String("*")) {
            const auto parts = range.split(u'-');
            bool ok1 = false, ok2 = true;
            from = parts[0].toInt(&ok1);
            to = from;
            if (parts.size() == 2)
                to = parts[1].toInt(&ok2);
            else if (item.contains(u'/'))
                to = hi;
            if (parts.size() > 2 || !ok1 || !ok2 || from < lo || to > hi || from > to)
                return false;
        }
        for (int v = from; v <= to; v += step)
            bits.set(size_t(v));
    }
    return true;
}

QDateTime floorMinute(const QDateTime &t)
{
    QDateTime f = t;
    f.setTime(QTime(t.time().hour(), t.time().minute()));
    return f;
}
} // namespace

std::optional<CronExpr> CronExpr::parse(const QString &text)
{
    const auto f = text.simplified().split(u' ');
    if (f.size() != 5)
        return std::nullopt;
    CronExpr c;
    bool minuteAny = false, hourAny = false, monthAny = false;
    std::bitset<8> dow;
    if (!parseField(f[0], 0, 59, c.m_minute, minuteAny) || !parseField(f[1], 0, 23, c.m_hour, hourAny)
        || !parseField(f[2], 1, 31, c.m_dom, c.m_domAny) || !parseField(f[3], 1, 12, c.m_month, monthAny)
        || !parseField(f[4], 0, 7, dow, c.m_dowAny))
        return std::nullopt;
    for (int d = 0; d < 7; ++d)
        c.m_dow[size_t(d)] = dow[size_t(d)] || (d == 0 && dow[7]);
    return c;
}

bool CronExpr::dayMatches(const QDate &d) const
{
    if (!m_month[size_t(d.month())])
        return false;
    const bool dom = m_dom[size_t(d.day())];
    const bool dow = m_dow[size_t(d.dayOfWeek() % 7)];
    if (m_domAny && m_dowAny)
        return true;
    if (m_domAny)
        return dow;
    if (m_dowAny)
        return dom;
    return dom || dow;   // classic cron: both restricted means either
}

bool CronExpr::matches(const QDateTime &t) const
{
    return dayMatches(t.date()) && m_hour[size_t(t.time().hour())] && m_minute[size_t(t.time().minute())];
}

std::optional<QDateTime> CronExpr::previousFire(const QDateTime &t, int maxDays) const
{
    QDateTime c = floorMinute(t);
    const QDateTime limit = c.addDays(-maxDays);
    while (c >= limit) {
        if (!dayMatches(c.date())) {
            c = QDateTime(c.date(), QTime(0, 0), c.timeZone()).addSecs(-60);
        } else if (!m_hour[size_t(c.time().hour())]) {
            c.setTime(QTime(c.time().hour(), 0));
            c = c.addSecs(-60);
        } else if (!m_minute[size_t(c.time().minute())]) {
            c = c.addSecs(-60);
        } else {
            return c;
        }
    }
    return std::nullopt;
}

std::optional<QDateTime> CronExpr::nextFire(const QDateTime &t, int maxDays) const
{
    QDateTime c = floorMinute(t).addSecs(60);
    const QDateTime limit = c.addDays(maxDays);
    while (c <= limit) {
        if (!dayMatches(c.date())) {
            c = QDateTime(c.date().addDays(1), QTime(0, 0), c.timeZone());
        } else if (!m_hour[size_t(c.time().hour())]) {
            c = QDateTime(c.date(), QTime(c.time().hour(), 0), c.timeZone()).addSecs(3600);
        } else if (!m_minute[size_t(c.time().minute())]) {
            c = c.addSecs(60);
        } else {
            return c;
        }
    }
    return std::nullopt;
}

namespace {
std::optional<CronExpr> parseOrWarn(const QString &queue, const QString &text)
{
    if (text.trimmed().isEmpty())
        return std::nullopt;
    auto c = CronExpr::parse(text);
    if (!c)
        qCWarning(lcCore) << "queue" << queue << "has an invalid cron" << text << "- ignored";
    return c;
}
} // namespace

void QueueWindow::configure(const QueueConfig &q, const QDateTime &now)
{
    m_start = parseOrWarn(q.name, q.scheduleCron);
    m_stop = m_start ? parseOrWarn(q.name, q.stopCron) : std::nullopt;
    if (!m_start) {
        m_open = true;
    } else if (m_stop) {
        const auto s = m_start->previousFire(now);
        const auto e = m_stop->previousFire(now);
        m_open = s && (!e || *s > *e);
    } else {
        m_open = false;
    }
}

std::optional<QDateTime> QueueWindow::nextFire(const QDateTime &now) const
{
    if (!m_start)
        return std::nullopt;
    auto next = m_start->nextFire(now);
    if (m_stop)
        if (const auto e = m_stop->nextFire(now); e && (!next || *e < *next))
            next = e;
    return next;
}

bool QueueWindow::update(const QDateTime &previousTick, const QDateTime &now, bool hasWork)
{
    if (!m_start)
        return m_open = true;
    const auto s = m_start->previousFire(now);
    const auto e = m_stop ? m_stop->previousFire(now) : std::nullopt;
    const bool startFired = s && *s > previousTick;
    const bool stopFired = e && *e > previousTick;
    if (startFired && stopFired)
        m_open = *s > *e;
    else if (startFired)
        m_open = true;
    else if (stopFired)
        m_open = false;
    if (!m_stop && m_open && !hasWork && !startFired)
        m_open = false;
    return m_open;
}

} // namespace hxidm::core
