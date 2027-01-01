// PickRequest: one file / folder pick as the app asks for it, independent of who draws the dialog
// (xdg-desktop-portal, hx-pick, or Qt's own dialog). An empty result list means the user cancelled.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace hxidm::app {

struct PickFilter {
    QString name;          // "种子文件"
    QStringList patterns;  // globs: "*.torrent"
};

struct PickRequest {
    enum class Kind { OpenFile, OpenFiles, Folder, SaveFile };
    Kind kind = Kind::OpenFile;
    QString title;
    QString folder;        // where the dialog starts
    QString name;          // SaveFile: the suggested file name
    QList<PickFilter> filters;
    QString acceptLabel;
};

enum class PickBackend { Portal, HxPick, QtDialog };

// Who answers, as tried in order: the backend says picked (paths, possibly empty = cancelled) or unavailable.
enum class PickOutcome { Picked, Unavailable };
using PickDone = std::function<void(PickOutcome outcome, const QStringList &paths)>;

} // namespace hxidm::app
