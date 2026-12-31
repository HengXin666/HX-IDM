// Classifies what the user pasted, at the boundary: one source, or batch text (one per line,
// '#' comments, aria2 input-file style option lines "  out=name" / "  dir=path", tab-separated mirrors).
#pragma once

#include <hxidm/types.h>

namespace hxidm::core {

enum class SourceKind : std::uint8_t { Unknown, Http, Ftp, Magnet, TorrentFile, Ed2k };

struct ParsedSource {
    SourceKind kind = SourceKind::Unknown;
    QString source;        // normalized: trimmed; local path for file:// .torrent
    QString displayName;   // magnet dn, ed2k name, url file name, torrent file base name
    qint64 size = -1;      // magnet xl, ed2k size
    QString fileName;      // batch out=
    QString saveDir;       // batch dir=
    QStringList mirrors;   // batch: further tab-separated uris on the same line
};

class SourceParser {
public:
    static ParsedSource parse(const QString &text);
    static QList<ParsedSource> parseBatch(const QString &text);
    static QString toString(SourceKind kind);
};

} // namespace hxidm::core
