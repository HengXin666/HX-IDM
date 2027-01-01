// 命名并解压: rename the share folder to a project name, then unpack every downloaded archive with quark-unpack.py
// (MP4/ZIP with an embedded 7z, 7z volumes, nested layers, CRC32 check) into <stem>_out next to it. Archives found
// inside an output are unpacked too (3 levels), using a "解压密码: …" hint from a .txt next to them.
// The script is the user's own when Settings::unpackScript exists, else the bundled port (quark-unpack.py beside
// the plugin). Runs python3 as a child process; answers on the caller's thread.
#pragma once

#include "quarkcommon.h"

#include <hxidm/engine.h>

#include <functional>

namespace hxidm::quark {

struct UnpackRequest {
    QString folder;          // the share folder now
    QString newName;         // empty = keep the folder name
    QString password;        // empty = none
    QStringList relFiles;    // downloaded files, relative to folder
    QString script;          // resolved quark-unpack.py
};

struct UnpackOutcome {
    TaskActionResult result;
    QString folder;          // the folder after the rename
    QStringList outputs;     // output dirs, relative to folder
};

void runUnpack(UnpackRequest request, QObject *context, std::function<void(UnpackOutcome)> done);

QString resolveUnpackScript(const QString &configured);   // "" when neither the configured nor the bundled one exists
QString unpackErrorText(const QString &output);            // one readable line out of the script's output

} // namespace hxidm::quark
