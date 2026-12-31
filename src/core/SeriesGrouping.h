// Series title + episode from a file or task name, for folding episodes in the list (FluxDown "Series title").
// Recognised: Show.S01E100, 剧名第05话, "Show - 05" (extensionless, video, subtitle or .nfo only),
// suffixes v2 / END / [1080p], leading [Group] tags, subtitles like "Show - 05.mkv.pt_BR.forced.srt".
#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace hxidm::core {

struct SeriesInfo {
    QString title;      // as written, separators normalized
    QString key;        // case-folded title: "Show" and "show" group together
    int season = -1;    // -1 when the name has none
    int episode = -1;
};

struct SeriesGroup {
    QString title;      // title of the first member
    QString key;
    QList<int> members; // indices into the input, ordered by season, episode, then input order
};

std::optional<SeriesInfo> parseSeriesName(const QString &name);
// Groups recognised names by key, in order of first appearance; unrecognised names are left out.
QList<SeriesGroup> groupSeries(const QStringList &names);

} // namespace hxidm::core
