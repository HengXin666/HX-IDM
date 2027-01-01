// Health of every plugin upstream, for the 解析插件 status page and the new-task dialog.
// On demand: check() / checkPlugin(). In the background only while active (the window is open): one
// single-shot timer to the next due check, every `interval` (30 min) per upstream, never third-party parse
// servers (they are only checked when asked). Inactive = no timer at all (docs/perf-resident.md).
//   UpstreamMonitor mon(host);
//   connect(&ui, &UiHost::shownChanged, &mon, &UpstreamMonitor::setActive);
#pragma once

#include "plugin/pluginhost.h"

#include <QObject>
#include <QSet>
#include <QTimer>
#include <limits>
#include <optional>

namespace hxidm::plugin {

struct UpstreamRow {
    PluginUpstream source;
    UpstreamStatus status;
    bool checking = false;
};

class UpstreamMonitor : public QObject {
    Q_OBJECT
public:
    explicit UpstreamMonitor(PluginHost &host, QObject *parent = nullptr);

    QList<UpstreamRow> rows() const;
    bool active() const { return m_active; }
    bool backgroundArmed() const { return m_timer.isActive(); }

    void setInterval(std::chrono::milliseconds interval) { m_interval = interval; }
    void setFirstDelay(std::chrono::milliseconds delay) { m_firstDelay = delay; }

public slots:
    void setActive(bool active);
    void check();                                   // every upstream of every enabled plugin, now
    void checkPlugin(const QString &pluginId);

signals:
    void changed();

private:
    static QString key(const PluginUpstream &u) { return u.pluginId + QLatin1Char('/') + u.upstream.id; }
    void start(const PluginUpstream &u);
    void finish(const QString &key, UpstreamStatus status);
    void runDue();
    void arm();
    bool backgroundEligible(const PluginUpstream &u) const;

    PluginHost &m_host;
    QHash<QString, UpstreamStatus> m_status;
    QSet<QString> m_checking;
    QTimer m_timer;
    bool m_active = false;
    std::chrono::milliseconds m_interval{std::chrono::minutes(30)};
    std::chrono::milliseconds m_firstDelay{std::chrono::seconds(3)};
};

} // namespace hxidm::plugin
