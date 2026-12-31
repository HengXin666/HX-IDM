// What a resolved stream turns into: tracks of fragments the shared fetcher downloads and the job assembles.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QUrl>
#include <optional>

namespace hxidm::media {

struct ByteRange {
    qint64 offset = 0;
    qint64 length = -1;   // -1 = to the end
    QByteArray header() const;
};

struct Aes128Ref {
    QUrl keyUrl;
    QByteArray iv;        // 16 bytes
};

struct Fragment {
    QUrl url;
    std::optional<ByteRange> range;
    std::optional<Aes128Ref> aes;
};

struct Track {
    QString outputName;               // file name inside the save dir
    std::optional<Fragment> init;     // fMP4 / DASH initialization segment, written first
    QList<Fragment> fragments;
};

struct Plan {
    QList<Track> tracks;
    int fragmentCount() const;        // init segments included
};

} // namespace hxidm::media
