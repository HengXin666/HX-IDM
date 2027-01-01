#include "BtJob.h"

#include "BtSession.h"
#include "TorrentSource.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QNetworkReply>

#include <libtorrent/address.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/write_resume_data.hpp>

namespace hxidm::bt {
namespace {

constexpr int kAddRetryMs = 250;
constexpr int kMaxAddRetries = 40;            // a torrent removed by a previous Job is gone within ~10 s
constexpr qint64 kMaxTorrentBytes = 32 << 20;

std::optional<lt::tcp::endpoint> parseEndpoint(const QString &text)
{
    const int colon = text.lastIndexOf(QLatin1Char(':'));
    if (colon <= 0)
        return std::nullopt;
    QString host = text.left(colon);
    if (host.startsWith(QLatin1Char('[')) && host.endsWith(QLatin1Char(']')))
        host = host.mid(1, host.size() - 2);
    bool ok = false;
    const int port = text.mid(colon + 1).toInt(&ok);
    lt::error_code ec;
    const lt::address addr = lt::make_address(host.toStdString(), ec);
    if (!ok || ec || port <= 0 || port > 65535)
        return std::nullopt;
    return lt::tcp::endpoint(addr, std::uint16_t(port));
}

int clampLimit(qint64 v) { return int(std::clamp<qint64>(v, 0, INT_MAX)); }

std::optional<TaskState> announced(BtJob::Phase p)
{
    switch (p) {
    case BtJob::Phase::Resolving: return TaskState::Resolving;
    case BtJob::Phase::Downloading: return TaskState::Downloading;
    case BtJob::Phase::Seeding: return TaskState::Seeding;
    case BtJob::Phase::Completed: return TaskState::Completed;
    default: return std::nullopt;
    }
}

int payloadFileCount(const lt::torrent_info &ti)
{
    const lt::file_storage &fs = ti.files();
    int n = 0;
    for (const lt::file_index_t i : fs.file_range())
        n += fs.pad_file_at(i) ? 0 : 1;
    return n;
}

} // namespace

BtJob::BtJob(std::shared_ptr<BtSession> session, JobContext ctx)
    : m_session(std::move(session))
    , m_ctx(std::move(ctx))
    , m_opts(TaskOptions::parse(m_ctx.spec))
    , m_resume(m_ctx.resumeState)
{
    m_bandwidthTick.setInterval(1000);
    connect(&m_bandwidthTick, &QTimer::timeout, this, &BtJob::applyBandwidth);
    m_selectionPoll.setInterval(100);   // a priority change that alters nothing posts no status update
    connect(&m_selectionPoll, &QTimer::timeout, this, &BtJob::releaseSelectionHold);
}

BtJob::~BtJob()
{
    m_session->setTransferring(this, false);
    if (m_reply)
        m_reply->abort();
    if (m_handle.is_valid())
        m_session->detach(m_handle, false);
}

void BtJob::start()
{
    switch (m_phase) {
    case Phase::Failed:
        if (m_handle.is_valid())
            m_session->detach(m_handle, false);
        m_handle = {};
        m_hasStatus = false;
        [[fallthrough]];
    case Phase::Idle:
        prepare();
        return;
    case Phase::Selecting:
        applySelection();   // upload mode is lifted once the priorities land, see releaseSelectionHold()
        m_handle.resume();
        enterPhase(Phase::Downloading);
        return;
    case Phase::Paused:
        if (m_resumeTo == Phase::Idle) {
            enterPhase(Phase::Idle, false);
            prepare();
            return;
        }
        if (m_resumeTo != Phase::Selecting && m_resumeTo != Phase::Completed) {
            m_handle.resume();
            rediscoverPeers();
        }
        enterPhase(m_resumeTo);
        return;
    default:
        return;
    }
}

void BtJob::pause()
{
    switch (m_phase) {
    case Phase::Fetching:
        if (m_reply)
            m_reply->abort();
        m_resumeTo = Phase::Idle;
        break;
    case Phase::Idle:
        if (m_retryParams) {
            m_retryParams.reset();
            m_resumeTo = Phase::Idle;
            break;
        }
        return;
    case Phase::Resolving:
    case Phase::Selecting:
    case Phase::Downloading:
    case Phase::Seeding:
        m_resumeTo = m_phase;
        m_handle.pause();
        m_handle.save_resume_data(lt::torrent_handle::flush_disk_cache | lt::torrent_handle::save_info_dict);
        break;
    default:
        return;
    }
    enterPhase(Phase::Paused, false);
}

void BtJob::cancel(bool deleteFiles)
{
    if (m_reply)
        m_reply->abort();
    m_retryParams.reset();
    if (m_handle.is_valid())
        m_session->detach(m_handle, deleteFiles);
    m_handle = {};
    m_bandwidthTick.stop();
    enterPhase(Phase::Cancelled, false);
}

void BtJob::prepare()
{
    if (!m_resume.isEmpty()) {
        ParsedSource parsed = fromResumeData(m_resume);
        if (parsed.ok()) {
            addTorrent(std::move(parsed.params), true);
            return;
        }
    }
    const QString &source = m_ctx.spec.source;
    switch (classify(source)) {
    case SourceKind::Magnet: {
        ParsedSource p = fromMagnet(source);
        return p.ok() ? addTorrent(std::move(p.params), false) : fail(TaskError::Kind::Protocol, p.error, false);
    }
    case SourceKind::File: {
        ParsedSource p = fromTorrentFile(source);
        return p.ok() ? addTorrent(std::move(p.params), false) : fail(TaskError::Kind::Protocol, p.error, false);
    }
    case SourceKind::Url:
        return fetchTorrent();
    case SourceKind::Unsupported:
        return fail(TaskError::Kind::Protocol, QStringLiteral("not a magnet or .torrent: ") + source, false);
    }
}

void BtJob::fetchTorrent()
{
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(m_ctx.spec.source)};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    for (auto it = m_ctx.spec.headers.cbegin(); it != m_ctx.spec.headers.cend(); ++it)
        req.setRawHeader(it.key().toUtf8(), it.value().toUtf8());
    m_reply = m_nam->get(req);
    enterPhase(Phase::Fetching, false);
    emit stateChanged(TaskState::Resolving);
    QNetworkReply *reply = m_reply;
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 got, qint64) {
        if (got > kMaxTorrentBytes)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (m_phase != Phase::Fetching)
            return;   // paused or cancelled meanwhile
        if (reply->error() != QNetworkReply::NoError)
            return fail(TaskError::Kind::Network, QStringLiteral(".torrent fetch failed: ") + reply->errorString(), true);
        ParsedSource p = fromTorrentBytes(reply->readAll());
        if (!p.ok())
            return fail(TaskError::Kind::Protocol, p.error, false);
        addTorrent(std::move(p.params), false);
    });
}

