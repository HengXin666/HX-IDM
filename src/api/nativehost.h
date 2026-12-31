// Browser native messaging host (host name org.hx.idm). The app runs it when started with --native-messaging:
//   return hxidm::api::runNativeMessagingHost(ApiClient(url, token));
// Framing: 4-byte native-endian length + UTF-8 JSON, both directions (Chrome / Firefox spec).
// Messages: {type:"ping"} | {type:"add", url|urls, referer, cookie, userAgent, fileName, saveDir, headers}
// Replies echo the request's "id" and carry ok:true|false.
#pragma once

#include "apiclient.h"

#include <QIODevice>
#include <QJsonObject>
#include <functional>
#include <optional>

namespace hxidm::api {

constexpr quint32 kMaxNativeMessage = 64u * 1024 * 1024;   // browser -> host
constexpr quint32 kMaxNativeReply = 1024u * 1024;          // host -> browser (Chrome limit)

QByteArray encodeNativeMessage(const QJsonObject &message);

// Incremental decoder: append bytes, then pull whole messages.
class NativeMessageReader {
public:
    void append(const QByteArray &bytes) { m_buffer.append(bytes); }
    std::optional<QJsonObject> next();      // nullopt = need more bytes or failed()
    bool failed() const { return !m_error.isEmpty(); }
    QString error() const { return m_error; }

private:
    QByteArray m_buffer;
    QString m_error;
};

using NativeHandler = std::function<QJsonObject(const QJsonObject &)>;

// Blocking loop: reads framed messages from `in` until EOF, writes each handler reply to `out`.
// Returns 0 on clean EOF, 1 on a framing error.
int runNativeHost(QIODevice &in, QIODevice &out, const NativeHandler &handler);

// Maps extension messages onto the REST API of the running app.
NativeHandler restForwardingHandler(const ApiClient &client);

// True when the browser started the app as a host: an explicit --native-messaging, Chrome/Edge's
// "chrome-extension://<id>/" origin argument, or Firefox's "<manifest>.json <extension-id>" pair.
bool isNativeMessagingLaunch(const QStringList &args);

// stdin/stdout + restForwardingHandler.
int runNativeMessagingHost(const ApiClient &client);

} // namespace hxidm::api
