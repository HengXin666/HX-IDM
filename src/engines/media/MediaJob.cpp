#include "MediaJob.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QtConcurrent>

namespace hxidm::media {

namespace {

constexpr int kMaxCells = 512;

QString assembleTrack(const QString &out, const QStringList &parts)
{
    QDir().mkpath(QFileInfo(out).absolutePath());
    QFile dst(out + QStringLiteral(".part"));
    if (!dst.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return QStringLiteral("cannot create %1: %2").arg(dst.fileName(), dst.errorString());
    for (const QString &p : parts) {
        QFile src(p);
        if (!src.open(QIODevice::ReadOnly))
            return QStringLiteral("missing fragment file %1").arg(p);
        while (!src.atEnd()) {
            const QByteArray chunk = src.read(1 << 20);
            if (dst.write(chunk) != chunk.size())
                return QStringLiteral("write failed on %1: %2").arg(dst.fileName(), dst.errorString());
        }
    }
    dst.close();
    QFile::remove(out);
    if (!dst.rename(out))
        return QStringLiteral("cannot rename %1 to %2").arg(dst.fileName(), out);
    return {};
}

} // namespace

MediaJob::MediaJob(const JobContext &ctx, QObject *parent)
    : Job(parent), m_ctx(ctx), m_nam(new QNetworkAccessManager(this))
{
    if (m_ctx.tempDir.isEmpty())
        m_ctx.tempDir = QDir(m_ctx.spec.saveDir).filePath(QStringLiteral(".hxidm/%1").arg(m_ctx.id.value));
    m_maxConnections = std::max(1, m_ctx.spec.options.value(QStringLiteral("maxConnections"), 8).toInt());

    const QJsonObject s = QJsonDocument::fromJson(m_ctx.resumeState).object();
    if (s.value(QStringLiteral("v")).toInt() == 1) {
        m_choice = s.value(QStringLiteral("choice")).toInt(-1);
        m_savedCount = s.value(QStringLiteral("count")).toInt(-1);
        for (const QJsonValue v : s.value(QStringLiteral("done")).toArray())
            m_done.insert(v.toInt());
    }
}

MediaJob::~MediaJob() = default;

void MediaJob::setPhase(Phase p)
{
    m_phase = p;
    switch (p) {
    case Phase::Resolving: emit stateChanged(TaskState::Resolving); break;
    case Phase::Selecting: emit stateChanged(TaskState::Selecting); break;
    case Phase::Downloading: emit stateChanged(TaskState::Downloading); break;
    case Phase::Paused: emit stateChanged(TaskState::Paused); break;
    case Phase::Assembling: emit stateChanged(TaskState::Verifying); break;
    default: break;
    }
}

void MediaJob::start()
{
    switch (m_phase) {
    case Phase::Idle:
    case Phase::Paused:
        break;
    case Phase::Selecting:
        if (m_choice >= 0)
            break;
        return;
    default:
        return;
    }
    if (m_plan) {
        download();
        return;
    }
    setPhase(Phase::Resolving);
    resolve();
}

void MediaJob::pause()
{
    if (m_phase != Phase::Resolving && m_phase != Phase::Downloading && m_phase != Phase::Selecting)
        return;
    ++m_generation;
    if (m_fetcher)
        m_fetcher->stop();
    setPhase(Phase::Paused);
}

void MediaJob::cancel(bool deleteFiles)
{
    ++m_generation;
    if (m_fetcher)
        m_fetcher->stop();
    m_phase = Phase::Cancelled;
    if (deleteFiles) {
        QDir(m_ctx.tempDir).removeRecursively();
        if (m_plan)
            for (const Track &t : m_plan->tracks)
                QFile::remove(outputPath(t.outputName));
    }
}

void MediaJob::setFileWanted(qint32 index, bool wanted)
{
    if (!wanted || m_plan)
        return;
    m_choice = index;
    if (m_phase == Phase::Selecting) {
        setPhase(Phase::Resolving);
        selectionMade(index);
    }
}

void MediaJob::setMaxConnections(int n)
{
    m_maxConnections = std::max(1, n);
    if (m_fetcher)
        m_fetcher->setMaxConnections(m_maxConnections);
}

void MediaJob::fetchText(const QUrl &url, TextHandler onBody)
{
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    for (auto it = m_ctx.spec.headers.cbegin(); it != m_ctx.spec.headers.cend(); ++it)
        req.setRawHeader(it.key().toUtf8(), it.value().toUtf8());
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, onBody = std::move(onBody), gen = m_generation] {
        reply->deleteLater();
        if (gen != m_generation)
            return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || status >= 400) {
            const bool retryable = status == 0 || status >= 500;
            fail(retryable ? TaskError::Kind::Network : TaskError::Kind::Http,
                 QStringLiteral("cannot fetch %1: %2").arg(reply->url().toString(), reply->errorString()), retryable);
            return;
        }
        onBody(reply->readAll(), reply->url());
    });
}

