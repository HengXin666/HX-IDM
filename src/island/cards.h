// Island cards built from task snapshots. Pure functions: no bus, no timers, so the provider and tests share them.
//   QJsonArray cards = buildCards(tm.tasks());   // [] when idle
#pragma once

#include <hxidm/types.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

namespace hxidm::island {

inline constexpr auto kCardActive = "active";
inline constexpr auto kCardFailed = "failed";
inline constexpr auto kCardSelect = "select";

// States that count as "transferring" for the active card.
bool isTransferring(TaskState s);

// Cards in display order (select, failed, active); no updatedAt, so two builds compare equal when nothing changed.
// Selecting tasks in quietSelecting get no select card yet: the app may still answer them itself.
QJsonArray buildCards(const QList<TaskSnapshot> &tasks, const QSet<TaskId> &quietSelecting = {});

// Files were already picked when the task was added (spec.options.wantedFiles, read by core::presetWanted).
bool preselected(const TaskSnapshot &task);

// "5 秒", "3 分钟", "1 小时 20 分"
QString formatEta(qint64 seconds);

// The one-shot card pushed when a task completes.
QJsonObject completionCard(const TaskSnapshot &task, int ttlMs);

// Where a finished task's payload is: the single file, or the task folder / named file in saveDir.
QString outputPath(const TaskSnapshot &task);

QString formatSpeed(qint64 bytesPerSec);
QString formatBytes(qint64 bytes);

} // namespace hxidm::island
