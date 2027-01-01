#include "auth.h"

namespace hxidm::api {

bool constantTimeEquals(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

bool tokenMatches(const QByteArray &authorization, const QByteArray &headerToken, const QString &token)
{
    if (token.isEmpty())
        return false;
    const QByteArray want = token.toUtf8();
    const QByteArray auth = authorization.trimmed();
    if (auth.size() > 7 && auth.left(7).compare("Bearer ", Qt::CaseInsensitive) == 0
        && constantTimeEquals(auth.mid(7).trimmed(), want))
        return true;
    return !headerToken.isEmpty() && constantTimeEquals(headerToken.trimmed(), want);
}

} // namespace hxidm::api
