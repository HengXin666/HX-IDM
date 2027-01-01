#include "plugin/upstreammonitor.h"

namespace hxidm::plugin {

UpstreamMonitor::UpstreamMonitor(PluginHost &host, QObject *parent) : QObject(parent), m_host(host)
{
    m_timer.setSingleShot(true);
    m_timer.setTimerType(Qt::VeryCoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, &UpstreamMonitor::runDue);
    connect(&m_host, &PluginHost::pluginsChanged, this, [this] {
        arm();
        emit changed();
    });
}

QList<UpstreamRow> UpstreamMonitor::rows() const
{
    QList<UpstreamRow> out;
    for (const PluginUpstream &u : m_host.upstreams()) {
        const QString k = key(u);
        out << UpstreamRow{u, m_status.value(k), m_checking.contains(k)};
    }
    return out;
}

void UpstreamMonitor::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    arm();
}

void UpstreamMonitor::check()
{
    for (const PluginUpstream &u : m_host.upstreams()) {
        if (u.pluginEnabled)
            start(u);
    }
}

void UpstreamMonitor::checkPlugin(const QString &pluginId)
{
    for (const PluginUpstream &u : m_host.upstreams()) {
        if (u.pluginId == pluginId)
            start(u);
    }
}

void UpstreamMonitor::start(const PluginUpstream &u)
{
    const QString k = key(u);
    if (m_checking.contains(k))
        return;
    m_checking.insert(k);
    emit changed();
    m_host.probeUpstream(u.pluginId, u.upstream.id)
        .then(this, [this, k](const UpstreamStatus &s) { finish(k, s); })
        .onCanceled(this, [this, k] {
            UpstreamStatus s;
            s.error = QStringLiteral("检查被取消");
            finish(k, s);
        });
}

void UpstreamMonitor::finish(const QString &k, UpstreamStatus status)
{
    status.checkedAt = QDateTime::currentDateTimeUtc();
    m_status.insert(k, status);
    m_checking.remove(k);
    arm();
    emit changed();
}

bool UpstreamMonitor::backgroundEligible(const PluginUpstream &u) const
{
    return u.pluginEnabled && u.upstream.kind != UpstreamKind::ThirdPartyParse;
}

void UpstreamMonitor::runDue()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const PluginUpstream &u : m_host.upstreams()) {
        const QDateTime at = m_status.value(key(u)).checkedAt;
        if (backgroundEligible(u) && (!at.isValid() || at.addMSecs(m_interval.count()) <= now))
            start(u);
    }
    arm();
}

// Next due time over the eligible upstreams that are not being checked; none (or inactive) = no timer.
void UpstreamMonitor::arm()
{
    m_timer.stop();
    if (!m_active)
        return;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    std::optional<qint64> wait;
    for (const PluginUpstream &u : m_host.upstreams()) {
        if (!backgroundEligible(u) || m_checking.contains(key(u)))
            continue;
        const QDateTime at = m_status.value(key(u)).checkedAt;
        const qint64 due = at.isValid() ? std::max<qint64>(0, now.msecsTo(at.addMSecs(m_interval.count())))
                                        : qint64(m_firstDelay.count());
        wait = std::min(wait.value_or(due), due);
    }
    if (wait)
        m_timer.start(int(std::min<qint64>(*wait, std::numeric_limits<int>::max())));
}

} // namespace hxidm::plugin
