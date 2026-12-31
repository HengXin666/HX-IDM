// Small libcurl helpers shared by the probe and the transfers. All calls run on the job's worker thread.
#pragma once

#include "HttpParse.h"

#include <curl/curl.h>

#include <QByteArray>
#include <QList>
#include <memory>

namespace hxidm::http {

void ensureCurlGlobalInit();

struct SlistDeleter { void operator()(curl_slist *l) const { curl_slist_free_all(l); } };
using Slist = std::unique_ptr<curl_slist, SlistDeleter>;
struct EasyDeleter { void operator()(CURL *c) const { curl_easy_cleanup(c); } };
using Easy = std::unique_ptr<CURL, EasyDeleter>;

Slist buildHeaders(const JobOptions &opts, const QList<QByteArray> &extra);
// Redirects, UA, proxy, timeouts, no content encoding (byte offsets must be raw), fail on HTTP >= 400.
void applyCommon(CURL *easy, const QByteArray &url, const JobOptions &opts, curl_slist *headers);
bool isHttpUrl(const QByteArray &url);

enum class Failure : std::uint8_t { Retryable, Fatal };
Failure classify(CURLcode code, long httpStatus);
TaskError makeError(CURLcode code, long httpStatus, const char *detail);

} // namespace hxidm::http
