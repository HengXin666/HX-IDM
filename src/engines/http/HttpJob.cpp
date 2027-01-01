#include "HttpJob.h"

#include <QFile>

namespace hxidm::http {

HttpJob::HttpJob(const JobContext &ctx) : ctx_(ctx), opts_(parseOptions(ctx.spec))
{
    shared_.maxConnections = opts_.maxConnections;
    shared_.state = ctx.resumeState;
}

HttpJob::~HttpJob()
{
    stopWorker();
}

Callbacks HttpJob::callbacks()
{
    // Worker -> Job thread, queued so signals keep their order and never outlive the job.
    auto post = [this](auto fn) { QMetaObject::invokeMethod(this, std::move(fn), Qt::QueuedConnection); };
    Callbacks cb;
    cb.state = [this, post](TaskState s) { post([this, s] { emit stateChanged(s); }); };
    cb.metadata = [this, post](QString name, qint64 total) {
        post([this, name, total] { emit metadataReady(name, total); });
    };
    cb.failed = [this, post](TaskError e) {
        phase_ = Phase::Failed;
        post([this, e] { emit failed(e); });
    };
    cb.finished = [this, post] {
        phase_ = Phase::Finished;
        post([this] { emit finished(); });
    };
    return cb;
}

void HttpJob::start()
{
    if (phase_ == Phase::Running || phase_ == Phase::Finished || phase_ == Phase::Cancelled)
        return;
    stopWorker();
    phase_ = Phase::Running;
    shared_.stop = false;
    QByteArray blob;
    {
        std::lock_guard lock(shared_.mutex);
        blob = shared_.state;
    }
    JobContext ctx;
    {
        std::lock_guard lock(shared_.mutex);
        ctx = ctx_;
        shared_.newMirrors.clear();   // the new run probes every mirror in ctx
    }
    worker_ = std::thread([this, ctx, blob, cb = callbacks()] {
        Downloader(ctx, opts_, blob, shared_, cb).run();
    });
}

void HttpJob::stopWorker()
{
    if (!worker_.joinable())
        return;
    shared_.requestStop();
    worker_.join();
}

void HttpJob::pause()
{
    Phase expected = Phase::Running;
    if (!phase_.compare_exchange_strong(expected, Phase::Paused))
        return;
    stopWorker();
    // Re-checked on delivery: a start() between pause() and this event loop turn makes the echo stale, and a
    // late Paused would park a running download.
    QMetaObject::invokeMethod(
        this,
        [this] {
            if (phase_ == Phase::Paused)
                emit stateChanged(TaskState::Paused);
        },
        Qt::QueuedConnection);
}

void HttpJob::addMirror(const QString &url)
{
    std::lock_guard lock(shared_.mutex);
    if (url.isEmpty() || ctx_.spec.mirrors.contains(url))
        return;
    ctx_.spec.mirrors.append(url);
    shared_.newMirrors.append(url);
}

void HttpJob::cancel(bool deleteFiles)
{
    stopWorker();
    phase_ = Phase::Cancelled;
    if (!deleteFiles)
        return;
    std::lock_guard lock(shared_.mutex);
    if (!shared_.tempPath.isEmpty())
        QFile::remove(shared_.tempPath);
}

TaskProgress HttpJob::progress() const
{
    std::lock_guard lock(shared_.mutex);
    return shared_.progress;
}

void HttpJob::setMaxConnections(int n)
{
    shared_.maxConnections = std::clamp(n, 1, kMaxConnections);
}

QByteArray HttpJob::saveState() const
{
    std::lock_guard lock(shared_.mutex);
    return shared_.state;
}

} // namespace hxidm::http
