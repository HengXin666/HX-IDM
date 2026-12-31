// Parallel fragment downloader shared by the HLS and DASH jobs: N concurrent GETs over one
// QNetworkAccessManager, per-fragment retries with backoff, bandwidth tokens, AES-128 decrypt,
// atomic write (<out>.part -> <out>). Lives on the job's thread.
#pragma once

#include "MediaPlan.h"

#include <hxidm/types.h>

#include <QHash>
#include <QObject>
#include <QPointer>

class QNetworkAccessManager;
class QNetworkReply;

namespace hxidm {
class Bandwidth;
}

namespace hxidm::media {

struct FragmentWork {
    int index = 0;        // plan-wide fragment index
    Fragment fragment;
    QString outPath;
};

class FragmentFetcher : public QObject {
    Q_OBJECT
public:
    struct Options {
        int maxConnections = 8;
        int maxAttempts = 4;
        QHash<QString, QString> headers;
        Bandwidth *bandwidth = nullptr;
        TaskId task;
    };

    FragmentFetcher(QNetworkAccessManager *nam, Options options, QObject *parent = nullptr);
    ~FragmentFetcher() override;

    void setKeys(QHash<QUrl, QByteArray> keys) { m_keys = std::move(keys); }
    void run(QList<FragmentWork> work);
    void stop();                          // aborts in-flight requests; queued work is dropped
    void setMaxConnections(int n);

    int activeCount() const { return int(m_active.size()); }
    qint64 inFlightBytes() const;

signals:
    void fragmentDone(int index, qint64 bytes);
    void failed(hxidm::TaskError error);
    void allDone();

private:
    struct Active {
        FragmentWork work;
        QPointer<QNetworkReply> reply;
        QByteArray body;
        int attempt = 1;
        bool draining = false;
    };

    void pump();
    void launch(FragmentWork work, int attempt);
    void drain(Active *a);
    void complete(Active *a);
    void retryOrFail(Active *a, const QString &why, bool retryable);
    std::optional<QString> store(const Active &a);

    QNetworkAccessManager *m_nam;
    Options m_opt;
    QHash<QUrl, QByteArray> m_keys;
    QList<FragmentWork> m_queue;
    QList<Active *> m_active;
    int m_pendingRetries = 0;
    bool m_stopped = false;
    quint64 m_generation = 0;
};

} // namespace hxidm::media
