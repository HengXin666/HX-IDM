// BtJob: file selection, progress read-out and the Bandwidth feedback loop. Lifecycle lives in BtJob.cpp.
#include "BtJob.h"
#include "BtSession.h"

#include "PieceMap.h"

#include <hxidm/services.h>

#include <libtorrent/torrent_info.hpp>

namespace hxidm::bt {
namespace {

constexpr int kMinBandwidthLimit = 4096;       // never throttle a handle to a standstill
constexpr int kBandwidthReleaseAbove = 64 << 20;

int clampLimit(qint64 v) { return int(std::clamp<qint64>(v, 0, INT_MAX)); }

} // namespace

std::vector<lt::download_priority_t> BtJob::chosenPriorities(const lt::file_storage &fs) const
{
    std::vector<lt::download_priority_t> prio;
    for (const lt::file_index_t i : fs.file_range()) {
        const bool wanted = !fs.pad_file_at(i) && m_wantOverrides.value(static_cast<int>(i), true);
        prio.push_back(wanted ? lt::default_priority : lt::dont_download);   // libtorrent pins pad files to 0
    }
    return prio;
}

void BtJob::applySelection()
{
    if (const auto ti = m_handle.torrent_file()) {
        m_handle.prioritize_files(chosenPriorities(ti->files()));
        m_selection = Selection::Applying;
        m_selectionPoll.start();
    }
}

QList<FileEntry> BtJob::selectionOptions() const
{
    const auto ti = m_handle.torrent_file();
    if (!ti)
        return {};
    return fileEntries(ti->files(), {}, chosenPriorities(ti->files()));
}

// Priorities go through the disk thread. Only once they have landed is upload mode lifted, so no piece of an
// unwanted file is requested; a fresh status then tells whether the chosen files were already complete, in
// which case no torrent_finished_alert would come.
void BtJob::releaseSelectionHold()
{
    if (m_selection != Selection::Applying)
        return;
    if (!m_handle.is_valid()) {
        m_selectionPoll.stop();
        return;
    }
    const auto ti = m_handle.torrent_file();
    if (!ti || m_handle.get_file_priorities() != chosenPriorities(ti->files()))
        return;
    m_selection = Selection::Settled;
    m_selectionPoll.stop();
    m_handle.unset_flags(lt::torrent_flags::upload_mode);
    if (m_phase == Phase::Downloading && m_handle.status({}).is_finished)
        onFinished();
}

TaskProgress BtJob::progress() const
{
    TaskProgress p;
    if (!m_hasStatus) {
        if (const auto ti = m_handle.is_valid() ? m_handle.torrent_file() : nullptr)
            p.total = ti->total_size();
        return p;
    }
    p.total = m_status.has_metadata ? m_status.total_wanted : -1;
    p.done = m_status.total_wanted_done;
    const bool active = m_phase == Phase::Downloading || m_phase == Phase::Seeding || m_phase == Phase::Resolving;
    p.downSpeed = active ? m_status.download_payload_rate : 0;
    p.upSpeed = active ? m_status.upload_payload_rate : 0;
    p.connections = active ? m_status.num_peers : 0;
    p.seeds = active ? m_status.num_seeds : 0;
    p.map = downsample(m_status.pieces);
    return p;
}

QList<FileEntry> BtJob::files() const
{
    const auto ti = m_handle.is_valid() ? m_handle.torrent_file() : nullptr;
    if (!ti)
        return {};
    return fileEntries(ti->files(), m_handle.file_progress(lt::torrent_handle::piece_granularity),
                       m_handle.get_file_priorities());
}

void BtJob::setFileWanted(qint32 index, bool wanted)
{
    m_wantOverrides.insert(index, wanted);
    const auto ti = m_handle.is_valid() ? m_handle.torrent_file() : nullptr;
    if (!ti || index < 0 || index >= ti->num_files())
        return;
    m_handle.file_priority(lt::file_index_t(index), wanted ? lt::default_priority : lt::dont_download);
}

void BtJob::addMirror(const QString &url)
{
    if (url.isEmpty() || m_opts.webSeeds.contains(url))
        return;
    m_opts.webSeeds.append(url);
    if (m_handle.is_valid())
        m_handle.add_url_seed(url.toStdString());
}

namespace {
qint64 tighter(qint64 a, qint64 b) { return a > 0 && (b <= 0 || a < b) ? a : b; }   // 0 = unlimited
} // namespace

// Global and per-task limits are read back from Bandwidth and set on libtorrent exactly; the bytes libtorrent
// moved are still charged to the buckets so http jobs share the global budget and queue limits hold.
void BtJob::applyBandwidth()
{
    if (!m_ctx.bandwidth || !m_hasStatus || !m_handle.is_valid())
        return;
    const auto [globalDown, globalUp] = m_ctx.bandwidth->globalLimit();
    m_session->setRateLimits(globalDown, globalUp);
    const qint64 own = tighter(m_opts.downloadLimit, m_ctx.bandwidth->taskLimit(m_ctx.id));
    const std::int64_t total = m_status.total_payload_download;
    const qint64 used = m_lastPayload < 0 ? 0 : qint64(total - m_lastPayload);
    m_lastPayload = total;
    int next = m_bandwidthLimit;
    if (used > 0) {
        const qint64 granted = m_ctx.bandwidth->acquire(m_ctx.id, used);
        if (granted < used)
            next = std::max(kMinBandwidthLimit, clampLimit(granted));
        else if (m_bandwidthLimit > 0)
            next = m_bandwidthLimit > kBandwidthReleaseAbove / 2 ? 0 : m_bandwidthLimit * 3 / 2;
    }
    const int limit = clampLimit(tighter(own, next));
    m_bandwidthLimit = next;
    if (limit == m_handleLimit)
        return;
    m_handleLimit = limit;
    m_handle.set_download_limit(limit > 0 ? limit : -1);
}

} // namespace hxidm::bt
