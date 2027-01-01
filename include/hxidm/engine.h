// Protocol engine contract. Contract: docs/ARCHITECTURE.md §3.
// An Engine is a factory registered once; a Job is one running task. Built-in engines (http, bt, hls, ftp)
// and plugin engines use the same interface; nothing in core names a concrete engine.
#pragma once

#include <hxidm/types.h>

#include <QFuture>
#include <QObject>
#include <memory>

namespace hxidm {

class Bandwidth;   // core/Bandwidth.h: global token bucket, shared by all jobs
class Registry;    // services.h: lets a composite job hand its payload to another engine (a site plugin -> http)

struct JobContext {
    TaskId id;
    TaskSpec spec;
    QByteArray resumeState;   // last Job::saveState(), empty for a fresh task
    Bandwidth *bandwidth = nullptr;
    QString tempDir;          // per-task scratch inside the save dir (.hxidm/<id>)
    Registry *registry = nullptr;   // set by core; a composite job finds the engine for its child downloads here
};

// What an engine can tell about a source before a task exists (new-download preview). No side effects.
struct SourceInfo {
    QString title;
    qint64 size = -1;
    qint32 fileCount = -1;
    QString error;            // empty when the source looks fine
    bool needsPasscode = false;   // a share that wants an extraction code (提取码) before it can be read
    bool needsLogin = false;
};

// A command an engine offers on one of its tasks ("清理网盘残留", "命名并解压"). fields are text inputs the UI
// asks for first; a field named "password" or ending in "Password" is shown masked.
struct TaskActionField {
    QString key;
    QString title;
    QString value;            // prefilled
};
struct TaskAction {
    QString id;
    QString label;
    QString hint;
    QList<TaskActionField> fields;
    bool suggested = false;   // the UI may open it unasked (a failed share that only needs its 提取码)
};
struct TaskActionResult {
    bool ok = false;
    QString message;
    bool restart = false;     // the caller starts the task again (TaskManager::start) after this action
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
    // After selectionRequired core calls this for each index and then start(): every file / options.wantedFiles
    // at once by default, the user's pick when autoSelect = false. Also later, when the user drops or re-adds a
    // file (bt file priority; multi: a file job); HLS/DASH take the first wanted index as the variant.
    virtual void setFileWanted(qint32 /*index*/, bool /*wanted*/) {}
    virtual void setMaxConnections(int /*n*/) {}
    // Extra source for the same bytes on a live job (http: another mirror; bt: BEP 19 web seed, add_url_seed).
    virtual void addMirror(const QString & /*url*/) {}
    virtual QByteArray saveState() const = 0;          // opaque, persisted by core, handed back in JobContext

signals:
    void stateChanged(hxidm::TaskState state);          // engine reports only its own phases
    void metadataReady(QString displayName, qint64 total);
    // The choice list (bt files, HLS/DASH variants). Core answers it itself (all / wantedFiles / variant "best");
    // -> TaskState::Selecting only with options.autoSelect = false or when no entry is wanted by default.
    void selectionRequired(QList<hxidm::FileEntry> options);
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

    // Optional, for site engines (netdisk shares). Defaults: nothing to inspect, no actions.
    virtual QFuture<SourceInfo> inspect(const TaskSpec & /*spec*/) { return QtFuture::makeReadyValueFuture(SourceInfo{}); }
    virtual QList<TaskAction> actions(const TaskSnapshot & /*task*/) const { return {}; }
    virtual QFuture<TaskActionResult> runAction(const TaskSnapshot & /*task*/, const QString & /*actionId*/,
                                                const QVariantMap & /*args*/)
    {
        return QtFuture::makeReadyValueFuture(TaskActionResult{false, QStringLiteral("unsupported action"), false});
    }
};

} // namespace hxidm
