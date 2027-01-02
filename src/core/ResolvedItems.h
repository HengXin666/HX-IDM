// Names, sizes and save paths for resolver results (a share with one or many files).
#pragma once

#include <hxidm/plugin.h>
#include <hxidm/types.h>

#include <optional>

namespace hxidm::core {

// Safe relative path parts of an item title like "folder/sub/a.mp3"; drops empty, "." and "..". Parts are safe
// on Windows too: no trailing dots or spaces, reserved device names (CON, NUL, COM1, ...) get a "_" prefix.
QStringList itemPathParts(const QString &title);
// Name for a task holding several items: their common top folder, else "<first file> 等 N 个文件".
QString multiItemName(const QList<ResolvedItem> &items);
// Sum of item sizes, -1 when any is unknown.
qint64 multiItemTotal(const QList<ResolvedItem> &items);
// Resolver metadata a task keeps in its options (BRIEF #32): ResolvedItem.extra "unpack.password" (\n separated),
// "share.code", "group.name" become top-level TaskSpec.options keys, read by hooks (unpack) and share engines.
// Fills only what the spec does not set yet; passwords are merged (the spec's first).
void liftItemMeta(TaskSpec &spec, const ResolvedItem &item);
// The same for a task holding several items: group.name when every item that has one agrees, every password of
// every item; share.code stays per item.
void liftGroupMeta(TaskSpec &spec, const QList<ResolvedItem> &items);
// A task of its own for an item that is a page or share to resolve again (see TaskManagerImpl::needsOwnTask):
// the task's save dir, queue and options (no pick), the item's url, headers and metadata; hops counts re-resolves.
TaskSpec handoffSpec(const TaskSpec &task, const ResolvedItem &item);
// How many times a task's source was handed on to another resolve (options.resolveHops)
int resolveHops(const TaskSpec &spec);
constexpr int kMaxResolveHops = 3;
// Spec of one item of a multi-item task: the item's url and headers on the task's settings
TaskSpec itemSpec(const TaskSpec &task, const ResolvedItem &item);
// 0..255 coverage per cell of [0, total) by the done part of each segment; empty when total is unknown
ProgressMap coverageMap(const QList<Segment> &segments, qint64 total, int maxCells = 100);
// Indices the caller asked for up front (spec.options.wantedFiles); nullopt = all
std::optional<QList<qint32>> presetWanted(const TaskSpec &spec);
// False only when the caller asked to pick files itself (spec.options.autoSelect = false)
bool autoSelects(const TaskSpec &spec);
// Saves an item under saveDir/<its folders>/<its file name>; keeps a file name the user gave.
void placeItem(TaskSpec &spec, const ResolvedItem &item);

// One file of a multi-item task, placed and named.
struct ItemPlan {
    TaskSpec spec;   // its own saveDir and a file name no other item of the task shares
    QString path;    // relative to the task's save dir, for the files list
    qint64 size = -1;
};
// Plans every item: a title without an extension takes the url's file name when that has one, else the title;
// names that clash in one folder (case-insensitive, for Windows and macOS) get " (2)", " (3)", ...
QList<ItemPlan> planItems(const TaskSpec &task, const QList<ResolvedItem> &items);

} // namespace hxidm::core
