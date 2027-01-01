// Shared job for fragment-based streams. Subclasses (HLS, DASH) only resolve a Plan; this class owns the
// phase machine, key fetch, fragment download, resume blob, progress map and final assembly.
#pragma once

#include "FragmentFetcher.h"
#include "MediaPlan.h"

#include <hxidm/engine.h>

#include <QElapsedTimer>
#include <QSet>
#include <functional>

class QNetworkAccessManager;

namespace hxidm::media {

class MediaJob : public Job {
    Q_OBJECT
public:
    enum class Phase : std::uint8_t { Idle, Resolving, Selecting, Downloading, Paused, Assembling, Finished, Failed, Cancelled };

    explicit MediaJob(const JobContext &ctx, QObject *parent = nullptr);
    ~MediaJob() override;

    void start() final;
    void pause() final;
    void cancel(bool deleteFiles) final;
    TaskProgress progress() const final;
    QList<FileEntry> files() const override;
    void setFileWanted(qint32 index, bool wanted) override;
    void setMaxConnections(int n) final;
    QByteArray saveState() const final;

    Phase phase() const { return m_phase; }

protected:
    // Subclass contract: fetch and parse, then call setPlan(), askSelection() or fail().
    virtual void resolve() = 0;
    virtual void selectionMade(int index) { Q_UNUSED(index) }

    using TextHandler = std::function<void(const QByteArray &body, const QUrl &finalUrl)>;
    void fetchText(const QUrl &url, TextHandler onBody);
    void setPlan(Plan plan);
    void askSelection(QList<FileEntry> options);
    void fail(TaskError::Kind kind, const QString &message, bool retryable = false);

    const JobContext &context() const { return m_ctx; }
    int choice() const { return m_choice; }          // selected variant, -1 = none yet
    QString outputPath(const QString &name) const;
    QString defaultBaseName() const;                // spec.fileName stem or url stem

private:
    void setPhase(Phase p);
    void fetchKeys();
    void download();
    void assemble();
    QString fragmentPath(int index) const;
    QList<std::pair<int, Fragment>> flatten() const;

    JobContext m_ctx;
    QNetworkAccessManager *m_nam;
    FragmentFetcher *m_fetcher = nullptr;
    Phase m_phase = Phase::Idle;
    quint64 m_generation = 0;
    std::optional<Plan> m_plan;
    QHash<QUrl, QByteArray> m_keys;
    QSet<int> m_done;
    QHash<int, qint64> m_doneBytes;
    int m_choice = -1;
    int m_maxConnections = 8;
    int m_savedCount = -1;            // fragment count from the resume blob, -1 = fresh
    mutable QElapsedTimer m_speedClock;
    mutable qint64 m_speedLastBytes = 0;
    mutable qint64 m_speed = 0;
};

} // namespace hxidm::media