bool BtJob::needsSelection() const
{
    const auto ti = m_handle.torrent_file();
    return !m_opts.autoSelectAll && ti && payloadFileCount(*ti) > 1;
}

void BtJob::addTorrent(lt::add_torrent_params params, bool fromResume)
{
    const lt::add_torrent_params retryCopy = params;
    if (!m_ctx.spec.saveDir.isEmpty())
        params.save_path = m_ctx.spec.saveDir.toStdString();
    for (const QString &t : m_opts.trackers + m_session->options().extraTrackers)
        params.trackers.push_back(t.toStdString());
    for (const QString &w : m_opts.webSeeds)
        params.url_seeds.push_back(w.toStdString());
    for (const QString &p : m_opts.peers)
        if (const auto ep = parseEndpoint(p))
            params.peers.push_back(*ep);
    if (m_opts.downloadLimit > 0)
        params.download_limit = clampLimit(m_opts.downloadLimit);
    if (m_opts.uploadLimit > 0)
        params.upload_limit = clampLimit(m_opts.uploadLimit);
    if (params.ti && !m_wantOverrides.isEmpty())
        params.file_priorities = chosenPriorities(params.ti->files());
    const std::shared_ptr<const lt::torrent_info> ti = params.ti;
    // A resume blob saved while Selecting still carries the upload-mode hold: ask again in that case only.
    const bool held = fromResume && (params.flags & lt::torrent_flags::upload_mode);
    const bool select = ti && !m_opts.autoSelectAll && payloadFileCount(*ti) > 1 && (!fromResume || held);
    params.flags &= ~(lt::torrent_flags::auto_managed | lt::torrent_flags::paused | lt::torrent_flags::upload_mode);
    params.flags |= lt::torrent_flags::duplicate_is_error;
    // Upload mode holds the payload (no piece requests) while metadata and peers keep flowing, until files are chosen.
    if (select || (!ti && !m_opts.autoSelectAll))
        params.flags |= lt::torrent_flags::upload_mode;

    m_directPeers = params.peers;
    lt::error_code ec;
    m_handle = m_session->add(std::move(params), this, ec);
    if (ec == lt::errors::duplicate_torrent && m_addRetries++ < kMaxAddRetries) {
        m_retryParams = retryCopy;
        m_retryFromResume = fromResume;
        enterPhase(Phase::Idle, false);
        QTimer::singleShot(kAddRetryMs, this, [this] {
            if (m_phase != Phase::Idle || !m_retryParams)
                return;
            auto p = std::move(*m_retryParams);
            m_retryParams.reset();
            addTorrent(std::move(p), m_retryFromResume);
        });
        return;
    }
    m_addRetries = 0;
    if (ec)
        return fail(TaskError::Kind::Protocol, QString::fromStdString(ec.message()), ec == lt::errors::duplicate_torrent);
    m_bandwidthTick.start();

    if (!ti)
        return enterPhase(Phase::Resolving);   // metadata_received_alert continues in onMetadata()
    emit metadataReady(QString::fromStdString(ti->name()), ti->total_size());
    if (select) {
        enterPhase(Phase::Selecting, false);
        emit selectionRequired(selectionOptions());
        return;
    }
    enterPhase(Phase::Downloading);
}

