#include "nativehost.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QtEndian>
#include <cstdio>

namespace hxidm::api {

namespace {
QByteArray lengthPrefix(quint32 n)
{
    QByteArray b(4, Qt::Uninitialized);
    qToUnaligned<quint32>(n, b.data());   // native endianness, per the native messaging spec
    return b;
}

bool readExact(QIODevice &in, char *dst, qint64 n)
{
    qint64 got = 0;
    while (got < n) {
        const qint64 r = in.read(dst + got, n - got);
        if (r < 0)
            return false;
        if (r == 0 && !in.waitForReadyRead(-1))   // QFile/QBuffer: 0 bytes = EOF
            return false;
        got += r;
    }
    return true;
}

QJsonObject failure(const QString &message) { return {{"ok", false}, {"error", message}}; }
} // namespace

QByteArray encodeNativeMessage(const QJsonObject &message)
{
    const QByteArray json = QJsonDocument(message).toJson(QJsonDocument::Compact);
    return lengthPrefix(quint32(json.size())) + json;
}

std::optional<QJsonObject> NativeMessageReader::next()
{
    if (failed() || m_buffer.size() < 4)
        return std::nullopt;
    const quint32 len = qFromUnaligned<quint32>(m_buffer.constData());
    if (len > kMaxNativeMessage) {
        m_error = QStringLiteral("message too large: %1 bytes").arg(len);
        return std::nullopt;
    }
    if (m_buffer.size() < qsizetype(4 + len))
        return std::nullopt;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(m_buffer.mid(4, len), &err);
    m_buffer.remove(0, 4 + len);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        m_error = QStringLiteral("bad JSON: %1").arg(err.errorString());
        return std::nullopt;
    }
    return doc.object();
}

int runNativeHost(QIODevice &in, QIODevice &out, const NativeHandler &handler)
{
    for (;;) {
        char header[4];
        if (!readExact(in, header, 4))
            return 0;
        const quint32 len = qFromUnaligned<quint32>(header);
        if (len > kMaxNativeMessage)
            return 1;
        QByteArray payload(qsizetype(len), Qt::Uninitialized);
        if (!readExact(in, payload.data(), len))
            return 1;
        NativeMessageReader reader;
        reader.append(QByteArray(header, 4) + payload);
        const auto msg = reader.next();
        QJsonObject reply = msg ? handler(*msg) : failure(reader.error());
        if (msg && msg->contains("id"))
            reply.insert("id", msg->value("id"));
        QByteArray frame = encodeNativeMessage(reply);
        if (frame.size() - 4 > qsizetype(kMaxNativeReply))
            frame = encodeNativeMessage(failure(QStringLiteral("reply too large")));
        out.write(frame);
        if (auto *file = qobject_cast<QFile *>(&out))
            file->flush();
    }
}

NativeHandler restForwardingHandler(const ApiClient &client)
{
    return [client](const QJsonObject &msg) -> QJsonObject {
        const QString type = msg.value("type").toString();
        if (type == QLatin1String("ping")) {
            const auto r = client.get(QStringLiteral("/api/v1/info"));
            if (!r.ok())
                return QJsonObject{{"ok", false}, {"host", true}, {"error", r.message()}};
            return {{"ok", true}, {"host", true}, {"server", r.json().object()}};
        }
        if (type == QLatin1String("add")) {
            QJsonObject body = msg;
            body.remove("type");
            body.remove("id");
            const auto r = client.post(QStringLiteral("/api/v1/tasks"), body);
            if (!r.ok())
                return failure(r.message());
            return {{"ok", true}, {"tasks", r.json().object().value("tasks")}};
        }
        return failure(QStringLiteral("unknown message type: %1").arg(type));
    };
}

bool isNativeMessagingLaunch(const QStringList &args)
{
    const QStringList rest = args.mid(1);
    if (rest.contains(QStringLiteral("--native-messaging")))
        return true;
    if (!rest.isEmpty() && rest.first().startsWith(QLatin1String("chrome-extension://")))
        return true;
    return rest.size() == 2 && rest[0].endsWith(QLatin1String(".json")) && rest[1].contains(u'@');
}

int runNativeMessagingHost(const ApiClient &client)
{
    QFile in, out;
    if (!in.open(stdin, QIODevice::ReadOnly | QIODevice::Unbuffered)
        || !out.open(stdout, QIODevice::WriteOnly | QIODevice::Unbuffered))
        return 1;
    return runNativeHost(in, out, restForwardingHandler(client));
}

} // namespace hxidm::api
