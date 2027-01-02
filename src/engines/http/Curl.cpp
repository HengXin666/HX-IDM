#include "Curl.h"

#include <QFile>

namespace hxidm::http {

cx::Headers buildHeaders(const JobOptions &opts, const QList<QByteArray> &extra)
{
    cx::Headers list;
    for (const QByteArray &h : opts.headers)
        list.add(std::string_view(h.constData(), size_t(h.size())));
    for (const QByteArray &h : extra)
        list.add(std::string_view(h.constData(), size_t(h.size())));
    return list;
}

const cx::Share *sharedCache()
{
    static const cx::Share *share = [] {
        auto s = cx::Share::create({cx::ShareData::Dns, cx::ShareData::SslSession});
        return s ? new cx::Share(std::move(*s)) : nullptr;
    }();
    return share;
}

void applyCommon(cx::Easy &easy, const QByteArray &url, const JobOptions &opts, cx::Headers headers)
{
    using namespace std::chrono;
    easy.url(url.toStdString())
        .followRedirects(10)
        .noSignal()
        .failOnError(true)
        .connectTimeout(seconds(30))
        .lowSpeed(1, seconds(opts.stallSeconds))   // was 60 s: a stalled CDN connection held the file's last bytes (#24)
        .tcpKeepAlive()
        .userAgent(opts.userAgent.toStdString());
    if (const cx::Share *share = sharedCache())
        easy.share(*share);
    if (!opts.proxy.isEmpty())
        easy.proxy(opts.proxy.toStdString());
    const std::string ca = QFile::encodeName(opts.caFile).toStdString();
    if (!opts.proxy.startsWith(QLatin1String("https://"), Qt::CaseInsensitive))
        easy.caBundle(ca);   // parsed once per process, not per connection (#30)
    else if (!ca.empty())
        easy.caInfo(ca);
    if (!headers.empty())
        easy.headers(std::move(headers));
}

bool isHttpUrl(const QByteArray &url)
{
    return cx::isHttpUrl(std::string_view(url.constData(), size_t(url.size())));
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

TaskError makeError(CURLcode code, long httpStatus, std::string_view detail)
{
    TaskError e;
    e.retryable = classify(code, httpStatus) == Failure::Retryable;
    if (code == CURLE_HTTP_RETURNED_ERROR) {
        e.kind = TaskError::Kind::Http;
        e.message = QStringLiteral("HTTP %1").arg(httpStatus);
        return e;
    }
    e.kind = (code == CURLE_WRITE_ERROR) ? TaskError::Kind::Disk : TaskError::Kind::Network;
    e.message = QString::fromStdString(detail.empty() ? cx::CurlError{code, {}}.message() : std::string(detail));
    return e;
}

} // namespace hxidm::http
