// M3U8 parsing at the boundary (RFC 8216): master playlists to variants, media playlists to segments.
#pragma once

#include "MediaPlan.h"

#include <QHash>

namespace hxidm::media::hls {

struct Variant {
    QUrl url;
    qint64 bandwidth = 0;
    QString resolution;   // "1920x1080", may be empty
    QString codecs;
    int height() const;
    QString label() const;
};

enum class KeyMethod : std::uint8_t { None, Aes128, SampleAes, Unknown };

struct Key {
    KeyMethod method = KeyMethod::None;
    QUrl uri;
    QByteArray iv;        // empty = derive from media sequence
};

struct Segment {
    QUrl url;
    double duration = 0;
    std::optional<ByteRange> range;
    Key key;
    qint64 sequence = 0;
    bool discontinuity = false;
};

struct MediaPlaylist {
    QList<Segment> segments;
    std::optional<Segment> map;   // EXT-X-MAP init section
    bool endList = false;
    qint64 mediaSequence = 0;
};

struct Playlist {
    bool isMaster = false;
    QList<Variant> variants;      // master only, in playlist order
    MediaPlaylist media;
    QString error;                // non-empty = not a usable playlist
};

Playlist parse(const QByteArray &text, const QUrl &base);
QHash<QString, QString> parseAttributes(QStringView list);

} // namespace hxidm::media::hls
