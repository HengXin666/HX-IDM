// Tiny HTTP/1.1 server on 127.0.0.1 for plugin tests: fixed routes, records every request.
#pragma once

#include <QHash>
#include <QTcpServer>
#include <QTcpSocket>

struct TestRoute {
    int status = 200;
    QByteArray contentType = "text/html; charset=utf-8";
    QByteArray body;
    QByteArray requiredCookie;   // non-empty: 403 unless the Cookie header equals it
};

struct TestRequest {
    QByteArray method;
    QByteArray target;           // path + query
    QHash<QByteArray, QByteArray> headers;   // lower-case names
};

class TestHttpServer : public QTcpServer {
public:
    TestHttpServer()
    {
        listen(QHostAddress::LocalHost, 0);
        connect(this, &QTcpServer::pendingConnectionAvailable, this, [this] {
            while (QTcpSocket *s = nextPendingConnection())
                serve(s);
        });
    }
    QString url(const QString &path) const { return QStringLiteral("http://127.0.0.1:%1%2").arg(serverPort()).arg(path); }
    void route(const QByteArray &path, TestRoute r) { m_routes.insert(path, std::move(r)); }
    QList<TestRequest> requests;

private:
    void serve(QTcpSocket *s)
    {
        connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        connect(s, &QTcpSocket::readyRead, s, [this, s] {
            QByteArray &buf = m_buffers[s];
            buf += s->readAll();
            if (!buf.contains("\r\n\r\n"))
                return;
            respond(s, parse(buf));
            m_buffers.remove(s);
        });
    }
    static TestRequest parse(const QByteArray &raw)
    {
        TestRequest req;
        const QList<QByteArray> lines = raw.left(raw.indexOf("\r\n\r\n")).split('\n');
        const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
        req.method = first.value(0);
        req.target = first.value(1);
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const qsizetype colon = lines[i].indexOf(':');
            if (colon > 0)
                req.headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
        }
        return req;
    }
    void respond(QTcpSocket *s, const TestRequest &req)
    {
        requests << req;
        const QByteArray path = req.target.left(req.target.indexOf('?') < 0 ? req.target.size() : req.target.indexOf('?'));
        TestRoute r = m_routes.value(path, TestRoute{404, "text/plain", "not found", {}});
        if (!r.requiredCookie.isEmpty() && req.headers.value("cookie") != r.requiredCookie)
            r = TestRoute{403, "text/plain", "forbidden", {}};
        s->write("HTTP/1.1 " + QByteArray::number(r.status) + " X\r\nContent-Type: " + r.contentType
                 + "\r\nContent-Length: " + QByteArray::number(r.body.size()) + "\r\nConnection: close\r\n\r\n" + r.body);
        s->disconnectFromHost();
    }
    QHash<QByteArray, TestRoute> m_routes;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};
