// One torrent in the shared session. Phase is a single enum; every libtorrent alert is mapped to a phase change.
#pragma once

#include "BtOptions.h"

#include <hxidm/engine.h>

#include <QHash>
#include <QPointer>
#include <QTimer>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_status.hpp>

#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace libtorrent { struct torrent_alert; }

namespace hxidm::bt {

class BtSession;

class BtJob : public Job {
    Q_OBJECT
public:
    enum class Phase : std::uint8_t {
        Idle, Fetching, Resolving, Selecting, Downloading, Paused, Seeding, Completed, Failed, Cancelled
    };

    BtJob(std::shared_ptr<BtSession> session, JobContext ctx);
    ~BtJob() override;

    void start() override;
    void pause() override;
    void cancel(bool deleteFiles) override;
    TaskProgress progress() const override;
    QList<FileEntry> files() const override;
    void setFileWanted(qint32 index, bool wanted) override;
    void setMaxConnections(int n) override;
    void addMirror(const QString &url) override;   // BEP 19 web seed on the live handle
    QByteArray saveState() const override;   // latest resume blob; also asks libtorrent for a fresher one

    Phase phase() const { return m_phase; }

    // Called by BtSession's alert pump.
    void onAlert(lt::torrent_alert *alert);
    void onStatus(const lt::torrent_status &status);

signals:
    void resumeDataSaved();                  // a new saveState() blob is available

private:
    void prepare();
    void fetchTorrent();
    void addTorrent(lt::add_torrent_params params, bool fromResume);
    void onMetadata();
    void onFinished();
    void stopSeeding();
    void fail(TaskError::Kind kind, const QString &message, bool retryable);
    void requestResume() const;
    void enterPhase(Phase p, bool announce = true);
    void applyBandwidth();
    bool needsSelection() const;
    std::vector<lt::download_priority_t> chosenPriorities(const lt::file_storage &fs) const;
    void applySelection();
    QList<FileEntry> selectionOptions() const;
    void releaseSelectionHold();
    void rediscoverPeers();

    std::shared_ptr<BtSession> m_session;
    JobContext m_ctx;
    TaskOptions m_opts;
    Phase m_phase = Phase::Idle;
    Phase m_resumeTo = Phase::Idle;
    enum class Selection : std::uint8_t { Settled, Applying } m_selection = Selection::Settled;
    lt::torrent_handle m_handle;
    lt::torrent_status m_status;
    bool m_hasStatus = false;
    QByteArray m_resume;
    std::vector<lt::tcp::endpoint> m_directPeers;   // spec peers + magnet x.pe
    QHash<qint32, bool> m_wantOverrides;
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_reply;
    std::optional<lt::add_torrent_params> m_retryParams;
    bool m_retryFromResume = false;
    int m_addRetries = 0;
    qint64 m_finishedAtMs = 0;
    QTimer m_bandwidthTick;
    QTimer m_selectionPoll;
    std::int64_t m_lastPayload = -1;
    int m_bandwidthLimit = 0;   // handle download limit imposed by ctx.bandwidth feedback, 0 = none
    int m_handleLimit = -1;     // last value set on the handle (tightest of options, task limit, feedback)
};

} // namespace hxidm::bt
