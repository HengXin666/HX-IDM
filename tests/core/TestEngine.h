// In-test engine for tst_taskmanager: "test://" sources, timer-driven progress through the real Bandwidth,
// scripted failures and file selection; plus a resolver, an accelerator and a recording hook.
#pragma once

#include <hxidm/services.h>

#include <QTimer>

namespace hxidm::test {

using namespace hxidm;

struct EngineStats {
    int created = 0;
    int running = 0;
    int maxRunning = 0;
    QHash<QString, int> failuresLeft;   // by source
    QList<QByteArray> resumes;          // resume blob each job was created with
    QList<QPair<int, bool>> wantedCalls;
    QList<bool> cancels;
    qint64 chunk = 100;
};

class TestJob : public Job {
public:
    TestJob(const JobContext &ctx, EngineStats &stats) : m_ctx(ctx), m_stats(stats)
    {
        m_done = ctx.resumeState.toLongLong();
        m_total = ctx.spec.options.value("size", 1000).toLongLong();
        m_timer.setInterval(ctx.spec.options.value("stepMs", 5).toInt());
        connect(&m_timer, &QTimer::timeout, this, &TestJob::step);
    }
    ~TestJob() override { setRunning(false); }

    void start() override
    {
        if (m_ctx.spec.options.value("select").toBool() && !m_asked) {
            m_asked = true;
            emit selectionRequired({FileEntry{0, "a.txt", 10}, FileEntry{1, "b.txt", 20}});
            return;
        }
        if (!m_timer.isActive()) {
            m_timer.start();
            setRunning(true);
        }
    }
    void pause() override { stop(); }
    void cancel(bool deleteFiles) override
    {
        stop();
        m_stats.cancels.append(deleteFiles);
    }
    TaskProgress progress() const override
    {
        TaskProgress p;
        p.total = m_total;
        p.done = m_done;
        return p;
    }
    void setFileWanted(qint32 index, bool wanted) override { m_stats.wantedCalls.append({index, wanted}); }
    QByteArray saveState() const override { return QByteArray::number(m_done); }

private:
    void stop()
    {
        m_timer.stop();
        setRunning(false);
    }
    void setRunning(bool on)
    {
        if (on == m_running)
            return;
        m_running = on;
        m_stats.running += on ? 1 : -1;
        m_stats.maxRunning = std::max(m_stats.maxRunning, m_stats.running);
    }
    void step()
    {
        m_done += m_ctx.bandwidth->acquire(m_ctx.id, std::min(m_stats.chunk, m_total - m_done));
        int &fails = m_stats.failuresLeft[m_ctx.spec.source];
        if (fails > 0 && m_done * 2 >= m_total) {
            --fails;
            stop();
            emit failed({TaskError::Kind::Network, "boom", m_ctx.spec.options.value("retryable", true).toBool()});
            return;
        }
        if (m_done >= m_total) {
            stop();
            emit finished();
        }
    }

    JobContext m_ctx;
    EngineStats &m_stats;
    QTimer m_timer;
    qint64 m_done = 0;
    qint64 m_total = 0;
    bool m_asked = false;
    bool m_running = false;
};

class TestEngine : public Engine {
public:
    EngineStats stats;
    QString id() const override { return "test"; }
    QStringList schemes() const override { return {"test"}; }
    int score(const TaskSpec &s) const override { return s.source.startsWith("test://") ? 10 : 0; }
    std::unique_ptr<Job> createJob(const JobContext &ctx) override
    {
        ++stats.created;
        stats.resumes.append(ctx.resumeState);
        return std::make_unique<TestJob>(ctx, stats);
    }
};

class PageResolver : public Resolver {
public:
    QList<ResolvedItem> items;
    QString id() const override { return "page"; }
    QString name() const override { return "Page"; }
    bool matches(const QUrl &u) const override { return u.host() == "page.test"; }
    QFuture<ResolveResult> resolve(const QUrl &, const QHash<QString, QString> &) override
    {
        return QtFuture::makeReadyValueFuture(ResolveResult{items, {}, false});
    }
};

class MirrorAccelerator : public Accelerator {
public:
    explicit MirrorAccelerator(int p) : m_priority(p) {}
    QString id() const override { return QStringLiteral("acc%1").arg(m_priority); }
    int priority() const override { return m_priority; }
    bool applies(const TaskSpec &s) const override { return s.source.startsWith("test://cdn"); }
    QFuture<TaskSpec> accelerate(TaskSpec s) override
    {
        s.mirrors.append(id());
        s.queue = "hijacked";
        return QtFuture::makeReadyValueFuture(s);
    }

private:
    int m_priority;
};

class RecordingHook : public Hook {
public:
    QList<TaskEvent::Kind> kinds;
    QString id() const override { return "rec"; }
    void onEvent(const TaskEvent &e) override { kinds.append(e.kind); }
};

inline TaskSpec spec(const QString &source, qint64 size = 500)
{
    TaskSpec s;
    s.source = source;
    s.saveDir = "/tmp";
    s.options.insert("size", size);
    return s;
}


} // namespace hxidm::test
