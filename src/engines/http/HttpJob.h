// The Qt side of an http task: lifecycle on the caller's thread, one worker thread per run.
#pragma once

#include "Downloader.h"

#include <thread>

namespace hxidm::http {

class HttpJob final : public Job {
    Q_OBJECT
public:
    explicit HttpJob(const JobContext &ctx);
    ~HttpJob() override;

    void start() override;
    void pause() override;
    void cancel(bool deleteFiles) override;
    TaskProgress progress() const override;
    void setMaxConnections(int n) override;
    void addMirror(const QString &url) override;   // probed by the running worker, kept for the next run
    QByteArray saveState() const override;

private:
    enum class Phase : std::uint8_t { Idle, Running, Paused, Failed, Finished, Cancelled };
    void stopWorker();
    Callbacks callbacks();

    JobContext ctx_;
    JobOptions opts_;
    mutable Shared shared_;
    std::thread worker_;
    std::atomic<Phase> phase_{Phase::Idle};
};

} // namespace hxidm::http
