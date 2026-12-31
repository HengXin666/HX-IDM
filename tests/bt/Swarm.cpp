#include "Swarm.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QVariantMap>

#include <libtorrent/bencode.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/torrent_info.hpp>

namespace {

lt::settings_pack localPack()
{
    lt::settings_pack p;
    p.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
    p.set_bool(lt::settings_pack::enable_dht, false);
    p.set_bool(lt::settings_pack::enable_lsd, false);
    p.set_bool(lt::settings_pack::enable_upnp, false);
    p.set_bool(lt::settings_pack::enable_natpmp, false);
    p.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);
    return p;
}

} // namespace

Swarm::Swarm(const QString &dir, const QString &root, const QList<PayloadFile> &files)
    : m_seedDir(QDir(dir).filePath(QStringLiteral("seed")))
    , m_torrent(QDir(dir).filePath(root + QStringLiteral(".torrent")))
{
    QRandomGenerator rng(42);
    for (const PayloadFile &f : files) {
        const QString path = QDir(m_seedDir).filePath(f.path);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QByteArray data(f.size, Qt::Uninitialized);
        for (qint64 i = 0; i < f.size; ++i)
            data[i] = char(rng.bounded(256));
        QFile out(path);
        out.open(QIODevice::WriteOnly);
        out.write(data);
    }
    lt::file_storage fs;
    lt::add_files(fs, QDir(m_seedDir).filePath(root).toStdString());
    lt::create_torrent ct(fs, 16 * 1024);
    lt::set_piece_hashes(ct, m_seedDir.toStdString());
    std::vector<char> buf;
    lt::bencode(std::back_inserter(buf), ct.generate());
    QFile out(m_torrent);
    out.open(QIODevice::WriteOnly);
    out.write(buf.data(), qint64(buf.size()));
}

Swarm::~Swarm() = default;

void Swarm::seed()
{
    m_session = std::make_unique<lt::session>(lt::session_params(localPack()));
    lt::add_torrent_params atp;
    atp.ti = std::make_shared<lt::torrent_info>(m_torrent.toStdString());
    atp.save_path = m_seedDir.toStdString();
    atp.flags |= lt::torrent_flags::seed_mode;
    atp.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);
    m_session->add_torrent(std::move(atp));
}

quint16 Swarm::port() const { return m_session ? m_session->listen_port() : 0; }

QString Swarm::magnet() const
{
    const lt::torrent_info ti(m_torrent.toStdString());
    return QString::fromStdString(lt::make_magnet_uri(ti)) + QStringLiteral("&x.pe=127.0.0.1:%1").arg(port());
}

QByteArray Swarm::bytes(const QString &relPath) const
{
    QFile f(QDir(m_seedDir).filePath(relPath));
    f.open(QIODevice::ReadOnly);
    return f.readAll();
}

QVariantMap localEngineSettings()
{
    return {{QStringLiteral("listenInterfaces"), QStringLiteral("127.0.0.1:0")},
            {QStringLiteral("dht"), false}, {QStringLiteral("lsd"), false},
            {QStringLiteral("upnp"), false}, {QStringLiteral("natpmp"), false}};
}

bool sameBytes(const QString &path, const QByteArray &expected)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) && f.readAll() == expected;
}
