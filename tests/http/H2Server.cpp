#include "H2Server.h"

#include <QFile>
#include <QHttpHeaders>
#include <QHttpServerRequest>
#include <QHttpServerResponse>
#include <QPointer>
#include <QRegularExpression>
#include <QSslConfiguration>
#include <QSslKey>
#include <QTcpSocket>
#include <QTimer>

namespace {
constexpr int kTickMs = 10;
}

ThrottleProxy::ThrottleProxy(quint16 backendPort, qint64 rate, QObject *parent)
    : QObject(parent), backendPort_(backendPort), rate_(rate)
{
    server_.listen(QHostAddress::LocalHost, 0);
    connect(&server_, &QTcpServer::newConnection, this, &ThrottleProxy::onConnection);
}

void ThrottleProxy::onConnection()
{
    while (QTcpSocket *client = server_.nextPendingConnection()) {
        ++accepted;
        peakOpen = std::max(peakOpen, ++open);
        auto *backend = new QTcpSocket(client);
        backend->setReadBufferSize(64 * 1024);   // TCP back-pressure: the server cannot run ahead of the throttle
        QPointer<QTcpSocket> c(client), b(backend);
        auto closed = std::make_shared<bool>(false);
        auto finish = [this, c, closed] {
            if (*closed)
                return;
            *closed = true;
            --open;
            if (c)
                c->disconnectFromHost();
        };
        connect(client, &QTcpSocket::readyRead, backend, [c, b] {
            if (c && b)
                b->write(c->readAll());
        });
        connect(client, &QTcpSocket::disconnected, this, [b, finish] {
            finish();
            if (b)
                b->abort();
        });
        connect(client, &QTcpSocket::disconnected, client, &QObject::deleteLater);
        auto *timer = new QTimer(client);
        connect(timer, &QTimer::timeout, client, [this, c, b, finish] {
            if (!c || !b)
                return;
            if (b->isOpen() && c->bytesToWrite() < 64 * 1024) {
                const qint64 quota = rate_ > 0 ? std::max<qint64>(1, rate_ * kTickMs / 1000) : 1 << 20;
                const QByteArray chunk = b->read(quota);
                if (!chunk.isEmpty())
                    c->write(chunk);
            }
            if (b->state() == QAbstractSocket::UnconnectedState && (!b->isOpen() || b->bytesAvailable() == 0))
                finish();
        });
        timer->start(kTickMs);
        backend->connectToHost(QHostAddress::LocalHost, backendPort_);
        b->write(client->readAll());
    }
}

QString H2Server::caFile() { return QStringLiteral(HXIDM_TEST_TLS_DIR "/cert.pem"); }

H2Server::H2Server(QByteArray b, qint64 rate, QObject *parent) : QObject(parent), body(std::move(b))
{
    QFile certFile(caFile()), keyFile(QStringLiteral(HXIDM_TEST_TLS_DIR "/key.pem"));
    if (!certFile.open(QIODevice::ReadOnly) || !keyFile.open(QIODevice::ReadOnly))
        return;
    QSslConfiguration conf = QSslConfiguration::defaultConfiguration();
    conf.setLocalCertificate(QSslCertificate(&certFile, QSsl::Pem));
    conf.setPrivateKey(QSslKey(&keyFile, QSsl::Ec, QSsl::Pem));
    conf.setPeerVerifyMode(QSslSocket::VerifyNone);
    conf.setAllowedNextProtocols({QSslConfiguration::ALPNProtocolHTTP2, QSslConfiguration::NextProtocolHttp1_1});
    tls_ = new QSslServer(this);
    tls_->setSslConfiguration(conf);
    http_.route(QStringLiteral("/file.bin"), [this](const QHttpServerRequest &req) {
        ++requests;
        static const QRegularExpression re(QStringLiteral(R"(bytes=(\d+)-(\d*))"));
        const auto m = re.match(QString::fromLatin1(req.value("Range")));
        const qint64 size = body.size();
        QHttpHeaders h;
        h.append(QHttpHeaders::WellKnownHeader::AcceptRanges, "bytes");
        h.append(QHttpHeaders::WellKnownHeader::ETag, "\"h2\"");
        h.append(QHttpHeaders::WellKnownHeader::ContentType, "application/octet-stream");
        if (!m.hasMatch()) {
            QHttpServerResponse r("application/octet-stream", body, QHttpServerResponse::StatusCode::Ok);
            r.setHeaders(std::move(h));
            return r;
        }
        const qint64 first = m.captured(1).toLongLong();
        const qint64 last = m.captured(2).isEmpty() ? size - 1 : std::min(size - 1, m.captured(2).toLongLong());
        h.append(QHttpHeaders::WellKnownHeader::ContentRange,
                 "bytes " + QByteArray::number(first) + '-' + QByteArray::number(last) + '/' + QByteArray::number(size));
        QHttpServerResponse r("application/octet-stream", body.mid(first, last - first + 1),
                              QHttpServerResponse::StatusCode::PartialContent);
        r.setHeaders(std::move(h));
        return r;
    });
    if (!tls_->listen(QHostAddress::LocalHost, 0) || !http_.bind(tls_))
        return;
    proxy = std::make_unique<ThrottleProxy>(tls_->serverPort(), rate);
    ok_ = true;
}

QString H2Server::url() const
{
    return QStringLiteral("https://127.0.0.1:%1/file.bin").arg(proxy ? proxy->port() : 0);
}
