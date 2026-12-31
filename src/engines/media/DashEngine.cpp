#include "DashMpd.h"
#include "MediaJob.h"
#include "media.h"

namespace hxidm::media {

namespace {

class DashJob final : public MediaJob {
public:
    using MediaJob::MediaJob;

protected:
    void resolve() override
    {
        fetchText(QUrl(context().spec.source), [this](const QByteArray &body, const QUrl &url) {
            const dash::Parsed p = dash::parse(body, url, defaultBaseName());
            if (!p.error.isEmpty()) {
                fail(TaskError::Kind::Protocol, p.error);
                return;
            }
            setPlan(p.plan);
        });
    }
};

class DashEngine final : public Engine {
public:
    QString id() const override { return QStringLiteral("dash"); }
    QStringList schemes() const override { return {QStringLiteral("http"), QStringLiteral("https")}; }
    int score(const TaskSpec &spec) const override
    {
        const QString type = spec.options.value(QStringLiteral("mediaType")).toString().toLower();
        if (type == u"dash")
            return 100;
        if (!type.isEmpty())
            return 0;
        const QUrl url(spec.source);
        if (url.scheme() != u"http" && url.scheme() != u"https")
            return 0;
        return url.path().endsWith(QStringLiteral(".mpd"), Qt::CaseInsensitive) ? 90 : 0;
    }
    std::unique_ptr<Job> createJob(const JobContext &ctx) override { return std::make_unique<DashJob>(ctx); }
};

} // namespace

std::unique_ptr<Engine> makeDashEngine()
{
    return std::make_unique<DashEngine>();
}

} // namespace hxidm::media
