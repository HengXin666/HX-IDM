// One task over several resolved files (a share, a playlist): runs one engine job per wanted file and reports
// them as one payload. Bytes are laid out wanted file after wanted file in index order, so progress.segments
// and progress.map are the real per-file byte ranges shifted by the sizes of the wanted files before them.
// A failing file does not stop the others; the task fails at the end naming the failed files, and a retry
// runs only the files that are not done.
#pragma once

#include "ResolvedItems.h"

#include <hxidm/engine.h>
#include <hxidm/plugin.h>

#include <functional>
#include <memory>
#include <vector>

namespace hxidm::core {

class MultiJob final : public Job {
    Q_OBJECT
public:
    using EngineFor = std::function<Engine *(const TaskSpec &)>;
    static constexpr int kParallel = 3;   // files fetched at once; each file is segmented by its own engine

    static bool isState(const QByteArray &blob);
    // plans: a fresh resolve (planItems, accelerated); otherwise ctx.resumeState must hold a saveState()
    MultiJob(const JobContext &ctx, EngineFor engineFor, const QList<ItemPlan> &plans = {});
    ~MultiJob() override;

    void start() override;
    void pause() override;   // silent: the manager asked for it, a late stateChanged(Paused) would race a start()
    void cancel(bool deleteFiles) override;
    TaskProgress progress() const override;
    QList<FileEntry> files() const override;
    void setFileWanted(qint32 index, bool wanted) override;
    void setMaxConnections(int n) override;   // the task's total; each running file gets n / kParallel
    QByteArray saveState() const override;

private:
    struct JobDrop {
        void operator()(Job *job) const;
    };
    struct Part {
        TaskSpec spec;         // saveDir + fileName unique within the task
        QString path;          // relative path shown in the files list
        qint64 size = -1;
        bool wanted = true;
        bool done = false;
        bool failed = false;   // this run only; a new start() tries it again
        TaskError error;
        QByteArray resume;
        TaskProgress last;     // last report of its job, kept while no job runs
        std::unique_ptr<Job, JobDrop> job;
    };

    void pump();
    void pumpOnce();
    void stopPart(Part &p);
    void markFailed(int index, const TaskError &error);
    void onPartFinished(int index);
    void onPartFailed(int index, const TaskError &error);
    void onPartSelection(int index, const QList<FileEntry> &options);
    void onPartRenamed(int index, const QString &name);
    void finishIfDone();
    TaskProgress partProgress(const Part &p) const;
    int partConnections() const;

    JobContext m_ctx;
    EngineFor m_engineFor;
    std::vector<Part> m_parts;
    int m_maxConnections = 0;
    bool m_running = false;
    bool m_finished = false;
    bool m_pumping = false;
    bool m_pumpAgain = false;
};

} // namespace hxidm::core
