// Runs an Upstream::probe over HTTP and classifies the answer. Lives on the thread that created it (the host's);
// the network manager is made on the first probe, so a host that never probes owns no sockets.
#pragma once

#include <hxidm/plugin.h>

#include <QObject>
#include <chrono>
#include <memory>

class QNetworkAccessManager;

namespace hxidm::plugin {

// httpStatus 0 = no HTTP answer (networkError says why).
UpstreamStatus classifyProbe(const UpstreamProbe &probe, int httpStatus, const QString &networkError,
                             const QByteArray &body);

class UpstreamProber : public QObject {
public:
    explicit UpstreamProber(QObject *parent = nullptr);
    ~UpstreamProber() override;

    void setTimeout(std::chrono::milliseconds timeout) { m_timeout = timeout; }
    QFuture<UpstreamStatus> run(const UpstreamProbe &probe, const QString &cookie);

private:
    std::chrono::milliseconds m_timeout{10000};
    QNetworkAccessManager *m_nam = nullptr;
};

} // namespace hxidm::plugin
