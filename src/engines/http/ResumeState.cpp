#include "ResumeState.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace hxidm::http {

bool RemoteInfo::sameAs(const RemoteInfo &o) const
{
    if (total != o.total)
        return false;
    if (!etag.isEmpty() && !o.etag.isEmpty())
        return etag == o.etag;
    if (!lastModified.isEmpty() && !o.lastModified.isEmpty())
        return lastModified == o.lastModified;
    return true;
}

QByteArray serialize(const ResumeState &s)
{
    QJsonArray segs;
    for (const Row &r : s.rows)
        segs.append(QJsonArray{double(r.seg.begin), double(r.seg.end), double(r.seg.done)});
    const QJsonObject o{
        {QStringLiteral("v"), 1},
        {QStringLiteral("url"), s.remote.url},
        {QStringLiteral("total"), double(s.remote.total)},
        {QStringLiteral("ranges"), s.remote.ranges},
        {QStringLiteral("etag"), QString::fromLatin1(s.remote.etag)},
        {QStringLiteral("lastModified"), QString::fromLatin1(s.remote.lastModified)},
        {QStringLiteral("remoteName"), s.remote.fileName},
        {QStringLiteral("fileName"), s.fileName},
        {QStringLiteral("segments"), segs},
    };
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

std::optional<ResumeState> deserialize(const QByteArray &blob)
{
    const auto doc = QJsonDocument::fromJson(blob);
    const QJsonObject o = doc.object();
    if (!doc.isObject() || o.value(QStringLiteral("v")).toInt() != 1)
        return std::nullopt;
    ResumeState s;
    s.remote.url = o.value(QStringLiteral("url")).toString();
    s.remote.total = qint64(o.value(QStringLiteral("total")).toDouble(-1));
    s.remote.ranges = o.value(QStringLiteral("ranges")).toBool();
    s.remote.etag = o.value(QStringLiteral("etag")).toString().toLatin1();
    s.remote.lastModified = o.value(QStringLiteral("lastModified")).toString().toLatin1();
    s.remote.fileName = o.value(QStringLiteral("remoteName")).toString();
    s.fileName = o.value(QStringLiteral("fileName")).toString();
    for (const auto &v : o.value(QStringLiteral("segments")).toArray()) {
        const QJsonArray a = v.toArray();
        if (a.size() != 3)
            return std::nullopt;
        Row r;
        r.seg.begin = qint64(a[0].toDouble());
        r.seg.end = qint64(a[1].toDouble());
        r.seg.done = qint64(a[2].toDouble());
        const qint64 len = r.seg.end < 0 ? -1 : r.seg.end - r.seg.begin;
        if (r.seg.done < 0 || (len >= 0 && r.seg.done > len))
            return std::nullopt;
        r.seg.state = (len >= 0 && r.seg.done == len) ? SegmentState::Done : SegmentState::Pending;
        s.rows.push_back(r);
    }
    if (s.rows.empty() || s.fileName.isEmpty())
        return std::nullopt;
    return s;
}

} // namespace hxidm::http
