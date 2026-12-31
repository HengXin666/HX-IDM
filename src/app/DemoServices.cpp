#include "DemoServices.h"

#include "TaskFormat.h"

#include <QFuture>

namespace hxidm::app {

QList<Resolver *> DemoRegistry::resolversFor(const QUrl &url) const
{
    QList<Resolver *> out;
    for (auto *r : resolvers_)
        if (r->matches(url))
            out.append(r);
    return out;
}

bool DemoResolver::matches(const QUrl &url) const
{
    const QString s = url.scheme();
    return s == QLatin1String("http") || s == QLatin1String("https") || s == QLatin1String("magnet")
        || s == QLatin1String("ftp") || url.path().endsWith(QLatin1String(".torrent"));
}

QList<ResolvedItem> DemoResolver::torrentFiles(const QString &title)
{
    const QList<std::pair<QString, qint64>> files = {
        {title + QStringLiteral("/") + title + QStringLiteral(".mkv"), 2'147'483'648LL},
        {title + QStringLiteral("/Subs/chs.ass"), 86'016},
        {title + QStringLiteral("/Subs/eng.srt"), 61'440},
        {title + QStringLiteral("/Sample/sample.mkv"), 52'428'800},
        {title + QStringLiteral("/poster.jpg"), 412'000},
    };
    QList<ResolvedItem> out;
    for (const auto &[path, size] : files) {
        ResolvedItem it;
        it.title = path;
        it.size = size;
        out.append(it);
    }
    return out;
}

QFuture<ResolveResult> DemoResolver::resolve(const QUrl &url, const QHash<QString, QString> &)
{
    ResolveResult r;
    const QString source = url.toString();
    const QString name = nameFromSource(source);
    if (url.scheme() == QLatin1String("magnet") || url.path().endsWith(QLatin1String(".torrent"))) {
        r.items = torrentFiles(name);
        for (auto &it : r.items)
            it.url = source;
    } else {
        ResolvedItem it;
        it.title = name;
        it.url = source;
        it.size = 1'048'576LL * (8 + qint64(qHash(source) % 4000));
        r.items.append(it);
    }
    return QtFuture::makeReadyValueFuture(r);
}

} // namespace hxidm::app
