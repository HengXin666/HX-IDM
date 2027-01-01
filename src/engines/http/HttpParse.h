// Parsing of external HTTP data at the boundary: Content-Range, Content-Disposition (RFC 6266 / RFC 5987),
// file names from urls, and the job options from TaskSpec.
#pragma once

#include <hxidm/types.h>

#include <QByteArray>
#include <QString>
#include <optional>

namespace hxidm::http {

struct ContentRange {
    qint64 first = -1;   // -1 for "bytes */N"
    qint64 last = -1;
    qint64 total = -1;   // -1 for "/*"
};

std::optional<ContentRange> parseContentRange(const QByteArray &value);
QString fileNameFromContentDisposition(const QByteArray &value);   // empty if none
QString fileNameFromUrl(const QUrl &url);                         // empty if none
QString sanitizeFileName(const QString &name);                    // no separators, never empty

struct JobOptions {
    int maxConnections = 16;
    int maxRetries = 5;
    int stallSeconds = 15;   // a connection that moves no byte this long is dropped and its range retried
    QByteArray sha256;   // lower-case hex, empty = no check
    QByteArray md5;
    QString proxy;
    QString caFile;      // extra CA bundle (PEM) for https, e.g. a NAS with its own CA
    QString userAgent = QStringLiteral("HX-IDM/0.1");
    QList<QByteArray> headers;   // "Name: value", excluding User-Agent
};

JobOptions parseOptions(const TaskSpec &spec);

constexpr int kMaxConnections = 32;

} // namespace hxidm::http
