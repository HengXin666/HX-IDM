// The libcurl side of the Downloader: one easy handle per running segment, its callbacks and its outcome.
#include "Downloader.h"

#include <hxidm/services.h>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <unistd.h>
#endif

namespace hxidm::http {

namespace {

// The trimmed value of `line` when it is the header `name`, else empty. No allocation for other headers.
QByteArray headerValue(std::string_view line, QLatin1StringView name)
{
    const auto colon = line.find(':');
    if (colon == std::string_view::npos || colon == 0)
        return {};
    const QLatin1StringView key = QLatin1StringView(line.data(), qsizetype(colon)).trimmed();
    if (key.compare(name, Qt::CaseInsensitive) != 0)
        return {};
    return QByteArray(line.data() + colon + 1, qsizetype(line.size() - colon - 1)).trimmed();
}

} // namespace

int Downloader::pickSource()
{
    for (size_t tried = 0; tried < sources_.size(); ++tried) {
        const int s = nextSource_++ % int(sources_.size());
        if (sources_[s].alive)
            return s;
    }
    return 0;   // the primary is never dropped
}

void Downloader::startTransfer(int index)
{
    Row &row = rows_[index];
    auto t = std::make_unique<Transfer>();
    t->owner = this;
    t->row = index;
    t->source = pickSource();
    row.source = t->source;
    row.seg.worker = nextWorker_++;
    const QByteArray url = sources_[t->source].url.toUtf8();
    QList<QByteArray> extra;
    if (remote_.ranges && isHttpUrl(url)) {
        const QByteArray &validator = remote_.etag.isEmpty() ? remote_.lastModified : remote_.etag;
        if (!validator.isEmpty() && t->source == 0) {
            extra << "If-Range: " + validator;
            t->sentValidator = true;
        }
    }
    t->http = isHttpUrl(url);
    Transfer *raw = t.get();
    cx::Easy &e = t->easy;
    applyCommon(e, url, opts_, buildHeaders(opts_, extra));
    cx::SegmentPolicy::apply(e, std::string_view(url.constData(), size_t(url.size())));
    // Under a speed limit onBody takes one chunk on credit before the socket pauses: libcurl's own 16 KiB buffer
    // keeps that overshoot to 16 KiB a connection (a limit set later applies to connections opened after it)
    if (Bandwidth *bw = ctx_.bandwidth; bw && (bw->globalLimit().first > 0 || bw->taskLimit(ctx_.id) > 0))
        e.bufferSize(16 * 1024);
    e.user(raw)
        .onWrite([raw](std::span<const std::byte> data) { return raw->owner->onBody(*raw, data); })
        .onHeader([raw](std::string_view line) { return onHeaderLine(*raw, line); });
    if (remote_.ranges)
        e.range(row.pos(), row.seg.end - 1);
    if (auto added = multi_->add(e); !added) {
        fail(makeError(added.error(), 0));
        return;
    }
    transfers_.push_back(std::move(t));
}

cx::Flow Downloader::onHeaderLine(Transfer &t, std::string_view line)
{
    if (line.starts_with("HTTP/")) {
        t.etag.clear();
        t.lastModified.clear();
        t.contentRange.clear();
    }
    if (auto v = headerValue(line, QLatin1StringView("ETag")); !v.isEmpty())
        t.etag = v;
    else if (auto v = headerValue(line, QLatin1StringView("Last-Modified")); !v.isEmpty())
        t.lastModified = v;
    else if (auto v = headerValue(line, QLatin1StringView("Content-Range")); !v.isEmpty())
        t.contentRange = v;
    return cx::Flow::Continue;
}

// First body byte of an http response: is it the range we asked for, from the file we started?
bool Downloader::checkResponse(Transfer &t)
{
    const long status = t.easy.responseCode().value_or(0);
    const Row &row = rows_[t.row];
    if (status == 206) {
        const auto cr = parseContentRange(t.contentRange);
        if (cr && cr->total >= 0 && cr->total != remote_.total)
            t.outcome = Outcome::SourceChanged;
        else if (!cr || cr->first != row.pos())
            t.outcome = Outcome::RangeIgnored;
    } else if (status == 200 && remote_.ranges) {
        const bool changed = t.sentValidator
            && (remote_.etag.isEmpty() ? t.lastModified != remote_.lastModified : t.etag != remote_.etag);
        t.outcome = changed ? Outcome::SourceChanged : Outcome::RangeIgnored;
    }
    return t.outcome == Outcome::None;
}

// One positioned write: pwrite(2) instead of seek + write (one syscall, bench §4: 4-6 % CPU of file writes).
bool Downloader::writeAt(qint64 pos, const std::byte *data, qint64 n)
{
#ifdef Q_OS_UNIX
    const int fd = file_.handle();
    while (n > 0) {
        const ssize_t w = ::pwrite(fd, data, size_t(n), off_t(pos));
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return false;
        data += w;
        pos += w;
        n -= w;
    }
    return true;
#else
    return file_.seek(pos) && file_.write(reinterpret_cast<const char *>(data), n) == n;
#endif
}

// Hot path: no lock, no allocation, no progress callback. Progress is read from the rows by tick() 4x a second.
cx::Flow Downloader::onBody(Transfer &t, std::span<const std::byte> data)
{
    const qint64 bytes = qint64(data.size());
    if (!t.checked) {
        t.checked = true;
        if (t.http && !checkResponse(t))
            return cx::Flow::Abort;
    }
    // A speed limit never refuses a chunk (libcurl would keep it, and one more buffer per refused resume, #28):
    // the chunk is taken on credit and the socket is paused at once, so the debt is at most this chunk; the
    // loop resumes the transfer once the bucket has paid for it
    if (Bandwidth *bw = ctx_.bandwidth) {
        if (t.credit < bytes)
            t.credit += bw->acquire(ctx_.id, bytes - t.credit);
        t.credit -= bytes;
        if (t.credit < 0 && !t.paused && t.easy.pauseReceive()) {
            t.paused = true;
            t.resumeAt = Clock::now() + std::max(bw->retryAfter(ctx_.id), std::chrono::milliseconds(10));
        }
    }
    Row &row = rows_[t.row];
    const qint64 take = row.seg.end < 0 ? bytes : std::min(bytes, row.remaining());
    if (take > 0) {
        if (!writeAt(row.pos(), data.data(), take)) {
            t.outcome = Outcome::Disk;
            return cx::Flow::Abort;
        }
        row.seg.done += take;
        t.window += take;
    }
    if (row.seg.end >= 0 && row.remaining() == 0) {
        t.outcome = Outcome::Complete;
        return cx::Flow::Abort;   // the range shrank by a split, or the server sends more than asked
    }
    return cx::Flow::Continue;
}

// A transfer in debt reads nothing until the bucket has paid the debt, then resumes
void Downloader::throttle(Clock::time_point now)
{
    Bandwidth *bw = ctx_.bandwidth;
    if (!bw)
        return;
    for (size_t i = 0; i < transfers_.size(); ++i) {
        Transfer *t = transfers_[i].get();
        if (t->credit < 0 && (!t->paused || t->resumeAt <= now))
            t->credit += bw->acquire(ctx_.id, -t->credit);
        if (t->credit >= 0) {
            if (t->paused) {
                t->paused = false;
                (void)t->easy.resume();   // may call onBody at once
            }
        } else if (!t->paused || t->resumeAt <= now) {
            t->resumeAt = now + std::max(bw->retryAfter(ctx_.id), std::chrono::milliseconds(10));
            if (!t->paused)
                t->paused = t->easy.pauseReceive().has_value();
        }
    }
}

void Downloader::onTransferDone(Transfer *t, CURLcode code)
{
    const long status = t->easy.responseCode().value_or(0);
    (void)multi_->remove(t->easy);
    Row &row = rows_[t->row];
    row.seg.worker = -1;
    row.seg.speed = 0;
    row.seg.state = SegmentState::Pending;
    const int source = t->source;
    switch (t->outcome) {
    case Outcome::Complete:
        row.seg.state = SegmentState::Done;
        break;
    case Outcome::Disk:
        fail({TaskError::Kind::Disk, file_.errorString(), false});
        break;
    case Outcome::SourceChanged:
    case Outcome::RangeIgnored:
        if (source != 0) {
            dropMirror(source);
        } else {
            forceSingle_ = forceSingle_ || t->outcome == Outcome::RangeIgnored;
            pending_ = LoopExit::Restart;
        }
        break;
    case Outcome::None:
        if (code == CURLE_OK && (row.seg.end < 0 || row.remaining() == 0)) {
            row.seg.state = SegmentState::Done;
            if (row.seg.end < 0)
                remote_.total = row.seg.done;
        } else if ((code == CURLE_FTP_COULDNT_USE_REST || code == CURLE_RANGE_ERROR) && source == 0) {
            forceSingle_ = true;   // ftp server without REST: one stream from byte 0
            pending_ = LoopExit::Restart;
        } else if (code == CURLE_OK || classify(code, status) == Failure::Retryable) {
            retryRow(row, source);
        } else if (source != 0) {
            dropMirror(source);
        } else {
            fail(makeError(code, status, t->easy.errorText()));
        }
        break;
    }
    std::erase_if(transfers_, [t](const auto &p) { return p.get() == t; });
}

void Downloader::retryRow(Row &row, int source)
{
    if (++row.retries > opts_.maxRetries) {
        if (source == 0)
            return fail({TaskError::Kind::Network, QStringLiteral("too many retries"), true});
        dropMirror(source);
        row.retries = 0;
        return;
    }
    const auto backoff = std::min(std::chrono::milliseconds(500) * (1 << std::min(row.retries - 1, 6)),
                                  std::chrono::milliseconds(30000));
    row.notBefore = Clock::now() + backoff;
    if (!remote_.ranges)
        row.seg.done = 0;
}

void Downloader::dropMirror(int source)
{
    if (source > 0 && source < int(sources_.size()))
        sources_[source].alive = false;
}

void Downloader::abortAll()
{
    for (auto &t : transfers_) {
        (void)multi_->remove(t->easy);
        Row &row = rows_[t->row];
        row.seg.worker = -1;
        row.seg.speed = 0;
        if (row.running())
            row.seg.state = SegmentState::Pending;
    }
    transfers_.clear();
}

void Downloader::tick(Clock::time_point now)
{
    const double dt = std::chrono::duration<double>(now - lastTick_).count();
    lastTick_ = now;
    qint64 sum = 0;
    for (auto &t : transfers_) {
        Row &row = rows_[t->row];
        const auto inst = qint64(double(t->window) / std::max(dt, 0.001));
        row.seg.speed = row.seg.speed == 0 ? inst : (row.seg.speed * 6 + inst * 4) / 10;
        row.lastSpeed = row.seg.speed;
        t->window = 0;
        sum += row.seg.speed;
    }
    // The task's speed is what reached the file over the last seconds; the per-segment EMA above only judges
    // slow segments. A sum of 250 ms samples jumps whenever a connection stalls or a segment is split (#24).
    window_.add(now, doneBytes(rows_));
    speed_ = window_.ready() ? window_.bytesPerSecond() : sum;
    publish();
}

void Downloader::publish()
{
    TaskProgress p;
    p.total = remote_.total;
    p.done = doneBytes(rows_);
    p.downSpeed = speed_;
    p.connections = qint32(transfers_.size());
    for (const Row &r : rows_)
        p.segments.append(r.seg);
    p.map = buildProgressMap(p.segments, p.total);
    QByteArray blob = serialize(ResumeState{remote_, fileName_, rows_});
    std::lock_guard lock(shared_.mutex);
    shared_.progress = std::move(p);
    shared_.state = std::move(blob);
}

} // namespace hxidm::http
