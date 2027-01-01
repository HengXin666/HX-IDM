// DemoTaskManager: an in-process TaskManager with animated, realistic fake tasks for `hxidm --demo` and the
// screenshot run: segmented HTTP downloads, a torrent with a per-piece bitfield (rarest first), an HLS stream by
// fragments, QQ 闪传 shares, a series, a failed task, paused / queued / completed ones. Queues behave like core's:
// at most maxActive tasks of a queue hold a slot (Resolving / Downloading / Verifying), the rest wait Queued, and a
// queue with a start / stop cron only runs inside its window. Every byte count comes from the simulated ranges,
// pieces or fragments; the same seed gives the same story, so screenshots are comparable.
#pragma once

#include "DemoServices.h"

#include <QElapsedTimer>
#include <QMap>
#include <QRandomGenerator>
#include <QTimer>
#include <functional>

namespace hxidm::app {

class DemoTaskManager final : public TaskManager {
    Q_OBJECT
public:
    explicit DemoTaskManager(QObject *parent = nullptr);
    ~DemoTaskManager() override;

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

    QList<TaskSnapshot> tasks() const override;
    std::optional<TaskSnapshot> task(TaskId id) const override;
    QList<QueueConfig> queues() const override;
    void setQueue(const QueueConfig &q) override;

    Registry &registry() override { return registry_; }
    Bandwidth &bandwidth() override { return bandwidth_; }

    // 更换链接: new source, bytes kept, the task waits for its queue again (AppController::relink finds it by name).
    Q_INVOKABLE bool relink(qulonglong id, const QString &url);

    // Moves the simulation forward by `seconds` without waiting (screenshots, warm-up).
    void advance(double seconds);
    void setRunning(bool on);
    // Wall clock the queue windows read (screenshots pin an evening so 夜间 waits for 02:00).
    void setClock(std::function<QDateTime()> clock);
    // 按计划启动和停止: off → every queue runs all day and reports no cron (core's wiring does the same).
    void setScheduleEnabled(bool on);

private:
    struct Sim {
        TaskSnapshot snap;
        double baseRate = 0;      // bytes/s the task drifts around
        double phase = 0;         // drift phase
        double upRate = 0;
        double resolveLeft = 0;   // seconds of Resolving still to go
        bool resolved = true;     // metadata known: a slot sends it straight to Downloading
        bool needsSelection = false;
        // BT: bytes per piece, piece length, how many peers have each piece, pieces being fetched
        qint64 pieceLen = 0;
        QList<qint64> pieceDone;
        QList<quint8> avail;
        QList<int> inFlight;
        // HLS: each fragment's real size and bytes fetched
        QList<qint64> fragSize, fragDone;
    };

    void seed();
    Sim &make(const QString &source, const QString &name, const QString &engine, qint64 total, TaskState state);
    void tick(double dt, bool notify);
    void step(Sim &s, double dt);
    void fillMap(Sim &s);
    void setState(Sim &s, TaskState state);
    void emitEvent(TaskEvent::Kind kind, const Sim &s);
    Sim *find(TaskId id);
    void schedule(bool notify = true);
    bool windowOpen(const QueueConfig &q) const;
    QueueConfig &queueOf(const QString &name);
    QDateTime now() const;

    // torrents
    void initPieces(Sim &s);
    bool pieceWanted(const Sim &s, int piece) const;
    qint64 pieceSize(const Sim &s, int piece) const;
    int nextPiece(const Sim &s) const;
    void fetchPieces(Sim &s, qint64 bytes);
    void prefillPieces(Sim &s, double fraction);
    void syncPieceFiles(Sim &s);
    // HLS
    void initFragments(Sim &s, qint64 trueTotal);
    void fetchFragments(Sim &s, qint64 bytes);
    void prefillFragments(Sim &s, double fraction);
    void syncFragments(Sim &s);

    QMap<quint64, Sim> sims_;
    QList<QueueConfig> queues_;
    DemoRegistry registry_;
    DemoBandwidth bandwidth_;
    DemoResolver resolver_;
    QTimer timer_;
    QElapsedTimer clock_;
    std::function<QDateTime()> wallClock_;
    QRandomGenerator rng_{20261231};
    quint64 nextId_ = 1;
    QDateTime epoch_;
    bool scheduleOn_ = true;
    bool inSchedule_ = false;
};

} // namespace hxidm::app
