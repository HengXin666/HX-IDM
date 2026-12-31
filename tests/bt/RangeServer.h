// Minimal HTTP/1.1 file server on 127.0.0.1 with keep-alive and single "Range: bytes=a-b" support,
// enough for libtorrent's BEP 19 web seed client and QNetworkAccessManager.
#pragma once

#include <QHash>
#include <QTcpServer>

class RangeServer : public QObject {
    Q_OBJECT
public:
    explicit RangeServer(QObject *parent = nullptr);
    void serve(const QString &urlPath, const QString &filePath) { m_files.insert(urlPath, filePath); }
    QString url(const QString &urlPath) const;
    int rangeRequests() const { return m_rangeRequests; }

private:
    void onConnection();
    void handle(QTcpSocket *socket);

    QHash<QString, QString> m_files;
    QHash<QTcpSocket *, QByteArray> m_buffers;   // declared before m_server: sockets die first
    QTcpServer m_server;
    int m_rangeRequests = 0;
};