void MediaJob::askSelection(QList<FileEntry> options)
{
    setPhase(Phase::Selecting);
    emit selectionRequired(options);
}

void MediaJob::fail(TaskError::Kind kind, const QString &message, bool retryable)
{
    ++m_generation;
    if (m_fetcher)
        m_fetcher->stop();
    m_phase = Phase::Failed;
    emit failed({kind, message, retryable});
}

void MediaJob::setPlan(Plan plan)
{
    if (plan.fragmentCount() == 0) {
        fail(TaskError::Kind::Protocol, QStringLiteral("stream has no fragments"));
        return;
    }
    if (m_savedCount != plan.fragmentCount())
        m_done.clear();   // playlist changed since the resume blob: start over
    m_plan = std::move(plan);
    for (int i : std::as_const(m_done)) {
        const QFileInfo fi(fragmentPath(i));
        if (fi.exists())
            m_doneBytes.insert(i, fi.size());
        else
            m_done.remove(i);
    }
    qint64 total = -1;
    emit metadataReady(QFileInfo(outputPath(m_plan->tracks.first().outputName)).fileName(), total);
    fetchKeys();
}

void MediaJob::fetchKeys()
{
    QList<QUrl> missing;
    for (const auto &[i, f] : flatten())
        if (f.aes && !m_keys.contains(f.aes->keyUrl) && !missing.contains(f.aes->keyUrl))
            missing.append(f.aes->keyUrl);
    if (missing.isEmpty()) {
        download();
        return;
    }
    const QUrl url = missing.first();
    fetchText(url, [this, url](const QByteArray &body, const QUrl &) {
        if (body.size() != 16) {
            fail(TaskError::Kind::Protocol, QStringLiteral("AES-128 key %1 is %2 bytes, expected 16").arg(url.toString()).arg(body.size()));
            return;
        }
        m_keys.insert(url, body);
        fetchKeys();
    });
}

void MediaJob::download()
{
    setPhase(Phase::Downloading);
    if (!m_fetcher) {
        FragmentFetcher::Options o;
        o.maxConnections = m_maxConnections;
        o.maxAttempts = std::max(1, m_ctx.spec.options.value(QStringLiteral("retries"), 4).toInt());
        o.headers = m_ctx.spec.headers;
        o.bandwidth = m_ctx.bandwidth;
        o.task = m_ctx.id;
        m_fetcher = new FragmentFetcher(m_nam, o, this);
        connect(m_fetcher, &FragmentFetcher::fragmentDone, this, [this](int index, qint64) {
            m_done.insert(index);
            m_doneBytes.insert(index, QFileInfo(fragmentPath(index)).size());
        });
        connect(m_fetcher, &FragmentFetcher::failed, this, [this](const TaskError &e) { fail(e.kind, e.message, e.retryable); });
        connect(m_fetcher, &FragmentFetcher::allDone, this, [this] { if (m_phase == Phase::Downloading) assemble(); });
    }
    m_fetcher->setKeys(m_keys);
    QList<FragmentWork> work;
    for (const auto &[i, f] : flatten())
        if (!m_done.contains(i))
            work.append({i, f, fragmentPath(i)});
    m_speedClock.start();
    m_fetcher->run(work);
}

