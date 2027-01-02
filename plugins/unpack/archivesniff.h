// What a downloaded file really is, by its bytes and not its name: an archive (7z / zip / rar / tar / gz / xz / bz2 /
// zst), one hidden behind another extension (.mp4 / .txt / none), or appended to / embedded in a video or image
// (图种, 夸克/终音社 shares). Plus the volume-set and "解压密码" helpers the unpack hook and the quark plugin share.
//   if (auto s = sniffArchive(path); s.isArchive()) ...   // reads the first 64 KiB and the last 64 KiB
//   const VolumeName v = volumeName("a.7z.002");          // {base "a.7z", index 2}: not the first, skip it
#pragma once

#include <QString>
#include <QStringList>

namespace hxidm::unpack {

struct Sniff {
    QString format;            // "7z", "zip", "rar", "tar", "gz", "xz", "bz2", "zst"; empty = not an archive
    bool disguised = false;    // the name does not say archive, or the archive sits inside a carrier
    bool isArchive() const { return !format.isEmpty(); }
};

// Header magic; else a zip end-of-central-directory that checks out at the tail (appended zip); else, in a video /
// image carrier or an unknown file, a 7z / rar signature or zip local header within `scanBytes` of either end.
Sniff sniffArchive(const QString &path, qint64 scanBytes = 4 << 20);

// Volume names: X.7z.001 / X.zip.001 / X.001 (index from the digits), X.part1.rar / X.part01.rar, X.z01.. + X.zip
// (X.zip is the last volume, index 0 = "the one to open"), X.r00.. + X.rar. index -1 = not a volume name.
struct VolumeName {
    QString base;              // what every volume of the set shares ("X.7z", "X", ...)
    int index = -1;
    bool first = false;        // the one to hand to the extractor
};
VolumeName volumeName(const QString &fileName);

// Every volume of the set `first` opens, that exists in its folder, in order (just `first` when it is no volume set).
QStringList volumeSet(const QString &first);
// A volume of the set is still being downloaded (a "<name>.hxidm" partial beside it) or the numbered run has a gap.
bool volumeSetIncomplete(const QString &first);

// "解压密码: X" / "解压码：X" / "密码: X" lines in the .txt files of `dir` (not recursive, small files, UTF-8 or GB18030).
QStringList passwordHints(const QString &dir);
QStringList passwordHintsIn(const QString &text);

// "x.zip删除" / "x.7z删": the uploader's trick against scanners. Renames the file back; returns the path now.
QString stripScannerSuffix(const QString &path);

// The archive name without volume and archive suffixes: "Pack.part1.rar" -> "Pack", "a.7z.001" -> "a", "v.mp4" -> "v".
QString archiveStem(const QString &path);

} // namespace hxidm::unpack
