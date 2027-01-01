// A real HTTP/1.1 file server for the http engine tests: Range, If-Range, ETag, Content-Disposition,
// per-request throttling. Runs on the test's event loop; one response per connection (Connection: close).
#pragma once

#include <QByteArray>
#include <QList>
#include <QTcpServer>
#include <functional>

class RangeServer : public QObject {
    Q_OBJECT
public:
    struct Request {
        qint64 begin = -1;     // -1: no Range header
        qint64 sent = 0;       // body bytes written
        int status = 0;
    };

    explicit RangeServer(QByteArray body, QObject *parent = nullptr);

    QByteArray body;
    QByteArray etag = "\"v1\"";
    bool ranges = true;
    int failStatus = 0;                                 // answer every request with this status when set
    QByteArray contentDisposition;
    std::function<qint64(qint64 begin)> rateFor;        // bytes/s for a request starting at begin; 0 = unlimited
    qint64 stallOnceAt = -2;                            // the first request for this begin gets headers, then silence
    int burstMs = 0;                                    // with rateFor: send a burst every burstMs, silence between
    QList<Request> requests;

    QString url(const QString &path = QStringLiteral("/file.bin")) const;
    qint64 bodyBytesSent() const;
    void dropConnections();   // aborts every open response mid-body, as a CDN revoking a signed link does

private:
    void onConnection();
    QTcpServer server_;
};