void MediaJob::assemble()
{
    setPhase(Phase::Assembling);
    QList<std::pair<QString, QStringList>> jobs;
    int index = 0;
    for (const Track &t : m_plan->tracks) {
        QStringList parts;
        const int n = int(t.fragments.size()) + (t.init ? 1 : 0);
        for (int k = 0; k < n; ++k)
            parts << fragmentPath(index++);
        jobs.append({outputPath(t.outputName), parts});
    }
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, gen = m_generation] {
        watcher->deleteLater();
        if (gen != m_generation)
            return;
        const QString err = watcher->result();
        if (!err.isEmpty()) {
            fail(TaskError::Kind::Disk, err);
            return;
        }
        QDir(m_ctx.tempDir).removeRecursively();
        m_phase = Phase::Finished;
        emit finished();
    });
    watcher->setFuture(QtConcurrent::run([jobs] {
        for (const auto &[out, parts] : jobs)
            if (QString err = assembleTrack(out, parts); !err.isEmpty())
                return err;
        return QString();
    }));
}

QList<std::pair<int, Fragment>> MediaJob::flatten() const
{
    QList<std::pair<int, Fragment>> out;
    if (!m_plan)
        return out;
    int i = 0;
    for (const Track &t : m_plan->tracks) {
        if (t.init)
            out.append({i++, *t.init});
        for (const Fragment &f : t.fragments)
            out.append({i++, f});
    }
    return out;
}

QString MediaJob::fragmentPath(int index) const
{
    return QDir(m_ctx.tempDir).filePath(QStringLiteral("f%1").arg(index, 6, 10, QLatin1Char('0')));
}

QString MediaJob::outputPath(const QString &name) const
{
    return QDir(m_ctx.spec.saveDir).filePath(name);
}

QString MediaJob::defaultBaseName() const
{
    if (!m_ctx.spec.fileName.isEmpty())
        return QFileInfo(m_ctx.spec.fileName).completeBaseName();
    const QString stem = QFileInfo(QUrl(m_ctx.spec.source).path()).completeBaseName();
    return stem.isEmpty() ? QStringLiteral("stream-%1").arg(m_ctx.id.value) : stem;
}

TaskProgress MediaJob::progress() const
{
    TaskProgress p;
    const int count = m_plan ? m_plan->fragmentCount() : 0;
    qint64 doneBytes = 0;
    for (qint64 b : m_doneBytes)
        doneBytes += b;
    p.done = doneBytes + (m_fetcher ? m_fetcher->inFlightBytes() : 0);
    if (count > 0 && !m_done.isEmpty())
        p.total = m_done.size() == count ? doneBytes : doneBytes + doneBytes / m_done.size() * (count - m_done.size());
    if (m_phase == Phase::Finished)
        p.total = p.done = doneBytes;
    p.connections = m_fetcher ? m_fetcher->activeCount() : 0;

    if (m_speedClock.isValid() && m_speedClock.elapsed() >= 500) {
        m_speed = (p.done - m_speedLastBytes) * 1000 / m_speedClock.restart();
        m_speedLastBytes = p.done;
    }
    p.downSpeed = m_phase == Phase::Downloading ? std::max<qint64>(0, m_speed) : 0;

    if (count > 0) {
        p.map.cells = std::min(count, kMaxCells);
        p.map.levels = QByteArray(p.map.cells, '\0');
        QList<int> perCell(p.map.cells, 0);
        QList<int> doneCell(p.map.cells, 0);
        for (int i = 0; i < count; ++i) {
            const int cell = int(qint64(i) * p.map.cells / count);
            ++perCell[cell];
            if (m_done.contains(i))
                ++doneCell[cell];
        }
        for (int c = 0; c < p.map.cells; ++c)
            p.map.levels[c] = char(doneCell[c] * 255 / std::max(1, perCell[c]));
    }
    return p;
}

QList<FileEntry> MediaJob::files() const
{
    QList<FileEntry> out;
    if (!m_plan)
        return out;
    int i = 0;
    for (const Track &t : m_plan->tracks) {
        const QFileInfo fi(outputPath(t.outputName));
        FileEntry e;
        e.index = i++;
        e.path = t.outputName;
        if (m_phase == Phase::Finished)
            e.size = e.done = fi.size();
        out.append(e);
    }
    return out;
}

QByteArray MediaJob::saveState() const
{
    QJsonArray done;
    QList<int> sorted(m_done.cbegin(), m_done.cend());
    std::sort(sorted.begin(), sorted.end());
    for (int i : sorted)
        done.append(i);
    QJsonObject o{{QStringLiteral("v"), 1},
                  {QStringLiteral("choice"), m_choice},
                  {QStringLiteral("count"), m_plan ? m_plan->fragmentCount() : m_savedCount},
                  {QStringLiteral("done"), done}};
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

} // namespace hxidm::media
