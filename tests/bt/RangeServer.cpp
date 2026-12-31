#include "RangeServer.h"

#include <QFile>
#include <QRegularExpression>
#include <QTcpSocket>

RangeServer::RangeServer(QObject *parent)
    : QObject(parent)
{
    m_server.listen(QHostAddress::LocalHost, 0);
    connect(&m_server, &QTcpServer::newConnection, this, &RangeServer::onConnection);
}

QString RangeServer::url(const QString &urlPath) const
{
    return QStringLiteral("http://127.0.0.1:%1%2").arg(m_server.serverPort()).arg(urlPath);
}

void RangeServer::onConnection()
{
    while (QTcpSocket *s = m_server.nextPendingConnection()) {
        connect(s, &QTcpSocket::readyRead, this, [this, s] { handle(s); });
        connect(s, &QTcpSocket::disconnected, this, [this, s] {
            m_buffers.remove(s);
            s->deleteLater();
        });
    }
}

void RangeServer::handle(QTcpSocket *socket)
{
    QByteArray &buf = m_buffers[socket];
    buf += socket->readAll();
    for (qsizetype end = buf.indexOf("\r\n\r\n"); end >= 0; end = buf.indexOf("\r\n\r\n")) {
        const QList<QByteArray> lines = buf.left(end).split('\n');
        buf.remove(0, end + 4);
        const QList<QByteArray> request = lines.value(0).trimmed().split(' ');
        const QString path = QString::fromUtf8(request.value(1)).section(QLatin1Char('?'), 0, 0);
        QFile f(m_files.value(path));
        if (!f.open(QIODevice::ReadOnly)) {
            socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
            continue;
        }
        const qint64 size = f.size();
        qint64 first = 0;
        qint64 last = size - 1;
        bool ranged = false;
        static const QRegularExpression rangeRe(QStringLiteral("^range:\\s*bytes=(\\d+)-(\\d*)"),
                                                QRegularExpression::CaseInsensitiveOption);
        for (const QByteArray &line : lines) {
            const auto m = rangeRe.match(QString::fromLatin1(line.trimmed()));
            if (m.hasMatch()) {
                ranged = true;
                first = m.captured(1).toLongLong();
                if (!m.captured(2).isEmpty())
                    last = std::min(size - 1, m.captured(2).toLongLong());
            }
        }
        f.seek(first);
        const QByteArray body = f.read(last - first + 1);
        QByteArray head = ranged ? QByteArray("HTTP/1.1 206 Partial Content\r\n") : QByteArray("HTTP/1.1 200 OK\r\n");
        if (ranged) {
            ++m_rangeRequests;
            head += "Content-Range: bytes " + QByteArray::number(first) + '-' + QByteArray::number(last) + '/'
                    + QByteArray::number(size) + "\r\n";
        }
        head += "Content-Type: application/octet-stream\r\nContent-Length: " + QByteArray::number(body.size())
                + "\r\nConnection: keep-alive\r\n\r\n";
        socket->write(head + (request.value(0) == "HEAD" ? QByteArray() : body));
    }
}
