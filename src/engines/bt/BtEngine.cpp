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
        : m_stateDir(stateDir), m_options(SessionOptions::parse(settings)), m_reaper(std::make_shared<SessionReaper>())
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
        std::shared_ptr<BtSession> session = m_session.lock();
        if (!session) {
            session = std::make_shared<BtSession>(m_stateDir, m_options, m_reaper);
            m_session = session;
        }
        return std::make_unique<BtJob>(session, ctx);
    }

private:
    // libtorrent runs only while a bt Job lives: the jobs own the session, the engine builds one on demand.
    // Its network thread ticks a few times a second even with no torrent, so an idle app keeps none.
    QString m_stateDir;
    SessionOptions m_options;
    std::shared_ptr<SessionReaper> m_reaper;
    std::weak_ptr<BtSession> m_session;
};

} // namespace

std::unique_ptr<Engine> makeEngine(const QString &stateDir, const QVariantMap &settings)
{
    return std::make_unique<BtEngine>(stateDir, settings);
}

} // namespace hxidm::bt
