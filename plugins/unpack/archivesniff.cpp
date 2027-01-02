#include "archivesniff.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringDecoder>

#include <algorithm>

namespace hxidm::unpack {

namespace {
const QByteArray k7z = QByteArray::fromHex("377abcaf271c");
const QByteArray kRar = QByteArray("Rar!\x1a\x07", 6);
const QByteArray kXz = QByteArray::fromHex("fd377a585a00");
const QByteArray kZst = QByteArray::fromHex("28b52ffd");

// A zip whose first entry says it is a document or an app package, not something to unpack
const QStringList kZipDocuments{QStringLiteral("mimetype"), QStringLiteral("[Content_Types].xml"),
                                QStringLiteral("AndroidManifest.xml"), QStringLiteral("META-INF/"),
                                QStringLiteral("_rels/"), QStringLiteral("word/"), QStringLiteral("xl/"),
                                QStringLiteral("ppt/"), QStringLiteral("docProps/")};
const QStringList kDocumentSuffixes{QStringLiteral("docx"), QStringLiteral("xlsx"), QStringLiteral("pptx"),
                                    QStringLiteral("odt"), QStringLiteral("ods"), QStringLiteral("odp"),
                                    QStringLiteral("epub"), QStringLiteral("apk"), QStringLiteral("aab"),
                                    QStringLiteral("xapk"), QStringLiteral("ipa"), QStringLiteral("jar"),
                                    QStringLiteral("xpi"), QStringLiteral("crx"), QStringLiteral("whl"),
                                    QStringLiteral("nupkg"), QStringLiteral("vsix"), QStringLiteral("msix"),
                                    QStringLiteral("appx"), QStringLiteral("3mf"), QStringLiteral("kmz"),
                                    QStringLiteral("deb"), QStringLiteral("rpm"), QStringLiteral("appimage")};
const QStringList kArchiveSuffixes{QStringLiteral("7z"), QStringLiteral("zip"), QStringLiteral("rar"),
                                   QStringLiteral("tar"), QStringLiteral("tgz"), QStringLiteral("gz"),
                                   QStringLiteral("xz"), QStringLiteral("txz"), QStringLiteral("bz2"),
                                   QStringLiteral("tbz2"), QStringLiteral("zst"), QStringLiteral("cbz"),
                                   QStringLiteral("cbr"), QStringLiteral("cb7")};

quint16 le16(const QByteArray &b, qsizetype at) { return quint16(uchar(b[at])) | quint16(uchar(b[at + 1])) << 8; }
quint32 le32(const QByteArray &b, qsizetype at) { return quint32(le16(b, at)) | quint32(le16(b, at + 2)) << 16; }

QString headerFormat(const QByteArray &h)
{
    if (h.startsWith(k7z))
        return QStringLiteral("7z");
    if (h.startsWith("PK\x03\x04") || h.startsWith("PK\x05\x06") || h.startsWith("PK\x07\x08"))
        return QStringLiteral("zip");
    if (h.startsWith(kRar))
        return QStringLiteral("rar");
    if (h.startsWith(kXz))
        return QStringLiteral("xz");
    if (h.startsWith(kZst))
        return QStringLiteral("zst");
    if (h.startsWith("\x1f\x8b\x08"))
        return QStringLiteral("gz");
    if (h.size() >= 10 && h.startsWith("BZh") && h.at(3) >= '1' && h.at(3) <= '9' && h.mid(4, 6) == QByteArray::fromHex("314159265359"))
        return QStringLiteral("bz2");
    if (h.size() >= 262 && h.mid(257, 5) == "ustar")
        return QStringLiteral("tar");
    return {};
}

// Video / image / audio containers that share sites hide archives in
bool isCarrier(const QByteArray &h)
{
    return h.mid(4, 4) == "ftyp" || h.startsWith("\xff\xd8\xff") || h.startsWith("\x89PNG") || h.startsWith("GIF8")
        || h.startsWith("RIFF") || h.startsWith(QByteArray::fromHex("1a45dfa3")) || h.startsWith("FLV")
        || h.startsWith("ID3") || h.startsWith("OggS") || h.startsWith("fLaC") || h.startsWith(QByteArray::fromHex("3026b275"));
}

bool zipIsDocument(const QByteArray &h)
{
    if (!h.startsWith("PK\x03\x04") || h.size() < 30)
        return false;
    const int nameLen = le16(h, 26);
    const QString first = QString::fromUtf8(h.mid(30, nameLen));
    return std::any_of(kZipDocuments.begin(), kZipDocuments.end(), [&](const QString &d) { return first.startsWith(d); });
}

// End of central directory inside `tail` (the file's last bytes) that is consistent with the file: its comment
// runs to the end, and the central directory it points at sits right before it
bool tailHasZip(const QByteArray &tail, qint64 fileSize)
{
    const qint64 tailStart = fileSize - tail.size();
    for (qsizetype at = tail.lastIndexOf("PK\x05\x06"); at >= 0; at = at > 0 ? tail.lastIndexOf("PK\x05\x06", at - 1) : -1) {
        if (at + 22 > tail.size())
            continue;
        if (tailStart + at + 22 + le16(tail, at + 20) != fileSize)
            continue;
        const quint32 cdSize = le32(tail, at + 12);
        if (cdSize == 0xffffffffu)
            return at >= 20 && tail.mid(at - 20, 4) == "PK\x06\x07";   // zip64: its locator sits right before
        if (le16(tail, at + 10) == 0)
            continue;   // no entries: nothing to unpack
        const qint64 cdStart = at - qint64(cdSize);
        if (cdStart >= 0)
            return tail.mid(cdStart, 4) == "PK\x01\x02";
        return cdSize < quint32(tailStart + at);   // directory longer than the tail we read: trust the counts
    }
    return false;
}

// A 7z / rar signature or a plausible zip local header somewhere in `b`
bool embedded(const QByteArray &b, qsizetype from)
{
    if (b.indexOf(k7z, from) >= 0 || b.indexOf(kRar, from) >= 0)
        return true;
    for (qsizetype at = b.indexOf("PK\x03\x04", from); at >= 0 && at + 30 <= b.size(); at = b.indexOf("PK\x03\x04", at + 1)) {
        const int version = uchar(b[at + 4]);
        const int method = le16(b, at + 8);
        const int nameLen = le16(b, at + 26);
        if (version <= 63 && (method == 0 || method == 8 || method == 12 || method == 14 || method == 93 || method == 99)
            && nameLen > 0 && nameLen < 1024)
            return true;
    }
    return false;
}

const QRegularExpression kNumbered(QStringLiteral("^(.+)\\.(\\d{3})$"));
const QRegularExpression kPartRar(QStringLiteral("^(.+)\\.part(\\d+)\\.rar$"), QRegularExpression::CaseInsensitiveOption);
const QRegularExpression kZipSplit(QStringLiteral("^(.+)\\.z(\\d{2})$"), QRegularExpression::CaseInsensitiveOption);
const QRegularExpression kRarOld(QStringLiteral("^(.+)\\.r(\\d{2})$"), QRegularExpression::CaseInsensitiveOption);

QString readText(const QString &path)
{
    QFile f(path);
    if (f.size() > 64 * 1024 || !f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray raw = f.readAll();
    QStringDecoder utf8(QStringDecoder::Utf8);
    QString text = utf8.decode(raw);
    if (!utf8.hasError())
        return text;
    QStringDecoder gb("GB18030");
    if (gb.isValid()) {
        text = gb.decode(raw);
        if (!gb.hasError())
            return text;
    }
    return QString::fromUtf8(raw);
}
} // namespace

Sniff sniffArchive(const QString &path, qint64 scanBytes)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() < 32)
        return {};
    const qint64 size = f.size();
    QByteArray head = f.read(64 * 1024);
    const QFileInfo fi(path);
    const QString suffix = fi.suffix().toLower();
    const bool namedArchive = kArchiveSuffixes.contains(suffix) || volumeName(fi.fileName()).index >= 0;
    if (kDocumentSuffixes.contains(suffix))
        return {};
    if (QString fmt = headerFormat(head.left(512)); !fmt.isEmpty()) {
        if (fmt == QLatin1String("zip") && zipIsDocument(head))
            return {};
        return {fmt, !namedArchive};
    }
    const qint64 tailLen = std::min<qint64>(size, 64 * 1024 + 22);
    f.seek(size - tailLen);
    const QByteArray tail = f.read(tailLen);
    if (tailHasZip(tail, size))
        return {QStringLiteral("zip"), true};
    if (!isCarrier(head))
        return {};
    f.seek(head.size());
    head += f.read(std::max<qint64>(0, scanBytes - head.size()));
    if (embedded(head, 16))
        return {head.indexOf(k7z, 16) >= 0 ? QStringLiteral("7z") : head.indexOf(kRar, 16) >= 0 ? QStringLiteral("rar") : QStringLiteral("zip"), true};
    if (size > head.size()) {
        const qint64 from = std::max<qint64>(head.size(), size - scanBytes);
        f.seek(from);
        const QByteArray end = f.read(size - from);
        if (embedded(end, 0))
            return {end.indexOf(k7z) >= 0 ? QStringLiteral("7z") : end.indexOf(kRar) >= 0 ? QStringLiteral("rar") : QStringLiteral("zip"), true};
    }
    return {};
}

