// Static MPEG-DASH MPD to a Plan (ISO/IEC 23009-1 subset). Supported: one Period, best video and best audio
// Representation, SegmentTemplate ($Number$/$Time$ with SegmentTimeline or @duration), SegmentList,
// SegmentBase/BaseURL single file, nested BaseURL. Not supported: dynamic (live) MPDs, multi-period,
// ContentProtection (DRM), subtitles, xlink.
#pragma once

#include "MediaPlan.h"

namespace hxidm::media::dash {

struct Parsed {
    Plan plan;            // tracks: video first, then audio
    QString error;
};

Parsed parse(const QByteArray &xml, const QUrl &mpdUrl, const QString &baseName);
double parseIsoDuration(const QString &text);   // "PT1H2M3.5S" -> seconds, -1 on error
QString expandTemplate(QString tmpl, const QString &repId, qint64 bandwidth, qint64 number, qint64 time);

} // namespace hxidm::media::dash
