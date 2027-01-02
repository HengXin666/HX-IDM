#include "cookiejar.h"

#include <QHash>
#include <QStringList>
#include <algorithm>

namespace hxidm::browser {

qint64 normalizeExpiry(qint64 raw)
{
    // 1e11 s is the year 5138: anything above is milliseconds
    return raw > 100'000'000'000LL ? raw / 1000 : raw;
}

bool domainMatches(const QString &cookieHost, const QString &urlHost)
{
    const QString host = urlHost.toLower();
    if (cookieHost.startsWith(u'.')) {
        const QString domain = cookieHost.mid(1).toLower();
        return host == domain || host.endsWith(u'.' + domain);
    }
    return host == cookieHost.toLower();
}

bool pathMatches(const QString &cookiePath, const QString &urlPath)
{
    const QString path = urlPath.isEmpty() ? QStringLiteral("/") : urlPath;
    const QString cp = cookiePath.isEmpty() ? QStringLiteral("/") : cookiePath;
    if (path == cp)
        return true;
    if (!path.startsWith(cp))
        return false;
    return cp.endsWith(u'/') || path.at(cp.size()) == u'/';
}

void CookieJar::setCookies(QList<Cookie> cookies, qint64 nowSecs)
{
    QHash<QString, qsizetype> seen;
    m_cookies.clear();
    m_cookies.reserve(cookies.size());
    for (Cookie &c : cookies) {
        if (c.expiry > 0 && c.expiry <= nowSecs)
            continue;
        const QString key = c.host.toLower() + u'\n' + c.name + u'\n' + c.path;
        if (auto it = seen.constFind(key); it != seen.cend()) {
            m_cookies[*it] = std::move(c);
            continue;
        }
        seen.insert(key, m_cookies.size());
        m_cookies.append(std::move(c));
    }
}

QList<Cookie> CookieJar::cookiesFor(const QUrl &url, qint64 nowSecs) const
{
    QList<Cookie> out;
    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return out;
    const bool secure = scheme == QLatin1String("https");
    const QString host = url.host();
    const QString path = url.path(QUrl::FullyEncoded);
    for (const Cookie &c : m_cookies) {
        if (c.expiry > 0 && c.expiry <= nowSecs)
            continue;
        if (c.secure && !secure)
            continue;
        if (!domainMatches(c.host, host) || !pathMatches(c.path, path))
            continue;
        out.append(c);
    }
    std::stable_sort(out.begin(), out.end(), [](const Cookie &a, const Cookie &b) {
        if (a.path.size() != b.path.size())
            return a.path.size() > b.path.size();
        return a.creation < b.creation;
    });
    return out;
}

QString CookieJar::headerFor(const QUrl &url, qint64 nowSecs) const
{
    QStringList parts;
    for (const Cookie &c : cookiesFor(url, nowSecs))
        parts.append(c.name.isEmpty() ? c.value : c.name + u'=' + c.value);
    return parts.join(QStringLiteral("; "));
}

} // namespace hxidm::browser
