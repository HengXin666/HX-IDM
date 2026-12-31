// Probe: one small request (GET Range 0-0 for http, NOBODY for ftp) that learns size, range support,
// validators, the Content-Disposition name and the url after redirects.
#pragma once

#include "Curl.h"
#include "ResumeState.h"

#include <atomic>
#include <variant>

namespace hxidm::http {

using ProbeResult = std::variant<RemoteInfo, TaskError>;

// Blocking; returns early with a Cancelled error when `stop` becomes true. Retries retryable errors.
ProbeResult probe(const QString &url, const JobOptions &opts, const std::atomic<bool> &stop);

} // namespace hxidm::http
