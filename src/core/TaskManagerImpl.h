// The only writer of task state (docs/ARCHITECTURE.md §5). Main-thread object.
// add(): SourceParser -> resolvers -> (Selecting) -> accelerators -> Registry::engineFor -> Job.
// Queues with maxActive, speed limit and cron window; retry with exponential backoff; Store persistence.
#pragma once

#include "Cron.h"
#include "RegistryImpl.h"
#include "ResolvedItems.h"
#include "Settings.h"
#include "Store.h"
#include "TaskStateMachine.h"
#include "TokenBucketBandwidth.h"

#include <QTimer>
#include <functional>
#include <map>

namespace hxidm::core {

struct TaskManagerOptions {
    QString dataDir;                                      // hxidm.sqlite lives here
    std::function<QDateTime()> clock;                     // wall clock for schedules and retries
    std::chrono::milliseconds pollInterval{250};          // progress poll and taskChanged coalescing, while a job runs
    std::chrono::milliseconds resumeSaveInterval{2000};   // while a job runs
    std::chrono::milliseconds scheduleMaxWait{3'600'000}; // longest one-shot sleep to the next retry / cron fire
    std::chrono::milliseconds retryBase{2000};            // delay = base * 2^attempt
    int maxRetries = 5;
};

class TaskManagerImpl final : public TaskManager {
    Q_OBJECT
public:
    explicit TaskManagerImpl(TaskManagerOptions options, QObject *parent = nullptr);
    ~TaskManagerImpl() override;

    TaskId add(TaskSpec spec) override;
    void start(TaskId id) override;
    void pause(TaskId id) override;
    void remove(TaskId id, bool deleteFiles) override;
    void startAll() override;
    void pauseAll() override;
    void resolveSelection(TaskId id, QList<qint32> wantedIndices) override;
    void setFileWanted(TaskId id, qint32 index, bool wanted) override;
    void moveToQueue(TaskId id, const QString &queue) override;
    void addMirror(TaskId id, const QString &url) override;
    // Swap the source of a single-file task whose link went stale (403/410, signed link expired). Downloaded bytes
    // stay: the engine keeps them when the new link serves the same file (size + ETag/Last-Modified), else it
    // starts over. A Failed or Paused task goes back to its queue; a running one is paused first. Multi-file and
    // BitTorrent tasks, finished ones and non-http(s)/ftp links are refused (false). AppController finds it by name.
    Q_INVOKABLE bool relink(qulonglong id, const QString &url);

    QList<TaskSnapshot> tasks() const override;
    std::optional<TaskSnapshot> task(TaskId id) const override;
    QList<QueueConfig> queues() const override;
    void setQueue(const QueueConfig &q) override;

    Registry &registry() override { return m_registry; }
    Bandwidth &bandwidth() override { return m_bandwidth; }
    RegistryImpl &registryImpl() { return m_registry; }
    TokenBucketBandwidth &bandwidthImpl() { return m_bandwidth; }
    Store &store() { return m_store; }
    Settings &settings() { return m_settings; }
    bool isStoreOpen() const { return m_store.isOpen(); }

    // One scheduler step: due retries, queue windows, slot filling. Runs on demand and on a one-shot timer at the
    // next retry or cron fire; public for tests.
    void tick();
    // When the next timed tick is due (nullopt: nothing timed is pending). Idle with no retry and no cron = none.
    std::optional<QDateTime> nextDue() const;

private:
    struct JobDeleter {
        void operator()(Job *job) const;
    };
    struct Task {
        TaskRecord rec;
        std::unique_ptr<Job, JobDeleter> job;
        QList<ResolvedItem> items;           // resolver results of a multi-item task, until its job exists
        QList<ItemPlan> plans;               // those items placed and accelerated, for the MultiJob
        std::optional<QDateTime> retryAt;
        quint64 generation = 0;              // bumps invalidate in-flight pipeline continuations
        bool dirty = false;
        TaskSnapshot &snap() { return rec.snapshot; }
    };
    struct Queue {
        QueueConfig config;
        QueueWindow window;
    };

    // TaskManagerImpl.cpp
    Task *find(TaskId id);
    const Task *find(TaskId id) const;
    TaskId insertTask(TaskSpec spec, PipelineStage stage, const QString &displayName);
    Queue &ensureQueue(const QString &name);
    bool fire(Task &t, StateEvent ev);
    void persist(Task &t);
    void publish(TaskEvent::Kind kind, Task &t);
    void scheduleSoon();
    void fillQueue(Queue &q, bool open);
    void requeueActive(Task &t);
    void pollProgress();
    void armPoll();
    void armSchedule();
    bool hasRunningJob() const;
    void saveResumeBlobs();
    void restore();
    QDateTime now() const;

    // TaskPipeline.cpp
    void activate(Task &t);
    void runStage(TaskId id, quint64 generation);
    void runResolvers(TaskId id, quint64 generation, QList<Resolver *> resolvers, qsizetype index, QString lastError);
    void accelerate(TaskId id, quint64 generation, TaskSpec spec, QList<Accelerator *> accs, qsizetype index,
                    std::function<void(Task &, const TaskSpec &)> done);
    void runAccelerators(TaskId id, quint64 generation);
    void runItemAccelerators(TaskId id, quint64 generation, qsizetype index);
    void applyItem(Task &t, const ResolvedItem &item);
    // An item that is itself a page or share to resolve (a share link on an article page, a magnet, an article on
    // a list page) and so cannot be one file of this task; it gets a task of its own (handoffSpec)
    bool needsOwnTask(const Resolver *from, const TaskSpec &task, const ResolvedItem &item) const;
    void startJob(Task &t);
    void connectJob(TaskId id, Job *job);
    TaskSpec withBrowserCookie(TaskSpec spec) const;   // + the CookieSources' Cookie when spec has none
    void failTask(Task &t, TaskError error);
    void dropJob(Task &t);
    void onJobState(TaskId id, TaskState s);
    void onJobMetadata(TaskId id, const QString &name, qint64 total);
    void onJobSelection(TaskId id, const QList<FileEntry> &options);
    void onJobFailed(TaskId id, const TaskError &error);
    void onJobFinished(TaskId id);

    TaskManagerOptions m_options;
    Store m_store;
    Settings m_settings{m_store};
    RegistryImpl m_registry;
    TokenBucketBandwidth m_bandwidth;
    std::map<quint64, std::unique_ptr<Task>> m_tasks;   // ordered by id = FIFO within a queue
    std::map<QString, Queue> m_queues;
    quint64 m_nextId = 1;
    QDateTime m_lastTick;
    bool m_tickPending = false;
    bool m_inTick = false;
    QTimer m_pollTimer{this};       // children, so tests can check that none runs while idle
    QTimer m_resumeTimer{this};
    QTimer m_scheduleTimer{this};
};

} // namespace hxidm::core
