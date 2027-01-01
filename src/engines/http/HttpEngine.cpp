#include "http.h"

#include "Curl.h"
#include "HttpJob.h"

namespace hxidm::http {

namespace {

class HttpEngine final : public Engine {
public:
    QString id() const override { return QStringLiteral("http"); }
    QStringList schemes() const override
    {
        return {QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("ftp"), QStringLiteral("ftps")};
    }
    int score(const TaskSpec &spec) const override
    {
        const QString scheme = QUrl(spec.source).scheme().toLower();
        return schemes().contains(scheme) ? 10 : 0;
    }
    std::unique_ptr<Job> createJob(const JobContext &ctx) override { return std::make_unique<HttpJob>(ctx); }
};

} // namespace

std::unique_ptr<Engine> makeEngine()
{
    ensureCurlGlobalInit();
    return std::make_unique<HttpEngine>();
}

} // namespace hxidm::http
