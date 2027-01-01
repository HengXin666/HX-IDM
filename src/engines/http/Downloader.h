// The worker-thread side of an http Job: probe, segment table, libcurl multi loop, file writes, verify.
// One Downloader runs per start() on the job's own thread; it talks to the Job through Shared and Callbacks.
#pragma once

#include "Curl.h"
#include "ResumeState.h"
#include "SpeedWindow.h"

#include <hxidm/engine.h>

#include <QFile>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>

namespace hxidm::http {

struct Shared {
    std::atomic<bool> stop{false};
    std::atomic<int> maxConnections{16};
    std::mutex mutex;                 // guards everything below
    curlxx::Multi::Waker waker;       // wakes the worker's poll from the Job's thread
    TaskProgress progress;
    QByteArray state;                 // last serialized ResumeState
    QString tempPath;
    QStringList newMirrors;           // added on the live job, taken by the worker loop

    void requestStop();
};

struct Callbacks {
    std::function<void(TaskState)> state;
    std::function<void(QString, qint64)> metadata;
    std::function<void(TaskError)> failed;
    std::function<void()> finished;
};

struct Source {
    QString url;
    bool alive = true;
};

class Downloader {
public:
    Downloader(const JobContext &ctx, JobOptions opts, QByteArray resumeBlob, Shared &shared, Callbacks cb);
    ~Downloader();
    void run();

private:
    enum class Outcome : std::uint8_t { None, Complete, RangeIgnored, SourceChanged, Disk };
    struct Transfer {
        Downloader *owner = nullptr;
        int row = -1;
        int source = 0;
        cx::Easy easy;               // owns its headers, callbacks and error buffer
        bool http = false;           // the source is http(s): check the first response
        bool sentValidator = false;
        bool checked = false;
        bool paused = false;         // receive paused by the loop until resumeAt
        Clock::time_point resumeAt{};
        qint64 credit = 0;           // bandwidth granted but not yet consumed; < 0: a chunk taken on credit
        qint64 window = 0;           // bytes since the last tick
        Outcome outcome = Outcome::None;
        QByteArray etag, lastModified, contentRange;
    };
    enum class LoopExit : std::uint8_t { Done, Stopped, Failed, Restart };

    bool prepare(bool fresh);
    void probeMirrors(const QStringList &urls);
    void takeNewMirrors();
    bool openFile(bool keep);
    LoopExit loop();
    void tick(Clock::time_point now);
    void publish();
    bool finish();

    void startTransfer(int row);
    void onTransferDone(Transfer *t, CURLcode code);
    cx::Flow onBody(Transfer &t, std::span<const std::byte> data);
    void throttle(Clock::time_point now);
    static cx::Flow onHeaderLine(Transfer &t, std::string_view line);
    bool writeAt(qint64 pos, const std::byte *data, qint64 n);
    void retryRow(Row &row, int source);
    void dropMirror(int source);
    void abortAll();
    int pickSource();
    bool checkResponse(Transfer &t);
    void fail(TaskError e);

    JobContext ctx_;
    JobOptions opts_;
    QByteArray resumeBlob_;
    Shared &shared_;
    Callbacks cb_;

    RemoteInfo remote_;
    QString fileName_;
    std::vector<Source> sources_;
    Table rows_;
    SchedulerConfig cfg_;
    QFile file_;
    std::optional<cx::Multi> multi_;   // declared before transfers_: its handles go first
    std::vector<std::unique_ptr<Transfer>> transfers_;
    std::optional<TaskError> fatal_;
    LoopExit pending_ = LoopExit::Done;   // Restart requested by a transfer outcome
    bool forceSingle_ = false;
    int restarts_ = 0;
    int nextSource_ = 0;
    int nextWorker_ = 0;
    qint64 speed_ = 0;
    SpeedWindow window_;   // task speed: bytes written over the last 3 s
    Clock::time_point lastTick_{};
};

} // namespace hxidm::http
