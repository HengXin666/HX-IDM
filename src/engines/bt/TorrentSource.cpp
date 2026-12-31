#include "TorrentSource.h"

#include <QFileInfo>
#include <QUrl>

#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/torrent_info.hpp>

namespace hxidm::bt {
namespace {

QString localPath(const QString &source)
{
    const QUrl url(source);
    return url.isLocalFile() ? url.toLocalFile() : source;
}

ParsedSource failure(const QString &what, const lt::error_code &ec)
{
    ParsedSource r;
    r.error = what + QStringLiteral(": ") + QString::fromStdString(ec.message());
    return r;
}

} // namespace

SourceKind classify(const QString &source)
{
    if (source.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive))
        return SourceKind::Magnet;
    const QUrl url(source);
    const QString scheme = url.scheme().toLower();
    if ((scheme == QLatin1String("http") || scheme == QLatin1String("https"))
        && url.path().endsWith(QLatin1String(".torrent"), Qt::CaseInsensitive))
        return SourceKind::Url;
    const QFileInfo file(localPath(source));
    if (file.suffix().compare(QLatin1String("torrent"), Qt::CaseInsensitive) == 0
        && (scheme.isEmpty() || scheme == QLatin1String("file") || scheme.size() == 1))  // size 1: "C:" drive
        return SourceKind::File;
    return SourceKind::Unsupported;
}

ParsedSource fromMagnet(const QString &uri)
{
    lt::error_code ec;
    ParsedSource r;
    r.params = lt::parse_magnet_uri(uri.toStdString(), ec);
    return ec ? failure(QStringLiteral("bad magnet"), ec) : r;
}

ParsedSource fromTorrentFile(const QString &path)
{
    try {
        ParsedSource r;
        r.params = lt::load_torrent_file(localPath(path).toStdString());
        return r;
    } catch (const lt::system_error &e) {
        return failure(QStringLiteral("bad .torrent file"), e.code());
    }
}

ParsedSource fromTorrentBytes(const QByteArray &bytes)
{
    try {
        ParsedSource r;
        r.params = lt::load_torrent_buffer(lt::span<const char>(bytes.constData(), bytes.size()));
        return r;
    } catch (const lt::system_error &e) {
        return failure(QStringLiteral("bad .torrent data"), e.code());
    }
}

ParsedSource fromResumeData(const QByteArray &blob)
{
    lt::error_code ec;
    ParsedSource r;
    r.params = lt::read_resume_data(lt::span<const char>(blob.constData(), blob.size()), ec);
    return ec ? failure(QStringLiteral("bad resume data"), ec) : r;
}

} // namespace hxidm::bt
