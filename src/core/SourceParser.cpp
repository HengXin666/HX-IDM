#include "SourceParser.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <QUrlQuery>

namespace hxidm::core {

namespace {
QString decodeComponent(QString s)
{
    s.replace(u'+', u' ');
    return QUrl::fromPercentEncoding(s.toUtf8());
}

ParsedSource parseMagnet(const QString &text)
{
    ParsedSource p{SourceKind::Magnet, text};
    const int q = text.indexOf(u'?');
    for (const QString &pair : text.mid(q + 1).split(u'&', Qt::SkipEmptyParts)) {
        const int eq = pair.indexOf(u'=');
        const QString key = pair.left(eq).toLower();
        const QString value = eq < 0 ? QString() : pair.mid(eq + 1);
        if (key == QLatin1String("dn") && p.displayName.isEmpty())
            p.displayName = decodeComponent(value);
        else if (key == QLatin1String("xl"))
            p.size = value.toLongLong();
    }
    return p;
}

// ed2k://|file|<name>|<size>|<md4>|.../
ParsedSource parseEd2k(const QString &text)
{
    ParsedSource p{SourceKind::Ed2k, text};
    const auto parts = text.split(u'|');
    if (parts.size() >= 4 && parts[1].compare(QLatin1String("file"), Qt::CaseInsensitive) == 0) {
        p.displayName = QUrl::fromPercentEncoding(parts[2].toUtf8());
        bool ok = false;
        const qint64 size = parts[3].toLongLong(&ok);
        if (ok && size >= 0)
            p.size = size;
    }
    return p;
}

QString urlFileName(const QUrl &url)
{
    const QString name = url.fileName(QUrl::FullyDecoded);
    return name.isEmpty() ? url.host() : name;
}

bool isTorrentPath(const QString &s) { return s.endsWith(QLatin1String(".torrent"), Qt::CaseInsensitive); }
} // namespace

ParsedSource SourceParser::parse(const QString &raw)
{
    QString text = raw.trimmed();
    if (text.size() >= 2 && ((text.front() == u'"' && text.back() == u'"') || (text.front() == u'<' && text.back() == u'>')))
        text = text.mid(1, text.size() - 2).trimmed();
    const QString lower = text.toLower();
    if (lower.startsWith(QLatin1String("magnet:?")))
        return parseMagnet(text);
    if (lower.startsWith(QLatin1String("ed2k://")))
        return parseEd2k(text);

    const QUrl url(text, QUrl::TolerantMode);
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("http") || scheme == QLatin1String("https"))
        return {SourceKind::Http, text, urlFileName(url)};
    if (scheme == QLatin1String("ftp") || scheme == QLatin1String("ftps"))
        return {SourceKind::Ftp, text, urlFileName(url)};
    if (scheme == QLatin1String("file") && isTorrentPath(url.path())) {
        const QString path = url.toLocalFile();
        return {SourceKind::TorrentFile, path, QFileInfo(path).completeBaseName()};
    }
    const bool hasScheme = scheme.size() > 1 && text.contains(QLatin1String("://"));
    if (!hasScheme && isTorrentPath(text))
        return {SourceKind::TorrentFile, text, QFileInfo(text).completeBaseName()};
    // Unknown scheme (a plugin engine's): still name it after the url's file.
    return {SourceKind::Unknown, text, hasScheme && url.isValid() ? url.fileName(QUrl::FullyDecoded) : QString()};
}

QList<ParsedSource> SourceParser::parseBatch(const QString &text)
{
    static const QRegularExpression optionLine(QStringLiteral("^\\s*(out|dir)\\s*=(.*)$"),
                                               QRegularExpression::CaseInsensitiveOption);
    QList<ParsedSource> out;
    for (QString line : text.split(u'\n')) {
        if (line.endsWith(u'\r'))
            line.chop(1);
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(u'#'))
            continue;
        if (const auto m = optionLine.match(line); m.hasMatch() || line.front().isSpace()) {
            if (!m.hasMatch() || out.isEmpty())
                continue;   // unknown aria2 option or option before any uri
            const QString value = m.captured(2).trimmed();
            if (m.captured(1).toLower() == QLatin1String("out"))
                out.last().fileName = value;
            else
                out.last().saveDir = value;
            continue;
        }
        const auto uris = trimmed.split(u'\t', Qt::SkipEmptyParts);
        ParsedSource p = parse(uris.first());
        for (qsizetype i = 1; i < uris.size(); ++i)
            p.mirrors.append(uris[i].trimmed());
        out.append(p);
    }
    return out;
}

QString SourceParser::toString(SourceKind kind)
{
    switch (kind) {
    case SourceKind::Unknown: return QStringLiteral("unknown");
    case SourceKind::Http: return QStringLiteral("http");
    case SourceKind::Ftp: return QStringLiteral("ftp");
    case SourceKind::Magnet: return QStringLiteral("magnet");
    case SourceKind::TorrentFile: return QStringLiteral("torrent");
    case SourceKind::Ed2k: return QStringLiteral("ed2k");
    }
    return {};
}

} // namespace hxidm::core