VolumeName volumeName(const QString &fileName)
{
    if (auto m = kPartRar.match(fileName); m.hasMatch())
        return {m.captured(1), m.captured(2).toInt(), m.captured(2).toInt() == 1};
    if (auto m = kNumbered.match(fileName); m.hasMatch())
        return {m.captured(1), m.captured(2).toInt(), m.captured(2).toInt() == 1};
    if (auto m = kZipSplit.match(fileName); m.hasMatch())
        return {m.captured(1), m.captured(2).toInt(), false};
    if (auto m = kRarOld.match(fileName); m.hasMatch())
        return {m.captured(1), m.captured(2).toInt() + 1, false};
    return {};
}

QStringList volumeSet(const QString &first)
{
    const QFileInfo fi(first);
    const QDir dir = fi.dir();
    const QString name = fi.fileName();
    const VolumeName v = volumeName(name);
    QList<std::pair<int, QString>> found;
    const QStringList files = dir.entryList(QDir::Files);
    for (const QString &f : files) {
        const VolumeName o = volumeName(f);
        if (v.index >= 0) {
            if (o.index >= 0 && o.base == v.base && (kPartRar.match(f).hasMatch() == kPartRar.match(name).hasMatch()))
                found.append({o.index, dir.filePath(f)});
        } else if (o.index >= 0 && !o.first) {
            // X.zip + X.z01.., X.rar + X.r00..: the named one is opened, the numbered ones are its volumes
            const QString stem = fi.completeBaseName();
            const bool zip = fi.suffix().compare(QLatin1String("zip"), Qt::CaseInsensitive) == 0;
            const bool rar = fi.suffix().compare(QLatin1String("rar"), Qt::CaseInsensitive) == 0;
            if (o.base == stem && ((zip && kZipSplit.match(f).hasMatch()) || (rar && kRarOld.match(f).hasMatch())))
                found.append({o.index, dir.filePath(f)});
        }
    }
    std::sort(found.begin(), found.end());
    QStringList out;
    if (v.index < 0)
        out << first;
    for (const auto &p : std::as_const(found))
        out << p.second;
    return out;
}