void BtJob::onMetadata()
{
    const auto ti = m_handle.torrent_file();
    if (!ti)
        return;
    requestResume();
    const bool select = needsSelection();
    if (!select && !m_opts.autoSelectAll)
        applySelection();   // single file: lift the upload-mode hold (after any early setFileWanted lands)
    if (m_phase == Phase::Paused) {
        m_resumeTo = select ? Phase::Selecting : Phase::Downloading;
    } else {
        enterPhase(select ? Phase::Selecting : Phase::Downloading, !select);
    }
    emit metadataReady(QString::fromStdString(ti->name()), ti->total_size());
    if (select)
        emit selectionRequired(selectionOptions());
}

void BtJob::onFinished()
{
    if (m_phase == Phase::Paused && m_resumeTo == Phase::Downloading) {
        m_resumeTo = Phase::Completed;   // finished just before the pause landed
        requestResume();
        emit finished();
        return;
    }
    if (m_phase != Phase::Downloading && m_phase != Phase::Resolving)
        return;
    m_finishedAtMs = QDateTime::currentMSecsSinceEpoch();
    requestResume();
    const bool seed = m_opts.seedRatio != 0.0;
    enterPhase(seed ? Phase::Seeding : Phase::Completed, false);
    if (!seed)
        m_handle.pause();
    emit finished();
    emit stateChanged(seed ? TaskState::Seeding : TaskState::Completed);
}

// Pausing drops every connection and libtorrent waits minutes before retrying a known peer, so after a pause
// (or the Selecting hold) dial the direct peers again and re-announce.
void BtJob::rediscoverPeers()
{
    for (const lt::tcp::endpoint &ep : m_directPeers)
        m_handle.connect_peer(ep);
    m_handle.force_reannounce();
    if (m_session->options().dht)
        m_handle.force_dht_announce();
}

void BtJob::stopSeeding()
{
    m_handle.pause();
    requestResume();
    enterPhase(Phase::Completed);
}

void BtJob::fail(TaskError::Kind kind, const QString &message, bool retryable)
{
    if (m_handle.is_valid())
        m_handle.pause();
    m_bandwidthTick.stop();
    enterPhase(Phase::Failed, false);
    emit failed(TaskError{kind, message, retryable});
}

void BtJob::requestResume() const
{
    if (m_handle.is_valid())
        m_handle.save_resume_data(lt::torrent_handle::flush_disk_cache | lt::torrent_handle::save_info_dict);
}

void BtJob::enterPhase(Phase p, bool announce)
{
    m_phase = p;
    m_session->setTransferring(this, p == Phase::Resolving || p == Phase::Downloading || p == Phase::Seeding);
    if (announce)
        if (const auto s = announced(p))
            emit stateChanged(*s);
}

void BtJob::onAlert(lt::torrent_alert *alert)
{
    if (auto *a = lt::alert_cast<lt::save_resume_data_alert>(alert)) {
        const std::vector<char> buf = lt::write_resume_data_buf(a->params);
        m_resume = QByteArray(buf.data(), qsizetype(buf.size()));
        emit resumeDataSaved();
    } else if (lt::alert_cast<lt::metadata_received_alert>(alert)) {
        onMetadata();
    } else if (lt::alert_cast<lt::torrent_finished_alert>(alert)) {
        onFinished();
    } else if (auto *e = lt::alert_cast<lt::file_error_alert>(alert)) {
        fail(TaskError::Kind::Disk, QString::fromStdString(e->message()), true);
    } else if (auto *e = lt::alert_cast<lt::torrent_error_alert>(alert)) {
        fail(e->filename()[0] ? TaskError::Kind::Disk : TaskError::Kind::Protocol,
             QString::fromStdString(e->message()), true);
    } else if (auto *e = lt::alert_cast<lt::metadata_failed_alert>(alert)) {
        fail(TaskError::Kind::Protocol, QString::fromStdString(e->message()), false);
    }
}

void BtJob::onStatus(const lt::torrent_status &status)
{
    m_status = status;
    m_hasStatus = true;
    releaseSelectionHold();
    if (m_phase == Phase::Seeding && !status.is_finished && status.state == lt::torrent_status::downloading) {
        enterPhase(Phase::Downloading);   // the user wanted another file after completion
        return;
    }
    if (m_phase != Phase::Seeding)
        return;
    const double ratio = double(status.all_time_upload) / double(std::max<std::int64_t>(status.total_wanted, 1));
    const qint64 seededMs = QDateTime::currentMSecsSinceEpoch() - m_finishedAtMs;
    if ((m_opts.seedRatio >= 0 && ratio >= m_opts.seedRatio)
        || (m_opts.seedMinutes > 0 && seededMs >= qint64(m_opts.seedMinutes) * 60'000))
        stopSeeding();
}

void BtJob::setMaxConnections(int n)
{
    if (m_handle.is_valid())
        m_handle.set_max_connections(n > 0 ? n : -1);
}

QByteArray BtJob::saveState() const
{
    if (m_handle.is_valid() && m_handle.need_save_resume_data())
        requestResume();
    return m_resume;
}

} // namespace hxidm::bt
