// Pure helpers that turn a TaskSnapshot into what the UI shows: state keys, categories, series titles,
// the cell bar parts, magnet trackers and TXT export lines. No QObject, easy to test.
#pragma once

#include <hxidm/services.h>

#include <QVariantList>

namespace hxidm::app {

QString stateKey(TaskState s);                 // "downloading", "paused", ... (stable, used by QML)
bool isActive(TaskState s);                    // counts as 下载中 (not Selecting: that waits on the user)
bool isTransferring(TaskState s);              // bytes may be moving: Downloading / Seeding
QString stateLabel(const TaskSnapshot &t);     // 下载中, 等待选择文件, 出错: <原因>, ... (what the badge says)
QString stateText(TaskState s);                // 排队中, 下载中, 已完成, ... (log lines; no reason, no 连接中)
// Why a Queued task is not running, from its queue's real config and how many of that queue's tasks hold a slot
// (Resolving / Downloading / Verifying), e.g. 等待计划 02:00 开始, 等待空位（3/3）. Empty for other states.
// A queue with a start cron and a free slot is closed (the scheduler fills free slots of an open queue at once).
QString waitReasonOf(const TaskSnapshot &t, const QList<QueueConfig> &queues, int slotsTaken, const QDateTime &now);
bool holdsQueueSlot(TaskState s);              // Resolving / Downloading / Verifying (core's holdsSlot)
// "HH:MM" of the next fire of a daily cron ("M H * * *", day fields allowed), prefixed 明天 when not today;
// empty when minute / hour are not plain numbers.
QString cronNextText(const QString &cron, const QDateTime &now);
QString sourceHostOf(const QString &source);   // releases.ubuntu.com (no www.); empty for magnet / local files
QString displayNameOf(const TaskSnapshot &t);  // core's name; for a multi-file share named by its code, the files'
int fileCountOf(const TaskSnapshot &t);        // files of a multi-file task (engine "multi": all), 0 for one file
bool totalExactOf(const TaskSnapshot &t);      // false while the size is an estimate (HLS/DASH, unknown file sizes)
// What "open" opens: a finished single file, else the task's folder (a multi-file share's own top folder).
QString openTargetOf(const TaskSnapshot &t);
// Per-file layout of a multi-file task's segments, as core lays them out: wanted files end to end in index
// order, stopping at the first wanted file of unknown size. Row in t.files for a byte offset, -1 if none;
// *base gets that file's first offset.
int fileRowAtOffset(const TaskSnapshot &t, qint64 offset, qint64 *base = nullptr);
qint64 totalOf(const TaskSnapshot &t);         // progress.total, else the sum of the ticked files (-1 if one is of unknown
                                               // size); all files only when none is ticked; -1 when unknown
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
