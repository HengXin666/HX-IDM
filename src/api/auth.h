// Token checks shared by the HTTP and WebSocket front ends.
#pragma once

#include <QByteArray>
#include <QString>

namespace hxidm::api {

bool constantTimeEquals(const QByteArray &a, const QByteArray &b);

// True when `authorization` is "Bearer <token>" or `headerToken` (X-HXIDM-Token) equals token.
bool tokenMatches(const QByteArray &authorization, const QByteArray &headerToken, const QString &token);

} // namespace hxidm::api
