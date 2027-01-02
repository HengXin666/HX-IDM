// One task over several resolved files (a share, a playlist): runs one engine job per wanted file and reports
// them as one payload. Bytes are laid out wanted file after wanted file in index order, so progress.segments
// and progress.map are the real per-file byte ranges shifted by the sizes of the wanted files before them.
// A failing file does not stop the others; the task fails at the end naming the failed files, and a retry
// runs only the files that are not done.
#pragma once

#include "ResolvedItems.h"
#include "SpeedWindow.h"

#include <hxidm/engine.h>
#include <hxidm/plugin.h>

#include <QTimer>
#include <chrono>
#include <functional>
#include <memory>
#include <vector>

namespace hxidm::core {

class MultiJob final : public Job {
    Q_OBJECT
public:
    using EngineFor = std::function<Engine *(const TaskSpec &)>;
    static constexpr int kParallel = 3;   // files fetched at once (option parallelFiles); each segmented by its engine
    static constexpr int kMaxPartConnections = 32;   // the http engine's own cap
    static constexpr qint64 kTailBytes = 4 * 1024 * 1024;
    // Connection budget (#24): the task may use maxConnections x parallelFiles connections (option
    // taskConnections overrides it), shared evenly by the files that are moving; when fewer files are left,
    // each gets more. A file in its last kTailBytes (or last ~2 s) no longer counts as moving: the next file
    // starts then, so its probe and TLS handshakes overlap the tail instead of leaving a gap.
    // The overlap is paid from the same budget (#30): every running file holds its limit (after a lowering, what
    // it still reports open), and a file starts or grows only into what is left, so the next file gets the
    // connections of the one ending as they come free. Total open never exceeds the budget.
    static constexpr auto kReportLag = std::chrono::milliseconds(400);   // a job's progress() is up to ~300 ms old

    static bool isState(const QByteArray &blob);
    // Applied to each file's spec as its job is created, not kept (core adds the browser's Cookie here).
    void setSpecFilter(std::function<TaskSpec(TaskSpec)> filter) { m_specFilter = std::move(filter); }
    // plans: a fresh resolve (planItems, accelerated); otherwise ctx.resumeState must hold a saveState()
    MultiJob(const JobContext &ctx, EngineFor engineFor, const QList<ItemPlan> &plans = {});
    ~MultiJob() override;

    void start() override;
    void pause() override;   // silent: the manager asked for it, a late stateChanged(Paused) would race a start()
    void cancel(bool deleteFiles) override;
    TaskProgress progress() const override;
    QList<FileEntry> files() const override;
    void setFileWanted(qint32 index, bool wanted) override;
    void setMaxConnections(int n) override;   // per file; the task budget is n x parallelFiles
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
        bool tailing = false;  // its job is in its last bytes: the next file may start
        int connections = 0;   // last setMaxConnections sent to its job
        int over = 0;          // after a lowering: connections that may still be open above the limit
        std::chrono::steady_clock::time_point limitAt;   // when the job got its limit: older reports miss it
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
    int budget() const;
    int moving() const;            // running parts that are not tailing
    int partConnections(int movingFiles) const;
    int held(const Part &p) const;   // connections of the budget the part may have open now
    int freeConnections() const;
    void setLimit(Part &p, int n);
    void rebalance();
    void onTick();
    void stopTicking();

    JobContext m_ctx;
    EngineFor m_engineFor;
    std::function<TaskSpec(TaskSpec)> m_specFilter;
    std::vector<Part> m_parts;
    int m_maxConnections = 0;
    int m_parallel = kParallel;
    int m_taskConnections = 0;   // 0 = m_maxConnections * m_parallel
    QTimer m_tick;
    SpeedWindow m_speed;
    qint64 m_windowSpeed = -1;   // -1 until the window has enough samples
    bool m_running = false;
    bool m_finished = false;
    bool m_pumping = false;
    bool m_pumpAgain = false;
};

} // namespace hxidm::core
