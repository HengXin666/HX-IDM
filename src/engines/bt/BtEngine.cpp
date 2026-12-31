#include "bt.h"

#include "BtJob.h"
#include "BtSession.h"
#include "TorrentSource.h"

namespace hxidm::bt {
namespace {

constexpr int kScoreDirect = 100;   // magnet / local .torrent: nothing else can take them
constexpr int kScoreUrl = 90;       // http(s) .torrent url: outranks the plain http engine

class BtEngine final : public Engine {
public:
    BtEngine(const QString &stateDir, const QVariantMap &settings)
        : m_session(std::make_shared<BtSession>(stateDir, SessionOptions::parse(settings)))
    {
    }

    QString id() const override { return QStringLiteral("bt"); }
    QStringList schemes() const override { return {QStringLiteral("magnet"), QStringLiteral(".torrent")}; }

    int score(const TaskSpec &spec) const override
    {
        switch (classify(spec.source)) {
        case SourceKind::Magnet:
        case SourceKind::File: return kScoreDirect;
        case SourceKind::Url: return kScoreUrl;
        case SourceKind::Unsupported: return 0;
        }
        return 0;
    }

    std::unique_ptr<Job> createJob(const JobContext &ctx) override
    {
        return std::make_unique<BtJob>(m_session, ctx);
    }

private:
    std::shared_ptr<BtSession> m_session;   // jobs share it, so it outlives the engine while a job lives
};

} // namespace

std::unique_ptr<Engine> makeEngine(const QString &stateDir, const QVariantMap &settings)
{
    return std::make_unique<BtEngine>(stateDir, settings);
}

} // namespace hxidm::bt
