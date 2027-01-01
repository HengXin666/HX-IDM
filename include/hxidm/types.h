// Core data shapes shared by every module. Contract: docs/ARCHITECTURE.md §2.
// Usage: #include <hxidm/types.h>; pass Task* by TaskId, never by pointer across modules.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QUrl>
#include <QVariantMap>
#include <compare>
#include <optional>
#include <cstdint>

namespace hxidm {

// Branded id: a plain integer cannot be passed where a task id is expected.
struct TaskId {
    std::uint64_t value = 0;
    constexpr bool valid() const noexcept { return value != 0; }
    constexpr auto operator<=>(const TaskId &) const = default;
};
inline size_t qHash(TaskId id, size_t seed = 0) noexcept { return ::qHash(id.value, seed); }

// One state machine for every protocol. Allowed transitions live in core/TaskStateMachine.
enum class TaskState : std::uint8_t {
    Queued,       // waiting for a queue slot
    Resolving,    // resolver plugins / metadata fetch (HEAD, magnet metadata, HLS playlist)
    Selecting,    // waiting for the user to pick files / variant; only with options.autoSelect = false (or no default)
    Downloading,
    Paused,
    Seeding,      // BitTorrent only, payload complete
    Verifying,    // checksum / piece check
    Completed,
    Failed,
};

enum class SegmentState : std::uint8_t { Pending, Active, Slow, Done, Failed };

// A byte range of one file, owned by one worker at a time. end is exclusive; end == -1 means unknown length.
struct Segment {
    qint64 begin = 0;
    qint64 end = -1;
    qint64 done = 0;          // bytes written from begin
    qint32 worker = -1;       // -1 = unassigned
    SegmentState state = SegmentState::Pending;
    qint64 speed = 0;         // bytes/s, last window
};

// Pieces of a torrent or segments of HLS map to the same visualization: a bitmap of N cells.
struct ProgressMap {
    qint32 cells = 0;         // number of cells to draw
    QByteArray levels;        // one byte per cell, 0..255 completion
};

struct FileEntry {            // BitTorrent files, HLS variants, resolver results
    qint32 index = 0;
    QString path;             // relative path inside the task
    qint64 size = -1;
    qint64 done = 0;
    bool wanted = true;
    qint32 priority = 4;      // 0 skip .. 7 top (libtorrent scale)
};

// What the user asked for. Parsed at the boundary (core/SourceParser); engines trust it.
struct TaskSpec {
    QString source;           // url, magnet:, file path of a .torrent, ed2k:// ...
    QString saveDir;
    QString fileName;         // empty = engine decides
    QString queue = QStringLiteral("default");
    QString engine;           // empty = Registry picks by score
    QHash<QString, QString> headers;   // cookies, referer, UA from browser / resolver
    QStringList mirrors;      // extra sources for the same bytes (accelerators, web seeds)
    QVariantMap options;      // engine-specific: maxConnections, sha256, webSeeds, ...
};

struct TaskProgress {
    qint64 total = -1;
    qint64 done = 0;
    qint64 downSpeed = 0;
    qint64 upSpeed = 0;
    qint32 connections = 0;   // HTTP workers or BT peers
    qint32 seeds = 0;
    QList<Segment> segments;  // HTTP only
    ProgressMap map;          // all protocols, for the segment/piece bar
    QString stage;            // composite jobs: the step running now ("转存", "取直链", "下载 2/5"); empty otherwise
};

struct TaskError {
    enum class Kind : std::uint8_t { None, Network, Http, Disk, Checksum, Protocol, Cancelled, Plugin };
    Kind kind = Kind::None;
    QString message;
    bool retryable = false;
};

// Snapshot the UI and API read. Owned and published by core::TaskManager only.
struct TaskSnapshot {
    TaskId id;
    TaskSpec spec;
    TaskState state = TaskState::Queued;
    QString displayName;
    QString engine;
    TaskProgress progress;
    QList<FileEntry> files;
    TaskError error;
    QDateTime createdAt;
    QDateTime finishedAt;
};

// Named stateName, not toString: Qt Test would pick up toString(TaskState) and break QCOMPARE.
inline QString stateName(TaskState s)
{
    switch (s) {
    case TaskState::Queued: return QStringLiteral("queued");
    case TaskState::Resolving: return QStringLiteral("resolving");
    case TaskState::Selecting: return QStringLiteral("selecting");
    case TaskState::Downloading: return QStringLiteral("downloading");
    case TaskState::Paused: return QStringLiteral("paused");
    case TaskState::Seeding: return QStringLiteral("seeding");
    case TaskState::Verifying: return QStringLiteral("verifying");
    case TaskState::Completed: return QStringLiteral("completed");
    case TaskState::Failed: return QStringLiteral("failed");
    }
    return {};
}

} // namespace hxidm

Q_DECLARE_METATYPE(hxidm::TaskId)
Q_DECLARE_METATYPE(hxidm::TaskSnapshot)
