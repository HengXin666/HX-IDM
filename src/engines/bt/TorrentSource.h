// Turns TaskSpec::source (magnet, local .torrent, http(s) .torrent url) or a resume blob into add_torrent_params.
#pragma once

#include <QByteArray>
#include <QString>

#include <libtorrent/add_torrent_params.hpp>

namespace hxidm::bt {

enum class SourceKind : std::uint8_t { Unsupported, Magnet, File, Url };

SourceKind classify(const QString &source);

struct ParsedSource {
    lt::add_torrent_params params;
    QString error;                  // empty on success
    bool ok() const { return error.isEmpty(); }
};

ParsedSource fromMagnet(const QString &uri);
ParsedSource fromTorrentFile(const QString &path);
ParsedSource fromTorrentBytes(const QByteArray &bytes);
ParsedSource fromResumeData(const QByteArray &blob);

} // namespace hxidm::bt
