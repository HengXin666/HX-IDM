#include "Curl.h"

#include <QFile>
#include <mutex>

namespace hxidm::http {

void ensureCurlGlobalInit()
{
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

Slist buildHeaders(const JobOptions &opts, const QList<QByteArray> &extra)
{
    curl_slist *list = nullptr;
    for (const QByteArray &h : opts.headers)
        list = curl_slist_append(list, h.constData());
    for (const QByteArray &h : extra)
        list = curl_slist_append(list, h.constData());
    return Slist(list);
}

void applyCommon(CURL *easy, const QByteArray &url, const JobOptions &opts, curl_slist *headers)
{
    curl_easy_setopt(easy, CURLOPT_URL, url.constData());
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(easy, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, long(opts.stallSeconds));   // was 60 s: a stalled CDN connection
                                                                                // held the file's last bytes (#24)
    curl_easy_setopt(easy, CURLOPT_TCP_KEEPALIVE, 1L);
    const QByteArray ua = opts.userAgent.toUtf8();
    curl_easy_setopt(easy, CURLOPT_USERAGENT, ua.constData());   // libcurl copies string options
    if (!opts.proxy.isEmpty())
        curl_easy_setopt(easy, CURLOPT_PROXY, opts.proxy.toUtf8().constData());
    if (!opts.caFile.isEmpty())
        curl_easy_setopt(easy, CURLOPT_CAINFO, QFile::encodeName(opts.caFile).constData());
    if (headers)
        curl_easy_setopt(easy, CURLOPT_HTTPHEADER, headers);
}

bool isHttpUrl(const QByteArray &url)
{
    return url.startsWith("http://") || url.startsWith("https://");
}

Failure classify(CURLcode code, long httpStatus)
{
    if (code == CURLE_HTTP_RETURNED_ERROR)
        return (httpStatus >= 500 || httpStatus == 408 || httpStatus == 429) ? Failure::Retryable : Failure::Fatal;
    switch (code) {
    case CURLE_OPERATION_TIMEDOUT:
    case CURLE_COULDNT_CONNECT:
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY:
    case CURLE_RECV_ERROR:
    case CURLE_SEND_ERROR:
    case CURLE_PARTIAL_FILE:
    case CURLE_GOT_NOTHING:
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_HTTP2:
    case CURLE_HTTP2_STREAM:
    case CURLE_FTP_ACCEPT_TIMEOUT:
    case CURLE_FTP_CANT_GET_HOST:
    case CURLE_FTP_WEIRD_PASV_REPLY:
        return Failure::Retryable;
    default:
        return Failure::Fatal;
    }
}

TaskError makeError(CURLcode code, long httpStatus, const char *detail)
{
    TaskError e;
    e.retryable = classify(code, httpStatus) == Failure::Retryable;
    if (code == CURLE_HTTP_RETURNED_ERROR) {
        e.kind = TaskError::Kind::Http;
        e.message = QStringLiteral("HTTP %1").arg(httpStatus);
        return e;
    }
    e.kind = (code == CURLE_WRITE_ERROR) ? TaskError::Kind::Disk : TaskError::Kind::Network;
    e.message = QString::fromUtf8(detail && *detail ? detail : curl_easy_strerror(code));
    return e;
}

} // namespace hxidm::http
