// The http engine's libcurl setup shared by the probe and the transfers, on top of curlxx. All calls run on the
// job's worker thread.
#pragma once

#include "HttpParse.h"
#include "curlxx/curlxx.h"

#include <QByteArray>
#include <QList>

namespace hxidm::http {

namespace cx = curlxx;

cx::Headers buildHeaders(const JobOptions &opts, const QList<QByteArray> &extra);
// Redirects, UA, proxy, timeouts, no content encoding (byte offsets must be raw), fail on HTTP >= 400.
void applyCommon(cx::Easy &easy, const QByteArray &url, const JobOptions &opts, cx::Headers headers);
bool isHttpUrl(const QByteArray &url);

enum class Failure : std::uint8_t { Retryable, Fatal };
Failure classify(CURLcode code, long httpStatus);
TaskError makeError(CURLcode code, long httpStatus, std::string_view detail);
inline TaskError makeError(const cx::CurlError &e, long httpStatus) { return makeError(e.code, httpStatus, e.detail); }

} // namespace hxidm::http
