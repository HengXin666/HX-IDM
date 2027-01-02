// Browser cookies in memory and the browser's matching rules (RFC 6265 §5.1.3 domain, §5.1.4 path, Secure).
//   CookieJar jar; jar.setCookies(readFirefoxCookies(copyOfDb));
//   QString header = jar.headerFor(QUrl("https://www.example.com/a/b"));   // "a=1; b=2"
// Cookie values never go to logs; describe() lists names only.
#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QUrl>

namespace hxidm::browser {

struct Cookie {
    QString host;          // ".example.com" = the domain and its subdomains; "example.com" = that host only
    QString name;
    QString value;
    QString path = QStringLiteral("/");
    qint64 expiry = 0;     // unix seconds; 0 = session cookie (lives while the browser session does)
    bool secure = false;
    qint64 creation = 0;   // microseconds, for the browser's order on equal paths
};

bool domainMatches(const QString &cookieHost, const QString &urlHost);
bool pathMatches(const QString &cookiePath, const QString &urlPath);

class CookieJar {
public:
    // Later duplicates (same host, name, path) replace earlier ones; expired cookies are dropped at `now`.
    void setCookies(QList<Cookie> cookies, qint64 nowSecs = QDateTime::currentSecsSinceEpoch());
    QList<Cookie> cookiesFor(const QUrl &url, qint64 nowSecs = QDateTime::currentSecsSinceEpoch()) const;
    // "a=1; b=2": longer paths first, then older first, like a browser sends them. Empty when none match.
    QString headerFor(const QUrl &url, qint64 nowSecs = QDateTime::currentSecsSinceEpoch()) const;
    qsizetype size() const { return m_cookies.size(); }

private:
    QList<Cookie> m_cookies;
};

// Firefox keeps expiry in seconds up to 132 and in milliseconds since; both read back as seconds.
qint64 normalizeExpiry(qint64 raw);

} // namespace hxidm::browser
