// The per-task ledger: what this task saved into the drive (save_as_top_fids), the files under them and how far each
// got; or, on the no-save path, the share's own files and how far each got. It is the only list cleanup ever deletes from, so a drive item the task did not save is never touched.
// Stored as JSON in Settings::ledgerDir() (<task id>-<hash of the share link>.json), rewritten atomically on every
// change; the job, the 清理网盘残留 action and a removed task's cleanup all read the same file.
#pragma once

#include "quarkcommon.h"

#include <QList>

namespace hxidm::quark {

struct LedgerRoot {
    QString fid;
    QString name;
    bool dir = false;
    bool expanded = false;   // its files are in Ledger::files
    bool deleted = false;
};

enum class FileStatus : std::uint8_t { Pending, Done, Failed };

struct LedgerFile {
    QString fid;             // drive fid; a share fid on the direct path
    QString rootFid;         // saved root; the top-level share fid on the direct path
    QString relPath;         // inside the share folder, segments already safe
    qint64 size = 0;
    FileStatus status = FileStatus::Pending;
    QString error;
    QString token;           // share_fid_token (direct path only)
};

enum class Mode : std::uint8_t { Unset, Direct, Save };

struct Ledger {
    QString path;            // where it lives; empty = not stored
    QString source;
    QString passcode;        // set by the 输入提取码 action; wins over the link's own
    QString title;
    QString folder;          // absolute local folder named after the share, chosen once
    bool saved = false;      // the save step finished (roots holds every saved fid)
    Mode mode = Mode::Unset; // Direct: files are the share's own, fetched without saving; Save: the save flow
    QStringList directDone;  // relPaths the direct path finished before falling back to Save: not fetched again
    QStringList saveTops;    // top-level share fids the fallback saves (only those with files still missing)
    ErrorKind lastError = ErrorKind::None;
    QString lastMessage;
    QList<LedgerRoot> roots;
    QList<LedgerFile> files;

    static QString pathFor(const QString &dir, quint64 taskId, const QString &source);
    static Ledger load(const QString &path);   // empty ledger (path set) when missing or unreadable
    bool store() const;

    QStringList leftoverFids() const;          // saved, not yet deleted
    bool rootComplete(const QString &rootFid) const;   // expanded and every file under it done
    qint64 totalSize() const;
    qint64 doneSize() const;
};

} // namespace hxidm::quark
