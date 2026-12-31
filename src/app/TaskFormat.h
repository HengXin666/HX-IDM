// Pure helpers that turn a TaskSnapshot into what the UI shows: state keys, categories, series titles,
// the cell bar parts, magnet trackers and TXT export lines. No QObject, easy to test.
#pragma once

#include <hxidm/types.h>

#include <QVariantList>

namespace hxidm::app {

QString stateKey(TaskState s);                 // "downloading", "paused", ... (stable, used by QML)
bool isActive(TaskState s);                    // counts as 下载中
QString categoryOf(const TaskSnapshot &t);     // video | audio | document | archive | program | torrent | other
QString seriesKey(const QString &name);        // "Frieren" for Frieren.S01E27.mkv; empty when not a series
qint64 etaSeconds(const TaskProgress &p);      // -1 when unknown
QVariantList levelsOf(const ProgressMap &m);   // ints 0..255
// Run-length parts for a SegmentBar: [{ label, value, tone }], at most maxCells cells sampled from the map.
QVariantList mapParts(const ProgressMap &m, int maxCells = 160);
QStringList trackersOf(const QString &source); // magnet tr= params
QString nameFromSource(const QString &source); // last path part, magnet dn=, or the source itself
QString exportLine(const TaskSnapshot &t);     // name \t url \t size, with \t \n \\ escaped

} // namespace hxidm::app
