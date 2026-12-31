// Protocol engine contract. Contract: docs/ARCHITECTURE.md §3.
// An Engine is a factory registered once; a Job is one running task. Built-in engines (http, bt, hls, ftp)
// and plugin engines use the same interface; nothing in core names a concrete engine.
#pragma once

#include <hxidm/types.h>

#include <QObject>
#include <memory>

namespace hxidm {

class Bandwidth;   // core/Bandwidth.h: global token bucket, shared by all jobs

struct JobContext {
    TaskId id;
    TaskSpec spec;
    QByteArray resumeState;   // last Job::saveState(), empty for a fresh task
    Bandwidth *bandwidth = nullptr;
    QString tempDir;          // per-task scratch inside the save dir (.hxidm/<id>)
};

class Job : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    ~Job() override = default;

    // All calls are idempotent: start() on a running job, pause() on a paused job are no-ops.
    virtual void start() = 0;
    virtual void pause() = 0;
    virtual void cancel(bool deleteFiles) = 0;

    virtual TaskProgress progress() const = 0;          // cheap; polled by TaskManager at 4 Hz
    virtual QList<FileEntry> files() const { return {}; }
    // While Selecting, core calls this for each chosen index and then start(): bt file choice, HLS variant choice.
    virtual void setFileWanted(qint32 /*index*/, bool /*wanted*/) {}
    virtual void setMaxConnections(int /*n*/) {}
    // Extra source for the same bytes on a live job (http: another mirror; bt: BEP 19 web seed, add_url_seed).
    virtual void addMirror(const QString & /*url*/) {}
    virtual QByteArray saveState() const = 0;          // opaque, persisted by core, handed back in JobContext

signals:
    void stateChanged(hxidm::TaskState state);          // engine reports only its own phases
    void metadataReady(QString displayName, qint64 total);
    void selectionRequired(QList<hxidm::FileEntry> options);  // -> TaskState::Selecting
    void failed(hxidm::TaskError error);
    // Payload complete and verified. An engine that keeps seeding emits stateChanged(Seeding) right after and
    // stateChanged(Completed) when its ratio / time limit is reached (bt).
    void finished();
};

class Engine {
public:
    virtual ~Engine() = default;
    virtual QString id() const = 0;                     // "http", "bt", "hls", or "plugin.<name>"
    virtual QStringList schemes() const = 0;            // for UI hints and SourceParser
    // 0 = cannot handle; higher wins. Lets a plugin outrank the built-in http engine for one site.
    virtual int score(const TaskSpec &spec) const = 0;
    virtual std::unique_ptr<Job> createJob(const JobContext &ctx) = 0;
};

} // namespace hxidm