bool volumeSetIncomplete(const QString &first)
{
    const QFileInfo fi(first);
    const VolumeName v = volumeName(fi.fileName());
    const QString stem = v.index >= 0 ? v.base : fi.completeBaseName();
    // a partial of any volume of the set (the http engine writes <name>.hxidm until the file is whole)
    const QStringList partials = fi.dir().entryList({QStringLiteral("*.hxidm")}, QDir::Files);
    for (const QString &p : partials) {
        const QString whole = p.chopped(6);
        const VolumeName o = volumeName(whole);
        if (whole == fi.fileName() || (o.index >= 0 && o.base == stem))
            return true;
    }
    if (v.index < 0)
        return false;
    int expect = 1;
    for (const QString &vol : volumeSet(first))
        if (volumeName(QFileInfo(vol).fileName()).index != expect++)
            return true;
    return false;
}

QStringList passwordHintsIn(const QString &text)
{
    static const QRegularExpression re(QStringLiteral("(?:解[压壓]密[码碼]|解[压壓]码)\\s*[:：]?\\s*(\\S+)"
                                                      "|(?:^|[^解])(?:密[码碼]|password|pwd|pass)\\s*[:：=]\\s*(\\S+)"),
                                       QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression trim(QStringLiteral("^[【「『\"'“]+|[】」』\"'”。，,;；]+$"));
    QStringList out;
    for (auto it = re.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        QString pw = (m.captured(1).isEmpty() ? m.captured(2) : m.captured(1)).remove(trim);
        if (!pw.isEmpty() && !out.contains(pw))
            out << pw;
    }
    return out;
}

QStringList passwordHints(const QString &dir)
{
    QStringList out;
    const QDir d(dir);
    const QStringList txts = d.entryList({QStringLiteral("*.txt"), QStringLiteral("*.TXT")}, QDir::Files, QDir::Name);
    for (const QString &t : txts)
        for (const QString &pw : passwordHintsIn(readText(d.filePath(t))))
            if (!out.contains(pw))
                out << pw;
    return out;
}

QString stripScannerSuffix(const QString &path)
{
    for (const char *suffix : {"删除", "刪除", "删", "刪"}) {
        const QString s = QString::fromUtf8(suffix);
        if (path.endsWith(s) && !QFileInfo::exists(path.chopped(s.size())) && QFile::rename(path, path.chopped(s.size())))
            return path.chopped(s.size());
    }
    return path;
}

QString archiveStem(const QString &path)
{
    static const QRegularExpression strip(
        QStringLiteral("(\\.part\\d+)?(\\.(7z|zip|rar|tar|tgz|txz|gz|xz|bz2|zst|cbz|cbr|\\d{3}|z\\d{2}|r\\d{2}|mp4|mkv|mov|avi|webm|flv|"
                       "jpg|jpeg|png|gif|webp|txt|bin|dat))+$"),
        QRegularExpression::CaseInsensitiveOption);
    QString n = QFileInfo(path).fileName();
    n.remove(strip);
    n = n.trimmed();
    return n.isEmpty() ? QStringLiteral("extracted") : n;
}

} // namespace hxidm::unpack
