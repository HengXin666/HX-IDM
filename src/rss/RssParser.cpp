#include "rss.h"

#include <QCryptographicHash>
#include <QRegularExpression>
#include <QXmlStreamReader>

namespace hxidm::rss {

namespace {

struct Draft {
    FeedItem item;
    QString enclosureUrl;
    QString enclosureType;
    QString magnet;
};

bool isTorrent(const QString &url, const QString &type)
{
    return type == u"application/x-bittorrent" || QUrl(url).path().endsWith(u".torrent", Qt::CaseInsensitive);
}

QDateTime parseDate(const QString &raw)
{
    const QString s = raw.trimmed();
    QDateTime d = QDateTime::fromString(s, Qt::RFC2822Date);
    if (!d.isValid())
        d = QDateTime::fromString(s, Qt::ISODateWithMs);
    if (!d.isValid())
        d = QDateTime::fromString(s, Qt::ISODate);
    return d;
}

FeedItem finish(Draft d)
{
    FeedItem &it = d.item;
    static const QRegularExpression magnetRe(QStringLiteral(R"(magnet:\?xt=[^\s"'<>]+)"));
    if (d.magnet.isEmpty() && it.link.startsWith(u"magnet:"))
        d.magnet = it.link;
    if (d.magnet.isEmpty())
        if (const auto m = magnetRe.match(it.description); m.hasMatch())
            d.magnet = m.captured().replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    if (!d.enclosureUrl.isEmpty() && (isTorrent(d.enclosureUrl, d.enclosureType) || d.magnet.isEmpty()))
        it.downloadUrl = d.enclosureUrl;
    else if (!d.magnet.isEmpty())
        it.downloadUrl = d.magnet;
    else
        it.downloadUrl = it.link;
    it.guid = it.guid.trimmed();
    if (it.guid.isEmpty())
        it.guid = !it.link.isEmpty() ? it.link : !it.downloadUrl.isEmpty() ? it.downloadUrl
                : QString::fromLatin1(QCryptographicHash::hash(it.title.toUtf8(), QCryptographicHash::Sha1).toHex());
    return it;
}

void readField(QXmlStreamReader &r, Draft &d, bool atom)
{
    const QStringView name = r.name();
    const auto attrs = r.attributes();
    if (name == u"title") {
        d.item.title = r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
    } else if (name == u"link" && atom) {
        const QString rel = attrs.value(u"rel").toString();
        const QString href = attrs.value(u"href").toString();
        if (rel == u"enclosure") {
            d.enclosureUrl = href;
            d.enclosureType = attrs.value(u"type").toString();
            if (const qint64 n = attrs.value(u"length").toLongLong(); n > 0)
                d.item.size = n;
        } else if (rel.isEmpty() || rel == u"alternate") {
            d.item.link = href;
        }
        r.skipCurrentElement();
    } else if (name == u"link") {
        d.item.link = r.readElementText().trimmed();
    } else if (name == u"guid" || (atom && name == u"id")) {
        d.item.guid = r.readElementText();
    } else if (name == u"description" || name == u"summary" || name == u"content") {
        if (d.item.description.isEmpty() || name == u"description")
            d.item.description = r.readElementText(QXmlStreamReader::IncludeChildElements);
        else
            r.skipCurrentElement();
    } else if (name == u"pubDate" || name == u"published" || name == u"updated" || name == u"date") {
        const QDateTime dt = parseDate(r.readElementText());
        if (dt.isValid() && (!d.item.published.isValid() || name != u"updated"))
            d.item.published = dt;
    } else if (name == u"enclosure") {
        d.enclosureUrl = attrs.value(u"url").toString();
        d.enclosureType = attrs.value(u"type").toString();
        if (const qint64 n = attrs.value(u"length").toLongLong(); n > 0)
            d.item.size = n;
        r.skipCurrentElement();
    } else if (name == u"contentLength") {
        if (const qint64 n = r.readElementText().trimmed().toLongLong(); n > 0)
            d.item.size = n;
    } else if (name == u"magnetURI") {
        d.magnet = r.readElementText().trimmed();
    } else if (name == u"attr") {   // torznab / newznab
        const QStringView key = attrs.value(u"name");
        if (key == u"size")
            d.item.size = attrs.value(u"value").toLongLong();
        else if (key == u"magneturl")
            d.magnet = attrs.value(u"value").toString();
        r.skipCurrentElement();
    } else {
        r.skipCurrentElement();
    }
}

} // namespace

ParsedFeed parseFeed(const QByteArray &xml)
{
    ParsedFeed out;
    QXmlStreamReader r(xml);
    bool atom = false;
    bool sawRoot = false;
    while (!r.atEnd()) {
        if (r.readNext() != QXmlStreamReader::StartElement)
            continue;
        const QStringView name = r.name();
        if (!sawRoot) {
            sawRoot = true;
            atom = name == u"feed";
            if (name != u"rss" && name != u"feed" && name != u"RDF") {
                out.error = QStringLiteral("not an RSS or Atom feed (root <%1>)").arg(name);
                return out;
            }
        } else if (name == u"item" || name == u"entry") {
            Draft d;
            while (r.readNextStartElement())
                readField(r, d, atom);
            out.items.append(finish(std::move(d)));
        } else if (name == u"title" && out.title.isEmpty()) {
            out.title = r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
        } else if (name == u"image" || name == u"author") {
            r.skipCurrentElement();
        }
    }
    if (r.hasError() && r.error() != QXmlStreamReader::PrematureEndOfDocumentError)
        out.error = QStringLiteral("invalid feed XML at line %1: %2").arg(r.lineNumber()).arg(r.errorString());
    else if (!sawRoot)
        out.error = QStringLiteral("empty feed document");
    return out;
}

bool FeedFilters::matches(const FeedItem &item) const
{
    const auto opts = QRegularExpression::CaseInsensitiveOption;
    if (!include.isEmpty() && !QRegularExpression(include, opts).match(item.title).hasMatch())
        return false;
    if (!exclude.isEmpty() && QRegularExpression(exclude, opts).match(item.title).hasMatch())
        return false;
    if (item.size >= 0) {
        if (minSize > 0 && item.size < minSize)
            return false;
        if (maxSize > 0 && item.size > maxSize)
            return false;
    }
    return !item.downloadUrl.isEmpty();
}

} // namespace hxidm::rss
