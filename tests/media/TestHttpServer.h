// Minimal HTTP/1.1 server for tests: static routes with Range support, custom handlers, deferred replies,
// request log. One request per connection (Connection: close).
#pragma once

#include <QHash>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <functional>
#include <optional>

struct TestRequest {
    QByteArray method;
    QString path;
    QHash<QByteArray, QByteArray> headers;   // lower-case names
    QByteArray body;
};

struct TestResponse {
    int status = 200;
    QByteArray body;
    QHash<QByteArray, QByteArray> headers;
};

class TestHttpServer : public QObject {
public:
    using Handler = std::function<std::optional<TestResponse>(const TestRequest &)>;   // nullopt = hold

    TestHttpServer()
    {
        QObject::connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = m_server.nextPendingConnection())
                accept(s);
        });
        m_server.listen(QHostAddress::LocalHost, 0);
    }

    QString url(const QString &path) const { return QStringLiteral("http://127.0.0.1:%1%2").arg(m_server.serverPort()).arg(path); }
    void route(const QString &path, QByteArray body, QByteArray type = "application/octet-stream")
    {
        m_static.insert(path, {std::move(body), std::move(type)});
    }
    void setHandler(Handler h) { m_handler = std::move(h); }
    int hits(const QString &path) const { return m_hits.value(path); }
    const QList<TestRequest> &requests() const { return m_requests; }
    void releaseHeld()
    {
        const auto held = std::exchange(m_held, {});
        for (const auto &[sock, req] : held)
            if (sock)
                respond(sock, staticResponse(req));
    }

private:
    void accept(QTcpSocket *s)
    {
        auto *buf = new QByteArray;
        QObject::connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        QObject::connect(s, &QObject::destroyed, [buf] { delete buf; });
        QObject::connect(s, &QTcpSocket::readyRead, this, [this, s, buf] {
            buf->append(s->readAll());
            const qsizetype end = buf->indexOf("\r\n\r\n");
            if (end < 0)
                return;
            TestRequest r;
            const QList<QByteArray> lines = buf->left(end).split('\n');
            const QList<QByteArray> first = lines.first().trimmed().split(' ');
            r.method = first.value(0);
            r.path = QString::fromUtf8(first.value(1)).section(u'?', 0, 0);
            for (qsizetype i = 1; i < lines.size(); ++i) {
                const qsizetype c = lines[i].indexOf(':');
                if (c > 0)
                    r.headers.insert(lines[i].left(c).trimmed().toLower(), lines[i].mid(c + 1).trimmed());
            }
            const qint64 len = r.headers.value("content-length").toLongLong();
            if (buf->size() < end + 4 + len)
                return;
            r.body = buf->mid(end + 4, len);
            buf->clear();
            m_requests.append(r);
            ++m_hits[r.path];
            std::optional<TestResponse> resp = m_handler ? m_handler(r) : staticResponse(r);
            if (resp)
                respond(s, *resp);
            else
                m_held.append({QPointer<QTcpSocket>(s), r});
        });
    }

    TestResponse staticResponse(const TestRequest &r) const
    {
        const auto it = m_static.constFind(r.path);
        if (it == m_static.cend())
            return {404, "not found", {}};
        TestResponse resp{200, it->first, {{"Content-Type", it->second}}};
        const QByteArray range = r.headers.value("range");
        if (range.startsWith("bytes=")) {
            const QList<QByteArray> p = range.mid(6).split('-');
            const qint64 a = p.value(0).toLongLong();
            const qint64 b = p.value(1).isEmpty() ? it->first.size() - 1 : p.value(1).toLongLong();
            resp.status = 206;
            resp.body = it->first.mid(a, b - a + 1);
            resp.headers.insert("Content-Range", QByteArray("bytes ") + QByteArray::number(a) + '-' + QByteArray::number(b) + '/'
                                                     + QByteArray::number(it->first.size()));
        }
        return resp;
    }

    static void respond(QTcpSocket *s, const TestResponse &r)
    {
        QByteArray out = "HTTP/1.1 " + QByteArray::number(r.status) + (r.status < 300 ? " OK" : " ERR") + "\r\n";
        for (auto it = r.headers.cbegin(); it != r.headers.cend(); ++it)
            out += it.key() + ": " + it.value() + "\r\n";
        out += "Content-Length: " + QByteArray::number(r.body.size()) + "\r\nConnection: close\r\n\r\n" + r.body;
        s->write(out);
        s->disconnectFromHost();
    }

public:
    TestResponse serveStatic(const TestRequest &r) const { return staticResponse(r); }

private:
    QTcpServer m_server;
    QHash<QString, std::pair<QByteArray, QByteArray>> m_static;
    Handler m_handler;
    QHash<QString, int> m_hits;
    QList<TestRequest> m_requests;
    QList<std::pair<QPointer<QTcpSocket>, TestRequest>> m_held;
};
