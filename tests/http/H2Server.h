// An HTTPS file server that speaks HTTP/2 (ALPN h2, http/1.1) like a CDN does, behind a TCP proxy that throttles
// every accepted TCP connection on its own and counts them. Many streams multiplexed onto one connection share
// that connection's rate, exactly like a CDN that limits per connection (QQ 闪传 multimedia.qfile.qq.com, #24).
#pragma once

#include <QByteArray>
#include <QHttpServer>
#include <QSslServer>
#include <QTcpServer>
#include <memory>

class ThrottleProxy : public QObject {
    Q_OBJECT
public:
    ThrottleProxy(quint16 backendPort, qint64 bytesPerSecondPerConnection, QObject *parent = nullptr);
    quint16 port() const { return server_.serverPort(); }
    int accepted = 0;   // TCP connections opened by the client
    int open = 0;       // open now
    int peakOpen = 0;   // most open at once

private:
    void onConnection();
    QTcpServer server_;
    quint16 backendPort_;
    qint64 rate_;
};

class H2Server : public QObject {
    Q_OBJECT
public:
    // rate = bytes/s per TCP connection as seen by the client; 0 = unlimited
    explicit H2Server(QByteArray body, qint64 rate, QObject *parent = nullptr);
    bool ok() const { return ok_; }
    QString url() const;
    static QString caFile();   // the test CA (self-signed cert for 127.0.0.1)

    QByteArray body;
    int requests = 0;
    std::unique_ptr<ThrottleProxy> proxy;

private:
    QHttpServer http_;
    QSslServer *tls_ = nullptr;
    bool ok_ = false;
};
