// The libcurl side of the Downloader: one easy handle per running segment, its callbacks and its outcome.
#include "Downloader.h"

#include <hxidm/services.h>

namespace hxidm::http {

namespace {

QByteArray headerValue(const QByteArray &line, const char *name)
{
    const auto colon = line.indexOf(':');
    if (colon <= 0 || line.left(colon).trimmed().compare(name, Qt::CaseInsensitive) != 0)
        return {};
    return line.mid(colon + 1).trimmed();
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
    t->headers = buildHeaders(opts_, extra);
    t->easy.reset(curl_easy_init());
    CURL *e = t->easy.get();
    applyCommon(e, url, opts_, t->headers.get());
    if (isHttpUrl(url))
        curl_easy_setopt(e, CURLOPT_HTTP_VERSION, long(CURL_HTTP_VERSION_1_1));   // see CURLMOPT_PIPELINING in run()
    curl_easy_setopt(e, CURLOPT_ERRORBUFFER, t->error);
    curl_easy_setopt(e, CURLOPT_PRIVATE, t.get());
    curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, &Downloader::onWrite);
    curl_easy_setopt(e, CURLOPT_WRITEDATA, t.get());
    curl_easy_setopt(e, CURLOPT_HEADERFUNCTION, &Downloader::onHeader);
    curl_easy_setopt(e, CURLOPT_HEADERDATA, t.get());
    if (remote_.ranges) {
        const QByteArray range = QByteArray::number(row.pos()) + '-' + QByteArray::number(row.seg.end - 1);
        curl_easy_setopt(e, CURLOPT_RANGE, range.constData());
    }
    curl_multi_add_handle(multi_, e);
    transfers_.push_back(std::move(t));
}

size_t Downloader::onHeader(char *data, size_t size, size_t n, void *user)
{
    auto *t = static_cast<Transfer *>(user);
    const QByteArray line(data, qsizetype(size * n));
    if (line.startsWith("HTTP/")) {
        t->etag.clear();
        t->lastModified.clear();
        t->contentRange.clear();
    }
    if (auto v = headerValue(line, "ETag"); !v.isEmpty())
        t->etag = v;
    if (auto v = headerValue(line, "Last-Modified"); !v.isEmpty())
        t->lastModified = v;
    if (auto v = headerValue(line, "Content-Range"); !v.isEmpty())
        t->contentRange = v;
    return size * n;
}

// First body byte of an http response: is it the range we asked for, from the file we started?
bool Downloader::checkResponse(Transfer &t)
{
    long status = 0;
    curl_easy_getinfo(t.easy.get(), CURLINFO_RESPONSE_CODE, &status);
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

size_t Downloader::onWrite(char *data, size_t size, size_t n, void *user)
{
    auto *t = static_cast<Transfer *>(user);
    Downloader &d = *t->owner;
    const qint64 bytes = qint64(size * n);
    if (!t->checked) {
        t->checked = true;
        if (isHttpUrl(d.sources_[t->source].url.toUtf8()) && !d.checkResponse(*t))
            return 0;
    }
    if (Bandwidth *bw = d.ctx_.bandwidth) {
        if (t->credit < bytes)
            t->credit += bw->acquire(d.ctx_.id, bytes - t->credit);
        if (t->credit < bytes) {
            t->paused = true;
            t->resumeAt = Clock::now() + std::max(bw->retryAfter(d.ctx_.id), std::chrono::milliseconds(10));
            return CURL_WRITEFUNC_PAUSE;
        }
        t->credit -= bytes;
    }
    Row &row = d.rows_[t->row];
    const qint64 take = row.seg.end < 0 ? bytes : std::min(bytes, row.remaining());
    if (take > 0) {
        if (!d.file_.seek(row.pos()) || d.file_.write(data, take) != take) {
            t->outcome = Outcome::Disk;
            return 0;
        }
        row.seg.done += take;
        t->window += take;
    }
    if (row.seg.end >= 0 && row.remaining() == 0) {
        t->outcome = Outcome::Complete;
        return 0;   // the range shrank by a split, or the server sends more than asked
    }
    return size_t(bytes);
}

void Downloader::resumePaused(Clock::time_point now)
{
    for (size_t i = 0; i < transfers_.size(); ++i) {
        Transfer *t = transfers_[i].get();
        if (t->paused && t->resumeAt <= now) {
            t->paused = false;
            curl_easy_pause(t->easy.get(), CURLPAUSE_CONT);   // may call onWrite and pause again
        }
    }
}

void Downloader::onTransferDone(Transfer *t, CURLcode code)
{
    long status = 0;
    curl_easy_getinfo(t->easy.get(), CURLINFO_RESPONSE_CODE, &status);
    curl_multi_remove_handle(multi_, t->easy.get());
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
            fail(makeError(code, status, t->error));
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
        curl_multi_remove_handle(multi_, t->easy.get());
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
