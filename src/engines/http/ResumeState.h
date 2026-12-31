// The opaque resume blob of an http Job: identity of the remote file + the segment table.
#pragma once

#include "SegmentTable.h"

#include <QByteArray>
#include <QString>
#include <optional>

namespace hxidm::http {

struct RemoteInfo {
    QString url;            // effective url after redirects
    qint64 total = -1;
    bool ranges = false;
    QByteArray etag;
    QByteArray lastModified;
    QString fileName;       // from Content-Disposition or the url, sanitized later

    // Same bytes? Size must match; validators are compared when both sides have them.
    bool sameAs(const RemoteInfo &o) const;
};

struct ResumeState {
    RemoteInfo remote;
    QString fileName;       // final name decided on the first run
    Table rows;             // Active rows are stored as Pending
};

QByteArray serialize(const ResumeState &s);
std::optional<ResumeState> deserialize(const QByteArray &blob);

} // namespace hxidm::http
