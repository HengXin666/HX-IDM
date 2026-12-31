// The one libtorrent session shared by every bt Job. libtorrent's alert notify queues a pump on the owning thread,
// which routes torrent alerts to the Job that owns the handle; status updates are asked for on a timer only while
// a Job transfers, so an idle session wakes the owning thread for nothing but alerts.
#pragma once

#include "BtOptions.h"

#include <QObject>
#include <QTimer>

#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>

#include <atomic>
#include <unordered_map>
#include <unordered_set>

namespace hxidm::bt {

class BtJob;

class BtSession : public QObject {
    Q_OBJECT
public:
    BtSession(const QString &stateDir, SessionOptions options);
    ~BtSession() override;

    const SessionOptions &options() const { return m_options; }
    lt::session &session() { return m_session; }

    lt::torrent_handle add(lt::add_torrent_params params, BtJob *owner, lt::error_code &ec);
    void detach(const lt::torrent_handle &handle, bool deleteFiles);
    // Session-wide rate limits mirrored from Bandwidth::globalLimit(); 0 = the construction setting.
    void setRateLimits(qint64 down, qint64 up);
    // A Job that moves data (metadata, download, seeding) needs status updates; the timer runs while any does.
    void setTransferring(BtJob *job, bool on);

private:
    void pump();
    void saveState() const;
    QString statePath() const;

    QString m_stateDir;
    SessionOptions m_options;
    lt::session m_session;
    std::unordered_map<lt::torrent_handle, BtJob *> m_jobs;
    std::unordered_set<BtJob *> m_transferring;
    QTimer m_status;
    std::atomic<bool> m_pumpQueued{false};
    std::pair<qint64, qint64> m_rateLimits{-1, -1};
};

} // namespace hxidm::bt
