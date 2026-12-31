#include "Probe.h"

#include <QUrl>
#include <thread>

namespace hxidm::http {

namespace {

struct Capture {
    QList<QPair<QByteArray, QByteArray>> headers;   // of the last response only
    qint64 body = 0;
    const std::atomic<bool> *stop = nullptr;

    QByteArray header(const char *name) const
    {
        for (const auto &[k, v] : headers)
            if (k.compare(name, Qt::CaseInsensitive) == 0)
                return v;
        return {};
    }
};

size_t onHeader(char *data, size_t size, size_t n, void *user)
{
    auto *c = static_cast<Capture *>(user);
    const QByteArray line = QByteArray(data, qsizetype(size * n)).trimmed();
    if (line.startsWith("HTTP/"))
        c->headers.clear();
    const auto colon = line.indexOf(':');
    if (colon > 0)
        c->headers.append({line.left(colon).trimmed(), line.mid(colon + 1).trimmed()});
    return size * n;
}

size_t onBody(char *, size_t size, size_t n, void *user)
{
    auto *c = static_cast<Capture *>(user);
    c->body += qint64(size * n);
    return c->body > 1 ? 0 : size * n;   // a 200 for a range request: stop, the probe has what it needs
}

int onProgress(void *user, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return static_cast<Capture *>(user)->stop->load() ? 1 : 0;
}

ProbeResult probeOnce(const QString &url, const JobOptions &opts, const std::atomic<bool> &stop)
{
    const QByteArray u = url.toUtf8();
    const bool http = isHttpUrl(u);
    Capture cap;
    cap.stop = &stop;
    Easy easy(curl_easy_init());
    Slist headers = buildHeaders(opts, {});
    applyCommon(easy.get(), u, opts, headers.get());
    char err[CURL_ERROR_SIZE] = {};
    curl_easy_setopt(easy.get(), CURLOPT_ERRORBUFFER, err);
    curl_easy_setopt(easy.get(), CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(easy.get(), CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(easy.get(), CURLOPT_XFERINFODATA, &cap);
    curl_easy_setopt(easy.get(), CURLOPT_HEADERFUNCTION, onHeader);
    curl_easy_setopt(easy.get(), CURLOPT_HEADERDATA, &cap);
    curl_easy_setopt(easy.get(), CURLOPT_WRITEFUNCTION, onBody);
    curl_easy_setopt(easy.get(), CURLOPT_WRITEDATA, &cap);
    if (http) {
        curl_easy_setopt(easy.get(), CURLOPT_RANGE, "0-0");
        curl_easy_setopt(easy.get(), CURLOPT_FAILONERROR, 0L);   // 416 carries the size of an empty file
    } else {
        curl_easy_setopt(easy.get(), CURLOPT_NOBODY, 1L);
        curl_easy_setopt(easy.get(), CURLOPT_FILETIME, 1L);
    }
    const CURLcode rc = curl_easy_perform(easy.get());
    if (stop.load())
        return TaskError{TaskError::Kind::Cancelled, QStringLiteral("stopped"), false};
    if (rc != CURLE_OK && rc != CURLE_WRITE_ERROR)
        return makeError(rc, 0, err);

    RemoteInfo info;
    char *eff = nullptr;
    curl_easy_getinfo(easy.get(), CURLINFO_EFFECTIVE_URL, &eff);
    info.url = QString::fromUtf8(eff ? eff : u.constData());
    if (!http) {
        curl_off_t len = -1;
        curl_easy_getinfo(easy.get(), CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &len);
        long ftime = -1;
        curl_easy_getinfo(easy.get(), CURLINFO_FILETIME, &ftime);
        info.total = len;
        info.ranges = len > 0;
        if (ftime >= 0)
            info.lastModified = QByteArray::number(qint64(ftime));
        info.fileName = fileNameFromUrl(QUrl(info.url));
        return info;
    }
    long status = 0;
    curl_easy_getinfo(easy.get(), CURLINFO_RESPONSE_CODE, &status);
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
        return makeError(CURLE_HTTP_RETURNED_ERROR, status, nullptr);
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
    ensureCurlGlobalInit();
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
