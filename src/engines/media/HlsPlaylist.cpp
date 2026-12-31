#include "HlsPlaylist.h"

#include <QRegularExpression>

namespace hxidm::media::hls {

namespace {

std::optional<ByteRange> parseByteRange(QStringView v, qint64 nextOffset)
{
    const auto parts = v.split(u'@');
    bool ok = false;
    ByteRange r;
    r.length = parts.at(0).toLongLong(&ok);
    if (!ok)
        return std::nullopt;
    r.offset = parts.size() > 1 ? parts.at(1).toLongLong(&ok) : nextOffset;
    if (!ok)
        return std::nullopt;
    return r;
}

Key parseKey(const QHash<QString, QString> &a, const QUrl &base)
{
    Key k;
    const QString method = a.value(QStringLiteral("METHOD"));
    if (method == u"NONE")
        return k;
    k.method = method == u"AES-128" ? KeyMethod::Aes128
             : method.startsWith(u"SAMPLE-AES") ? KeyMethod::SampleAes : KeyMethod::Unknown;
    k.uri = base.resolved(QUrl(a.value(QStringLiteral("URI"))));
    QString iv = a.value(QStringLiteral("IV"));
    if (iv.startsWith(u"0x", Qt::CaseInsensitive))
        iv = iv.mid(2);
    if (!iv.isEmpty())
        k.iv = QByteArray::fromHex(iv.rightJustified(32, u'0').toLatin1());
    return k;
}

QStringView tagValue(QStringView line)
{
    const qsizetype colon = line.indexOf(u':');
    return colon < 0 ? QStringView() : line.mid(colon + 1);
}

} // namespace

int Variant::height() const
{
    const qsizetype x = resolution.indexOf(u'x');
    return x < 0 ? 0 : resolution.mid(x + 1).toInt();
}

QString Variant::label() const
{
    const QString rate = QStringLiteral("%1 kbps").arg(bandwidth / 1000);
    return resolution.isEmpty() ? rate : resolution + QStringLiteral(" · ") + rate;
}

QHash<QString, QString> parseAttributes(QStringView list)
{
    QHash<QString, QString> out;
    qsizetype i = 0;
    while (i < list.size()) {
        const qsizetype eq = list.indexOf(u'=', i);
        if (eq < 0)
            break;
        const QString name = list.mid(i, eq - i).trimmed().toString();
        qsizetype j = eq + 1;
        QString value;
        if (j < list.size() && list.at(j) == u'"') {
            const qsizetype close = list.indexOf(u'"', j + 1);
            const qsizetype end = close < 0 ? list.size() : close;
            value = list.mid(j + 1, end - j - 1).toString();
            j = end + 1;
        } else {
            const qsizetype comma = list.indexOf(u',', j);
            const qsizetype end = comma < 0 ? list.size() : comma;
            value = list.mid(j, end - j).trimmed().toString();
            j = end;
        }
        out.insert(name, value);
        const qsizetype comma = list.indexOf(u',', j);
        i = comma < 0 ? list.size() : comma + 1;
    }
    return out;
}

Playlist parse(const QByteArray &text, const QUrl &base)
{
    Playlist p;
    const QStringList lines = QString::fromUtf8(text).split(QRegularExpression(QStringLiteral("\r?\n")));
    if (lines.isEmpty() || !lines.first().trimmed().startsWith(u"#EXTM3U")) {
        p.error = QStringLiteral("not an M3U8 playlist (missing #EXTM3U)");
        return p;
    }

    Key key;
    std::optional<Variant> pendingVariant;
    std::optional<ByteRange> pendingRange;
    double pendingDuration = 0;
    bool pendingDiscontinuity = false;
    qint64 nextRangeOffset = 0;
    bool sawSegmentTag = false;

    for (const QString &raw : lines) {
        const QStringView line = QStringView(raw).trimmed();
        if (line.isEmpty())
            continue;
        if (line.startsWith(u"#EXT-X-STREAM-INF:")) {
            const auto a = parseAttributes(tagValue(line));
            Variant v;
            v.bandwidth = a.value(QStringLiteral("BANDWIDTH")).toLongLong();
            v.resolution = a.value(QStringLiteral("RESOLUTION"));
            v.codecs = a.value(QStringLiteral("CODECS"));
            pendingVariant = v;
            p.isMaster = true;
        } else if (line.startsWith(u"#EXT-X-MEDIA-SEQUENCE:")) {
            p.media.mediaSequence = tagValue(line).toLongLong();
        } else if (line.startsWith(u"#EXTINF:")) {
            pendingDuration = tagValue(line).split(u',').at(0).toDouble();
            sawSegmentTag = true;
        } else if (line.startsWith(u"#EXT-X-BYTERANGE:")) {
            pendingRange = parseByteRange(tagValue(line), nextRangeOffset);
        } else if (line.startsWith(u"#EXT-X-KEY:")) {
            key = parseKey(parseAttributes(tagValue(line)), base);
        } else if (line.startsWith(u"#EXT-X-MAP:")) {
            const auto a = parseAttributes(tagValue(line));
            Segment m;
            m.url = base.resolved(QUrl(a.value(QStringLiteral("URI"))));
            if (a.contains(QStringLiteral("BYTERANGE")))
                m.range = parseByteRange(a.value(QStringLiteral("BYTERANGE")), 0);
            m.key = key;
            p.media.map = m;
        } else if (line.startsWith(u"#EXT-X-DISCONTINUITY") && !line.startsWith(u"#EXT-X-DISCONTINUITY-")) {
            pendingDiscontinuity = true;
        } else if (line.startsWith(u"#EXT-X-ENDLIST")) {
            p.media.endList = true;
        } else if (line.startsWith(u'#')) {
            continue;
        } else if (pendingVariant) {
            pendingVariant->url = base.resolved(QUrl(line.toString()));
            p.variants.append(*pendingVariant);
            pendingVariant.reset();
        } else {
            Segment s;
            s.url = base.resolved(QUrl(line.toString()));
            s.duration = pendingDuration;
            s.range = pendingRange;
            s.key = key;
            s.sequence = p.media.mediaSequence + p.media.segments.size();
            s.discontinuity = pendingDiscontinuity;
            if (s.range && s.range->length >= 0)
                nextRangeOffset = s.range->offset + s.range->length;
            p.media.segments.append(s);
            pendingRange.reset();
            pendingDuration = 0;
            pendingDiscontinuity = false;
        }
    }

    if (p.isMaster && p.variants.isEmpty())
        p.error = QStringLiteral("master playlist lists no variants");
    else if (!p.isMaster && p.media.segments.isEmpty() && !sawSegmentTag && p.media.endList)
        p.error = QStringLiteral("media playlist has no segments");
    return p;
}

} // namespace hxidm::media::hls
