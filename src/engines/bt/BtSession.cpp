#include "BtSession.h"

#include "BtJob.h"

#include <QDir>
#include <algorithm>
#include <QFile>
#include <QSaveFile>

#include <libtorrent/alert_types.hpp>
#include <libtorrent/extensions/smart_ban.hpp>
#include <libtorrent/extensions/ut_metadata.hpp>
#include <libtorrent/extensions/ut_pex.hpp>
#include <libtorrent/session_params.hpp>

namespace hxidm::bt {
namespace {

constexpr int kStatusMs = 200;   // state_update_alert at 5 Hz, above the core's 4 Hz progress() poll

lt::settings_pack makeSettings(const SessionOptions &o)
{
    lt::settings_pack p;
    p.set_str(lt::settings_pack::user_agent, "HX-IDM/0.1 libtorrent/" LIBTORRENT_VERSION);
    p.set_str(lt::settings_pack::listen_interfaces, o.listenInterfaces.toStdString());
    p.set_bool(lt::settings_pack::enable_dht, o.dht);
    p.set_bool(lt::settings_pack::enable_lsd, o.lsd);
    p.set_bool(lt::settings_pack::enable_upnp, o.upnp);
    p.set_bool(lt::settings_pack::enable_natpmp, o.natpmp);
    p.set_int(lt::settings_pack::download_rate_limit, int(std::min<qint64>(o.downloadRateLimit, INT_MAX)));
    p.set_int(lt::settings_pack::upload_rate_limit, int(std::min<qint64>(o.uploadRateLimit, INT_MAX)));
    p.set_int(lt::settings_pack::alert_mask, int(lt::alert_category::status | lt::alert_category::error
                                                 | lt::alert_category::storage));
    return p;
}

lt::session_params makeParams(const QString &statePath, const SessionOptions &o)
{
    lt::session_params params;
    QFile f(statePath);
    if (f.open(QIODevice::ReadOnly)) {
        const QByteArray buf = f.readAll();
        try {
            params = lt::read_session_params(lt::span<const char>(buf.constData(), buf.size()),
                                             lt::session_handle::save_dht_state);
        } catch (const std::exception &) {
            params = {};
        }
    }
    params.settings = makeSettings(o);
    params.extensions.clear();
    return params;
}

} // namespace

SessionReaper::~SessionReaper()
{
    for (std::thread &t : m_threads)
        t.join();
}

void SessionReaper::finish(lt::session_proxy proxy)
{
    std::lock_guard lock(m_mutex);
    // The callable, and with it the proxy whose destructor waits for the shutdown, is destroyed on the new thread.
    m_threads.emplace_back([p = std::move(proxy)] {});
}

BtSession::BtSession(const QString &stateDir, SessionOptions options, std::shared_ptr<SessionReaper> reaper)
    : m_stateDir(stateDir)
    , m_options(std::move(options))
    , m_reaper(std::move(reaper))
    , m_session(makeParams(statePath(), m_options))
{
    m_session.add_extension(&lt::create_ut_metadata_plugin);
    if (m_options.pex)
        m_session.add_extension(&lt::create_ut_pex_plugin);
    m_session.add_extension(&lt::create_smart_ban_plugin);
    m_status.setInterval(kStatusMs);
    connect(&m_status, &QTimer::timeout, this, [this] {
        m_session.post_torrent_updates(lt::torrent_handle::query_pieces
                                       | lt::torrent_handle::query_accurate_download_counters);
    });
    // Called on a libtorrent thread when the alert queue turns non-empty; pump() drains it all, re-arming this.
    m_session.set_alert_notify([this] {
        if (!m_pumpQueued.exchange(true))
            QMetaObject::invokeMethod(this, &BtSession::pump, Qt::QueuedConnection);
    });
    pump();
}

BtSession::~BtSession()
{
    m_session.set_alert_notify([] {});
    m_status.stop();
    saveState();
    if (m_reaper)
        m_reaper->finish(m_session.abort());   // ~session then returns at once; the proxy waits elsewhere
}

void BtSession::setTransferring(BtJob *job, bool on)
{
    if (on)
        m_transferring.insert(job);
    else
        m_transferring.erase(job);
    if (m_transferring.empty())
        m_status.stop();
    else if (!m_status.isActive())
        m_status.start();
}

QString BtSession::statePath() const
{
    return m_stateDir.isEmpty() ? QString() : QDir(m_stateDir).filePath(QStringLiteral("bt-session.state"));
}

void BtSession::saveState() const
{
    if (m_stateDir.isEmpty() || !QDir().mkpath(m_stateDir))
        return;
    const std::vector<char> buf = lt::write_session_params_buf(m_session.session_state(lt::session_handle::save_dht_state));
    QSaveFile f(statePath());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(buf.data(), qint64(buf.size()));
        f.commit();
    }
}

lt::torrent_handle BtSession::add(lt::add_torrent_params params, BtJob *owner, lt::error_code &ec)
{
    lt::torrent_handle h = m_session.add_torrent(std::move(params), ec);
    if (!ec)
        m_jobs[h] = owner;
    return h;
}

void BtSession::detach(const lt::torrent_handle &handle, bool deleteFiles)
{
    const auto it = m_jobs.find(handle);
    if (it == m_jobs.end())
        return;
    setTransferring(it->second, false);
    m_jobs.erase(it);
    m_session.remove_torrent(handle, deleteFiles ? lt::session::delete_files : lt::remove_flags_t{});
}

void BtSession::pump()
{
    m_pumpQueued = false;
    std::vector<lt::alert *> alerts;
    m_session.pop_alerts(&alerts);
    for (lt::alert *a : alerts) {
        if (auto *su = lt::alert_cast<lt::state_update_alert>(a)) {
            for (const lt::torrent_status &st : su->status) {
                const auto it = m_jobs.find(st.handle);
                if (it != m_jobs.end())
                    it->second->onStatus(st);
            }
        } else if (auto *ta = dynamic_cast<lt::torrent_alert *>(a)) {
            const auto it = m_jobs.find(ta->handle);
            if (it != m_jobs.end())
                it->second->onAlert(ta);
        }
    }
}

void BtSession::setRateLimits(qint64 down, qint64 up)
{
    const std::pair<qint64, qint64> next{down > 0 ? down : m_options.downloadRateLimit,
                                         up > 0 ? up : m_options.uploadRateLimit};
    if (next == m_rateLimits)
        return;
    m_rateLimits = next;
    lt::settings_pack p;
    p.set_int(lt::settings_pack::download_rate_limit, int(std::clamp<qint64>(next.first, 0, INT_MAX)));
    p.set_int(lt::settings_pack::upload_rate_limit, int(std::clamp<qint64>(next.second, 0, INT_MAX)));
    m_session.apply_settings(std::move(p));
}

} // namespace hxidm::bt
