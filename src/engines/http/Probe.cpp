#include "Probe.h"

#include <QUrl>
#include <thread>

namespace hxidm::http {

namespace {

struct Capture {
    QList<QPair<QByteArray, QByteArray>> headers;   // of the last response only
    qint64 body = 0;

    QByteArray header(const char *name) const
    {
        for (const auto &[k, v] : headers)
            if (k.compare(name, Qt::CaseInsensitive) == 0)
                return v;
        return {};
    }
};

ProbeResult probeOnce(const QString &url, const JobOptions &opts, const std::atomic<bool> &stop)
{
    const QByteArray u = url.toUtf8();
    const bool http = isHttpUrl(u);
    Capture cap;
    cx::Easy easy;
    applyCommon(easy, u, opts, buildHeaders(opts, {}));
    easy.onProgress([&stop](const cx::Progress &) { return !stop.load(); })
        .onHeader([&cap](std::string_view raw) {
            const QByteArray line = QByteArray(raw.data(), qsizetype(raw.size())).trimmed();
            if (line.startsWith("HTTP/"))
                cap.headers.clear();
            const auto colon = line.indexOf(':');
            if (colon > 0)
                cap.headers.append({line.left(colon).trimmed(), line.mid(colon + 1).trimmed()});
            return cx::Flow::Continue;
        })
        .onWrite([&cap](std::span<const std::byte> body) {
            cap.body += qint64(body.size());
            // a 200 for a range request: stop, the probe has what it needs
            return cap.body > 1 ? cx::Flow::Abort : cx::Flow::Continue;
        });
    if (http) {
        easy.range("0-0").failOnError(false);   // 416 carries the size of an empty file
    } else {
        easy.noBody().fileTime();
    }
    const cx::Result<void> rc = easy.perform();
    if (stop.load())
        return TaskError{TaskError::Kind::Cancelled, QStringLiteral("stopped"), false};
    if (!rc && rc.error().code != CURLE_WRITE_ERROR)
        return makeError(rc.error(), 0);

    RemoteInfo info;
    const std::string_view eff = easy.effectiveUrl().value_or(std::string_view());
    info.url = eff.empty() ? QString::fromUtf8(u) : QString::fromUtf8(eff.data(), qsizetype(eff.size()));
    if (!http) {
        const qint64 len = easy.contentLength().value_or(-1);
        const long ftime = easy.remoteFileTime().value_or(-1);
        info.total = len;
        info.ranges = len > 0;
        if (ftime >= 0)
            info.lastModified = QByteArray::number(qint64(ftime));
        info.fileName = fileNameFromUrl(QUrl(info.url));
        return info;
    }
    const long status = easy.responseCode().value_or(0);
    const auto range = parseContentRange(cap.header("Content-Range"));
    if (status == 206 && range) {
        info.total = range->total;
        info.ranges = range->total >= 0;
    } else if (status == 416 && range && range->total == 0) {
        info.total = 0;
    } else if (status == 200) {
        bool ok = false;
        const qint64 len = cap.header("Content-Length").toLongLong(&ok);
        info.total = ok ? len : -1;
    } else {
        return makeError(CURLE_HTTP_RETURNED_ERROR, status, {});
    }
    info.etag = cap.header("ETag");
    if (info.etag.startsWith("W/"))
        info.etag.clear();   // weak validators cannot guard byte ranges
    info.lastModified = cap.header("Last-Modified");
    info.fileName = fileNameFromContentDisposition(cap.header("Content-Disposition"));
    if (info.fileName.isEmpty())
        info.fileName = fileNameFromUrl(QUrl(info.url));
    return info;
}

} // namespace

ProbeResult probe(const QString &url, const JobOptions &opts, const std::atomic<bool> &stop)
{
    for (int attempt = 0;; ++attempt) {
        ProbeResult r = probeOnce(url, opts, stop);
        const auto *err = std::get_if<TaskError>(&r);
        if (!err || !err->retryable || attempt >= opts.maxRetries)
            return r;
        for (int waited = 0; waited < (500 << std::min(attempt, 5)) && !stop.load(); waited += 50)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

} // namespace hxidm::http
