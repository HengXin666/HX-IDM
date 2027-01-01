#include "Downloader.h"
#include "Probe.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>

namespace hxidm::http {

void Shared::requestStop()
{
    stop = true;
    std::lock_guard lock(mutex);
    if (multi)
        curl_multi_wakeup(multi);
}

Downloader::Downloader(const JobContext &ctx, JobOptions opts, QByteArray resumeBlob, Shared &shared, Callbacks cb)
    : ctx_(ctx), opts_(std::move(opts)), resumeBlob_(std::move(resumeBlob)), shared_(shared), cb_(std::move(cb))
{
    ensureCurlGlobalInit();
}

Downloader::~Downloader()
{
    abortAll();
    {
        std::lock_guard lock(shared_.mutex);
        shared_.multi = nullptr;
    }
    if (multi_)
        curl_multi_cleanup(multi_);
}

void Downloader::run()
{
    multi_ = curl_multi_init();
    // One TCP connection per running segment (#24). libcurl >= 7.62 multiplexes every transfer to a host onto
    // one HTTP/2 connection; a CDN that limits each connection then gives N segments the speed of one, and
    // the bytes a truncated (split) stream had in flight are thrown away on that shared connection.
    curl_multi_setopt(multi_, CURLMOPT_PIPELINING, long(CURLPIPE_NOTHING));
    {
        std::lock_guard lock(shared_.mutex);
        shared_.multi = multi_;
    }
    cb_.state(TaskState::Resolving);
    bool fresh = resumeBlob_.isEmpty();
    for (;;) {
        if (!prepare(fresh))
            return;
        cb_.state(TaskState::Downloading);
        switch (loop()) {
        case LoopExit::Stopped:
            publish();
            return;
        case LoopExit::Failed:
            publish();
            cb_.failed(*fatal_);
            return;
        case LoopExit::Restart:
            if (++restarts_ > 3)
                return cb_.failed({TaskError::Kind::Protocol, QStringLiteral("remote file keeps changing"), true});
            fresh = true;
            continue;
        case LoopExit::Done:
            publish();
            if (finish())
                cb_.finished();
            return;
        }
    }
}

bool Downloader::prepare(bool fresh)
{
    ProbeResult probed = probe(ctx_.spec.source, opts_, shared_.stop);
    if (auto *err = std::get_if<TaskError>(&probed)) {
        if (err->kind != TaskError::Kind::Cancelled)
            cb_.failed(*err);
        return false;
    }
    remote_ = std::get<RemoteInfo>(probed);
    if (forceSingle_)
        remote_.ranges = false;

    const std::optional<ResumeState> saved = fresh ? std::nullopt : deserialize(resumeBlob_);
    fileName_ = saved ? saved->fileName
                      : sanitizeFileName(ctx_.spec.fileName.isEmpty() ? remote_.fileName : ctx_.spec.fileName);
    const bool sameBytes = saved && remote_.ranges && saved->remote.ranges && saved->remote.sameAs(remote_);
    const bool kept = openFile(sameBytes);
    if (!file_.isOpen())
        return false;
    rows_ = kept ? saved->rows : initialTable(remote_.total, remote_.ranges, shared_.maxConnections);
    sources_ = {Source{remote_.url}};
    if (remote_.ranges)
        probeMirrors(ctx_.spec.mirrors);
    cb_.metadata(fileName_, remote_.total);
    publish();
    return true;
}

void Downloader::takeNewMirrors()
{
    QStringList urls;
    {
        std::lock_guard lock(shared_.mutex);
        urls.swap(shared_.newMirrors);
    }
    if (!urls.isEmpty() && remote_.ranges)
        probeMirrors(urls);
}

void Downloader::probeMirrors(const QStringList &urls)
{
    for (const QString &m : urls) {
        ProbeResult r = probe(m, opts_, shared_.stop);
        const auto *info = std::get_if<RemoteInfo>(&r);
        const bool etagMismatch = info && !info->etag.isEmpty() && !remote_.etag.isEmpty() && info->etag != remote_.etag;
        if (info && info->ranges && info->total == remote_.total && !etagMismatch)
            sources_.push_back(Source{info->url});
    }
}

// Opens the temp file; keeps its contents only when asked and its size still matches. Returns whether kept.
bool Downloader::openFile(bool keep)
{
    file_.close();
    QDir().mkpath(ctx_.spec.saveDir);
    const QString path = QDir(ctx_.spec.saveDir).filePath(fileName_ + QStringLiteral(".hxidm"));
    {
        std::lock_guard lock(shared_.mutex);
        shared_.tempPath = path;
    }
    file_.setFileName(path);
    const bool kept = keep && QFileInfo(path).size() == remote_.total
                      && file_.open(QIODevice::ReadWrite | QIODevice::Unbuffered);
    if (kept)
        return true;
    if (!file_.open(QIODevice::ReadWrite | QIODevice::Truncate | QIODevice::Unbuffered)
        || (remote_.total > 0 && !file_.resize(remote_.total))) {
        file_.close();
        cb_.failed({TaskError::Kind::Disk, file_.errorString(), false});
    }
    return false;
}

Downloader::LoopExit Downloader::loop()
{
    pending_ = LoopExit::Done;
    fatal_.reset();
    for (Row &r : rows_) {
        if (r.running())
            r.seg.state = SegmentState::Pending;
        r.seg.worker = -1;
        r.seg.speed = 0;
        if (!remote_.ranges && r.seg.state != SegmentState::Done)
            r.seg.done = 0;   // a single stream always restarts from byte 0
    }
    lastTick_ = Clock::now();
    window_.clear();
    for (;;) {
        if (shared_.stop.load())
            return abortAll(), LoopExit::Stopped;
        if (fatal_)
            return abortAll(), LoopExit::Failed;
        if (pending_ == LoopExit::Restart)
            return abortAll(), LoopExit::Restart;
        takeNewMirrors();
        const auto now = Clock::now();
        cfg_.maxConnections = remote_.ranges ? shared_.maxConnections.load() : 1;
        cfg_.canSplit = remote_.ranges;
        for (int i : schedule(rows_, cfg_, now))
            startTransfer(i);
        int running = 0;
        curl_multi_perform(multi_, &running);
        int left = 0;
        while (CURLMsg *msg = curl_multi_info_read(multi_, &left)) {
            if (msg->msg != CURLMSG_DONE)
                continue;
            Transfer *t = nullptr;
            curl_easy_getinfo(msg->easy_handle, CURLINFO_PRIVATE, &t);
            onTransferDone(t, msg->data.result);
        }
        resumePaused(now);
        if (now - lastTick_ >= std::chrono::milliseconds(250))
            tick(now);
        if (transfers_.empty() && allDone(rows_) && !fatal_ && pending_ != LoopExit::Restart)
            return LoopExit::Done;
        curl_multi_poll(multi_, nullptr, 0, 50, nullptr);
    }
}

bool Downloader::finish()
{
    file_.close();
    const QString temp = file_.fileName();
    const QByteArray &want = !opts_.sha256.isEmpty() ? opts_.sha256 : opts_.md5;
    if (!want.isEmpty()) {
        cb_.state(TaskState::Verifying);
        QCryptographicHash hash(!opts_.sha256.isEmpty() ? QCryptographicHash::Sha256 : QCryptographicHash::Md5);
        QFile f(temp);
        if (!f.open(QIODevice::ReadOnly) || !hash.addData(&f)) {
            cb_.failed({TaskError::Kind::Disk, f.errorString(), false});
            return false;
        }
        if (hash.result().toHex() != want) {
            cb_.failed({TaskError::Kind::Checksum, QStringLiteral("checksum mismatch"), false});
            return false;
        }
    }
    const QDir dir(ctx_.spec.saveDir);
    const QFileInfo base(fileName_);
    QString target = dir.filePath(fileName_);
    for (int n = 1; QFileInfo::exists(target); ++n) {
        const QString suffix = base.completeSuffix().isEmpty() ? QString() : QLatin1Char('.') + base.completeSuffix();
        target = dir.filePath(QStringLiteral("%1 (%2)%3").arg(base.baseName()).arg(n).arg(suffix));
    }
    if (!QFile::rename(temp, target)) {
        cb_.failed({TaskError::Kind::Disk, QStringLiteral("cannot rename to %1").arg(target), false});
        return false;
    }
    cb_.metadata(QFileInfo(target).fileName(), remote_.total);
    return true;
}

void Downloader::fail(TaskError e)
{
    if (!fatal_)
        fatal_ = std::move(e);
}

} // namespace hxidm::http
