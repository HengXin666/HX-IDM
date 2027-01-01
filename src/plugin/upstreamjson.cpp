#include "plugin/upstreamjson.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

namespace hxidm::plugin {

namespace {

constexpr std::pair<UpstreamKind, const char *> kKinds[] = {
    {UpstreamKind::OfficialApi, "official-api"},
    {UpstreamKind::NeedsLogin, "needs-login"},
    {UpstreamKind::ThirdPartyParse, "third-party-parse"},
};

constexpr std::pair<UpstreamHealth, const char *> kHealth[] = {
    {UpstreamHealth::Unknown, "unknown"},
    {UpstreamHealth::Ok, "ok"},
    {UpstreamHealth::Down, "down"},
    {UpstreamHealth::NeedsLogin, "needs-login"},
    {UpstreamHealth::RateLimited, "rate-limited"},
};

std::optional<UpstreamKind> kindFromName(const QString &name)
{
    for (const auto &[kind, text] : kKinds) {
        if (name == QLatin1String(text))
            return kind;
    }
    return std::nullopt;
}

std::variant<UpstreamProbe, QString> parseProbe(const QJsonObject &o, const QUrl &base)
{
    UpstreamProbe p;
    const QString url = o.value(QLatin1String("url")).toString();
    if (url.isEmpty())
        return p;
    p.url = base.resolved(QUrl(url));
    if (!p.url.isValid() || (p.url.scheme() != QLatin1String("http") && p.url.scheme() != QLatin1String("https")))
        return QStringLiteral("probe url must be http(s): %1").arg(url);
    p.method = o.value(QLatin1String("method")).toString(QStringLiteral("GET")).toUpper();
    const QJsonObject headers = o.value(QLatin1String("headers")).toObject();
    for (auto it = headers.begin(); it != headers.end(); ++it)
        p.headers.insert(it.key(), it.value().toString());
    p.cookieDomain = o.value(QLatin1String("cookieDomain")).toString();
    p.loginPattern = o.value(QLatin1String("loginPattern")).toString();
    p.rateLimitPattern = o.value(QLatin1String("rateLimitPattern")).toString();
    p.okPattern = o.value(QLatin1String("okPattern")).toString();
    for (const QString &pattern : {p.loginPattern, p.rateLimitPattern, p.okPattern}) {
        if (!QRegularExpression(pattern).isValid())
            return QStringLiteral("bad probe regex \"%1\"").arg(pattern);
    }
    return p;
}

} // namespace

std::variant<QList<Upstream>, QString> parseUpstreams(const QJsonValue &value)
{
    QList<Upstream> out;
    if (value.isUndefined() || value.isNull())
        return out;
    if (!value.isArray())
        return QStringLiteral("upstreams must be an array");
    QSet<QString> seen;
    for (const QJsonValue &v : value.toArray()) {
        const QJsonObject o = v.toObject();
        Upstream u;
        u.id = o.value(QLatin1String("id")).toString().trimmed();
        if (u.id.isEmpty() || seen.contains(u.id))
            return QStringLiteral("upstream id missing or repeated: \"%1\"").arg(u.id);
        seen.insert(u.id);
        u.name = o.value(QLatin1String("name")).toString(u.id);
        u.url = QUrl(o.value(QLatin1String("url")).toString());
        u.note = o.value(QLatin1String("note")).toString();
        const auto kind = kindFromName(o.value(QLatin1String("kind")).toString(QStringLiteral("official-api")));
        if (!kind)
            return QStringLiteral("upstream %1: unknown kind \"%2\"").arg(u.id, o.value(QLatin1String("kind")).toString());
        u.kind = *kind;
        auto probe = parseProbe(o.value(QLatin1String("probe")).toObject(), u.url);
        if (auto *error = std::get_if<QString>(&probe))
            return QStringLiteral("upstream %1: %2").arg(u.id, *error);
        u.probe = std::get<UpstreamProbe>(std::move(probe));
        out << u;
    }
    return out;
}

UpstreamStatus upstreamStatusFromJson(const QJsonValue &value)
{
    UpstreamStatus s;
    const QJsonObject o = value.toObject();
    const QString name = value.isString() ? value.toString() : o.value(QLatin1String("health")).toString();
    const auto health = upstreamHealthFromName(name);
    s.health = health.value_or(UpstreamHealth::Unknown);
    s.error = health ? o.value(QLatin1String("error")).toString()
                     : QStringLiteral("probe() returned unknown health \"%1\"").arg(name);
    return s;
}

QString upstreamKindName(UpstreamKind kind)
{
    for (const auto &[k, text] : kKinds) {
        if (k == kind)
            return QLatin1String(text);
    }
    return {};
}

QString upstreamHealthName(UpstreamHealth health)
{
    for (const auto &[h, text] : kHealth) {
        if (h == health)
            return QLatin1String(text);
    }
    return {};
}

std::optional<UpstreamHealth> upstreamHealthFromName(const QString &name)
{
    for (const auto &[h, text] : kHealth) {
        if (name == QLatin1String(text))
            return h;
    }
    return std::nullopt;
}

} // namespace hxidm::plugin
