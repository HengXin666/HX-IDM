#include "RangeServer.h"

#include <QPointer>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTimer>

RangeServer::RangeServer(QByteArray b, QObject *parent) : QObject(parent), body(std::move(b))
{
    server_.listen(QHostAddress::LocalHost, 0);
    connect(&server_, &QTcpServer::newConnection, this, &RangeServer::onConnection);
}

QString RangeServer::url(const QString &path) const
{
    return QStringLiteral("http://127.0.0.1:%1%2").arg(server_.serverPort()).arg(path);
}

qint64 RangeServer::bodyBytesSent() const
{
    qint64 n = 0;
    for (const auto &r : requests)
        n += r.sent;
    return n;
}

void RangeServer::dropConnections()
{
    for (QTcpSocket *sock : server_.findChildren<QTcpSocket *>())
        sock->abort();
}

namespace {

QByteArray header(const QByteArray &head, const char *name)
{
    for (const QByteArray &line : head.split('\n')) {
        const auto colon = line.indexOf(':');
        if (colon > 0 && line.left(colon).trimmed().compare(name, Qt::CaseInsensitive) == 0)
            return line.mid(colon + 1).trimmed();
    }
    return {};
}

} // namespace

void RangeServer::onConnection()
{
    while (QTcpSocket *sock = server_.nextPendingConnection()) {
        auto buffer = std::make_shared<QByteArray>();
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        connect(sock, &QTcpSocket::readyRead, this, [this, sock, buffer] {
            buffer->append(sock->readAll());
            const auto end = buffer->indexOf("\r\n\r\n");
            if (end < 0 || sock->property("answered").toBool())
                return;
            sock->setProperty("answered", true);
            const QByteArray head = buffer->left(end);
            const qint64 size = body.size();
            qint64 first = 0, last = size - 1;
            int status = 200;
            static const QRegularExpression re(QStringLiteral(R"(bytes=(\d+)-(\d*))"));
            const auto m = re.match(QString::fromLatin1(header(head, "Range")));
            const QByteArray ifRange = header(head, "If-Range");
            const qint64 begin = m.hasMatch() ? m.captured(1).toLongLong() : -1;
            if (ranges && m.hasMatch() && (ifRange.isEmpty() || ifRange == etag)) {
                first = begin;
                if (!m.captured(2).isEmpty())
                    last = std::min(last, m.captured(2).toLongLong());
                status = first < size ? 206 : 416;
            }
            if (failStatus)
                status = failStatus;
            QByteArray resp = "HTTP/1.1 " + QByteArray::number(status) + " X\r\nConnection: close\r\n";
            if (!etag.isEmpty())
                resp += "ETag: " + etag + "\r\n";
            if (ranges)
                resp += "Accept-Ranges: bytes\r\n";
            if (!contentDisposition.isEmpty())
                resp += "Content-Disposition: " + contentDisposition + "\r\n";
            qint64 len = last - first + 1;
            if (status == 206)
                resp += "Content-Range: bytes " + QByteArray::number(first) + '-' + QByteArray::number(last) + '/'
                        + QByteArray::number(size) + "\r\n";
            if (status == 416)
                resp += "Content-Range: bytes */" + QByteArray::number(size) + "\r\n";
            if (status != 200 && status != 206)
                len = 0;
            resp += "Content-Length: " + QByteArray::number(len) + "\r\n\r\n";
            sock->write(resp);
            requests.append(Request{begin, 0, status});
            const int idx = int(requests.size()) - 1;
            const qint64 rate = rateFor ? rateFor(begin) : 0;
            const int tickMs = rate > 0 && burstMs > 0 ? burstMs : 20;
            auto offset = std::make_shared<qint64>(first);
            const qint64 stop = first + len;
            if (begin == stallOnceAt) {
                stallOnceAt = -2;
                return;   // a CDN connection that stops sending and never closes
            }
            auto *timer = new QTimer(sock);
            QPointer<QTcpSocket> guard(sock);
            connect(timer, &QTimer::timeout, sock, [this, guard, timer, offset, stop, rate, idx, tickMs] {
                if (!guard || guard->state() != QAbstractSocket::ConnectedState)
                    return timer->stop();
                if (guard->bytesToWrite() > std::max<qint64>(256 * 1024, rate * tickMs / 1000))
                    return;
                const qint64 chunk = std::min(stop - *offset, rate > 0 ? std::max<qint64>(1, rate * tickMs / 1000) : 256 * 1024);
                if (chunk > 0) {
                    guard->write(body.constData() + *offset, chunk);
                    *offset += chunk;
                    requests[idx].sent += chunk;
                }
                if (*offset >= stop) {
                    timer->stop();
                    guard->disconnectFromHost();
                }
            });
            timer->start(rate > 0 ? tickMs : 0);
        });
    }
}
