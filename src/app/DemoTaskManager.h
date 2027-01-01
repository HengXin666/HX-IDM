// DemoTaskManager: an in-process TaskManager with animated, realistic fake tasks for `hxidm --demo` and the
// screenshot run: a segmented HTTP download, a torrent with pieces and peers, an HLS stream, a series, a failed
// task, a magnet waiting for file selection, paused / queued / completed ones. Speeds drift smoothly; the same
// seed gives the same story, so screenshots are comparable. Implements every TaskManager call.
#pragma once

#include "DemoServices.h"

#include <QElapsedTimer>
#include <QMap>
#include <QRandomGenerator>
#include <QTimer>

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
    QList<QueueConfig> queues() const override { return queues_; }
    void setQueue(const QueueConfig &q) override;

    Registry &registry() override { return registry_; }
    Bandwidth &bandwidth() override { return bandwidth_; }

    // Moves the simulation forward by `seconds` without waiting (screenshots, warm-up).
    void advance(double seconds);
    void setRunning(bool on);

private:
    struct Sim {
        TaskSnapshot snap;
        double baseRate = 0;      // bytes/s the task drifts around
        double phase = 0;         // drift phase
        double upRate = 0;
        double resolveLeft = 0;   // seconds until Resolving ends
        bool needsSelection = false;
    };

    void seed();
    Sim &make(const QString &source, const QString &name, const QString &engine, qint64 total, TaskState state);
    void tick(double dt, bool notify);
    void step(Sim &s, double dt);
    void fillMap(Sim &s);
    void setState(Sim &s, TaskState state);
    void emitEvent(TaskEvent::Kind kind, const Sim &s);
    Sim *find(TaskId id);

    QMap<quint64, Sim> sims_;
    QList<QueueConfig> queues_;
    DemoRegistry registry_;
    DemoBandwidth bandwidth_;
    DemoResolver resolver_;
    QTimer timer_;
    QElapsedTimer clock_;
    QRandomGenerator rng_{20261231};
    quint64 nextId_ = 1;
    QDateTime epoch_;
};

} // namespace hxidm::app
