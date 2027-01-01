#include "HttpParse.h"

#include <QRegularExpression>
#include <QUrl>

namespace hxidm::http {

std::optional<ContentRange> parseContentRange(const QByteArray &value)
{
    static const QRegularExpression re(QStringLiteral(R"(^\s*bytes\s+(?:(\d+)-(\d+)|\*)\s*/\s*(\d+|\*)\s*$)"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(QString::fromLatin1(value));
    if (!m.hasMatch())
        return std::nullopt;
    ContentRange r;
    if (m.capturedLength(1) > 0) {
        r.first = m.captured(1).toLongLong();
        r.last = m.captured(2).toLongLong();
        if (r.last < r.first)
            return std::nullopt;
    }
    if (m.captured(3) != QLatin1String("*"))
        r.total = m.captured(3).toLongLong();
    return r;
}

namespace {

QString decodeExtValue(const QString &v)   // charset'lang'pct-encoded
{
    const auto parts = v.split(QLatin1Char('\''));
    if (parts.size() != 3)
        return {};
    const QByteArray raw = QByteArray::fromPercentEncoding(parts[2].toLatin1());
    if (parts[0].compare(QLatin1String("iso-8859-1"), Qt::CaseInsensitive) == 0)
        return QString::fromLatin1(raw);
    return QString::fromUtf8(raw);
}

QString unquote(QString v)
{
    v = v.trimmed();
    if (v.size() >= 2 && v.startsWith(QLatin1Char('"')) && v.endsWith(QLatin1Char('"'))) {
        v = v.mid(1, v.size() - 2);
        v.replace(QLatin1String("\\\""), QLatin1String("\""));
        v.replace(QLatin1String("\\\\"), QLatin1String("\\"));
    }
    return v;
}

} // namespace

QString fileNameFromContentDisposition(const QByteArray &value)
{
    QString plain, extended;
    const QString text = QString::fromUtf8(value);
    static const QRegularExpression param(QStringLiteral(R"(;\s*([A-Za-z*]+)\s*=\s*("(?:[^"\\]|\\.)*"|[^;]*))"));
    for (auto it = param.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        const QString key = m.captured(1).toLower();
        if (key == QLatin1String("filename*"))
            extended = decodeExtValue(unquote(m.captured(2)));
        else if (key == QLatin1String("filename"))
            plain = unquote(m.captured(2));
    }
    return extended.isEmpty() ? plain : extended;
}

QString fileNameFromUrl(const QUrl &url)
{
    return url.fileName(QUrl::FullyDecoded);
}

QString sanitizeFileName(const QString &name)
{
    QString out = name.section(QLatin1Char('/'), -1).section(QLatin1Char('\\'), -1);
    static const QRegularExpression bad(QStringLiteral(R"([<>:"|?*\x00-\x1f])"));
    out.replace(bad, QStringLiteral("_"));
    out = out.trimmed();
    if (out.isEmpty() || out == QLatin1String(".") || out == QLatin1String(".."))
        return QStringLiteral("download");
    return out;
}

JobOptions parseOptions(const TaskSpec &spec)
{
    JobOptions o;
    const auto &opt = spec.options;
    if (opt.contains(QStringLiteral("maxConnections")))
        o.maxConnections = std::clamp(opt.value(QStringLiteral("maxConnections")).toInt(), 1, kMaxConnections);
    if (opt.contains(QStringLiteral("stallTimeout")))
        o.stallSeconds = std::clamp(opt.value(QStringLiteral("stallTimeout")).toInt(), 1, 600);
    if (opt.contains(QStringLiteral("maxRetries")))
        o.maxRetries = std::max(0, opt.value(QStringLiteral("maxRetries")).toInt());
    o.sha256 = opt.value(QStringLiteral("sha256")).toString().trimmed().toLower().toLatin1();
    o.md5 = opt.value(QStringLiteral("md5")).toString().trimmed().toLower().toLatin1();
    o.proxy = opt.value(QStringLiteral("proxy")).toString();
    o.caFile = opt.value(QStringLiteral("caFile")).toString();
    for (auto it = spec.headers.cbegin(); it != spec.headers.cend(); ++it) {
        if (it.key().compare(QLatin1String("User-Agent"), Qt::CaseInsensitive) == 0)
            o.userAgent = it.value();
        else
            o.headers << (it.key() + QLatin1String(": ") + it.value()).toUtf8();
    }
    const QString ua = opt.value(QStringLiteral("userAgent")).toString();
    if (!ua.isEmpty())
        o.userAgent = ua;
    return o;
}

} // namespace hxidm::http
