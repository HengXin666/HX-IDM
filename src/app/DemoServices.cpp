#include "DemoServices.h"

#include "TaskFormat.h"

#include <QFileInfo>
#include <QFuture>
#include <QPromise>
#include <QTimer>
#include <QUrlQuery>
#include <algorithm>
#include <functional>

namespace hxidm::app {

int DemoResolver::delayMs = 450;

namespace {
using Files = QList<std::pair<QString, qint64>>;

// FNV-1a: stable across runs and Qt versions (qHash is not promised to be).
quint32 stableHash(const QString &s)
{
    quint32 h = 2166136261u;
    for (const QChar c : s) {
        h ^= c.unicode();
        h *= 16777619u;
    }
    return h;
}

QList<ResolvedItem> itemsOf(const QString &root, const Files &files)
{
    QList<ResolvedItem> out;
    for (const auto &[path, size] : files) {
        ResolvedItem it;
        it.title = root.isEmpty() ? path : root + QLatin1Char('/') + path;
        it.size = size;
        out.append(it);
    }
    return out;
}

QString infoHashOf(const QString &magnet)
{
    const QUrlQuery q(QUrl(magnet).query());
    for (const QString &xt : q.allQueryItemValues(QStringLiteral("xt")))
        if (xt.startsWith(QLatin1String("urn:btih:")))
            return xt.mid(9).toLower();
    return {};
}
} // namespace

QList<Resolver *> DemoRegistry::resolversFor(const QUrl &url) const
{
    QList<Resolver *> out;
    for (auto *r : resolvers_)
        if (r->matches(url))
            out.append(r);
    std::ranges::stable_sort(out, std::greater<>{}, [](Resolver *r) { return r->priority(); });
    return out;
}

bool DemoResolver::matches(const QUrl &url) const
{
    const QString s = url.scheme();
    return s == QLatin1String("http") || s == QLatin1String("https") || s == QLatin1String("magnet")
        || s == QLatin1String("ftp") || url.path().endsWith(QLatin1String(".torrent"));
}

QList<ResolvedItem> DemoResolver::torrentFiles(const QString &sourceOrTitle)
{
    const bool magnet = sourceOrTitle.startsWith(QLatin1String("magnet:"));
    const QString hash = magnet ? infoHashOf(sourceOrTitle) : QString();
    const QString title = magnet || sourceOrTitle.endsWith(QLatin1String(".torrent")) ? nameFromSource(sourceOrTitle)
                                                                                      : sourceOrTitle;
    auto is = [&](const char *h, const char *name) {
        return (!hash.isEmpty() && hash == QLatin1String(h)) || title.startsWith(QLatin1String(name), Qt::CaseInsensitive);
    };
    // The public test torrents' own file lists (webtorrent.io), sizes in bytes.
    if (is("dd8255ecdc7ca55fb0bbf81323d87062db1f6d1c", "Big Buck Bunny") || title.startsWith(QLatin1String("Big.Buck.Bunny")))
        return itemsOf(QStringLiteral("Big Buck Bunny"),
                       {{QStringLiteral("Big Buck Bunny.mp4"), 276'134'947}, {QStringLiteral("Big Buck Bunny.en.srt"), 140},
                        {QStringLiteral("poster.jpg"), 310'380}});
    if (is("08ada5a7a6183aae1e09d831df6748d566095a10", "Sintel")) {
        Files f{{QStringLiteral("Sintel.mp4"), 129'241'752}};
        const char *langs[] = {"de", "en", "es", "fr", "it", "nl", "pl", "pt", "ru"};
        const qint64 sizes[] = {1652, 1514, 1554, 1618, 1546, 1505, 1557, 1551, 2016};
        for (int i = 0; i < 9; ++i)
            f.append({QStringLiteral("Sintel.%1.srt").arg(QLatin1String(langs[i])), sizes[i]});
        f.append({QStringLiteral("poster.jpg"), 46'115});
        return itemsOf(QStringLiteral("Sintel"), f);
    }
    if (is("c9e15763f722f23e98a29decdfae341b98d53056", "Cosmos"))
        return itemsOf(QStringLiteral("Cosmos Laundromat"),
                       {{QStringLiteral("Cosmos Laundromat.mp4"), 220'087'570},
                        {QStringLiteral("Cosmos Laundromat.en.srt"), 3'945}, {QStringLiteral("Cosmos Laundromat.es.srt"), 3'911},
                        {QStringLiteral("Cosmos Laundromat.fr.srt"), 4'120}, {QStringLiteral("Cosmos Laundromat.it.srt"), 3'960},
                        {QStringLiteral("poster.jpg"), 76'119}});
    if (title.startsWith(QLatin1String("debian-12.8.0-amd64-DVD")))
        return itemsOf({}, {{QStringLiteral("debian-12.8.0-amd64-DVD-1.iso"), 3'994'091'520}});
    // Anything else: a film with subtitles and a sample, sized from its name.
    const quint32 h = stableHash(title.isEmpty() ? sourceOrTitle : title);
    const QString name = title.isEmpty() ? QStringLiteral("torrent") : title;
    return itemsOf(name, {{name + QStringLiteral(".mkv"), 700'000'000LL + qint64(h % 3'300'000'000u)},
                          {QStringLiteral("Subs/chs.ass"), 60'000 + qint64(h % 40'000)},
                          {QStringLiteral("Subs/eng.srt"), 40'000 + qint64((h >> 8) % 30'000)},
                          {QStringLiteral("Sample/sample.mkv"), 30'000'000 + qint64((h >> 4) % 40'000'000)},
                          {QStringLiteral("poster.jpg"), 200'000 + qint64((h >> 12) % 500'000)}});
}

QList<ResolvedItem> DemoResolver::shareFiles(const QString &code)
{
    // Three shares; the demo's seeded codes name theirs, any other code picks one by its first letter.
    int which = code.isEmpty() ? 0 : code.at(0).unicode() % 3;
    if (code == QLatin1String("nhdH23PxdY"))
        which = 1;
    else if (code == QLatin1String("rqR8yetRLi"))
        which = 2;
    if (which == 0) {
        Files f;
        for (int i = 1; i <= 14; ++i)
            f.append({QStringLiteral("IMG_%1.HEIC").arg(4100 + i * 7), 2'200'000 + qint64(i) * 117'000 + qint64(i % 4) * 301'000});
        f.append({QStringLiteral("视频/海边.MOV"), 486'014'208});
        return itemsOf(QStringLiteral("毕业旅行 2026"), f);
    }
    if (which == 1)
        return itemsOf(QStringLiteral("操作系统课程"),
                       {{QStringLiteral("第01讲 进程与线程.mp4"), 641'728'512}, {QStringLiteral("第02讲 内存管理.mp4"), 608'174'080},
                        {QStringLiteral("第03讲 文件系统.mp4"), 675'282'944}, {QStringLiteral("课件.pdf"), 18'874'368}});
    return itemsOf(QStringLiteral("项目验收 2026"),
                   {{QStringLiteral("项目验收报告.docx"), 3'145'728}, {QStringLiteral("预算明细.xlsx"), 430'080},
                    {QStringLiteral("现场照片.zip"), 247'463'936}});
}

qint64 DemoResolver::httpSize(const QString &source)
{
    const QString file = QUrl(source).fileName();
    static const QHash<QString, qint64> known = {   // close to the real files' sizes
        {QStringLiteral("ubuntu-24.04.1-desktop-amd64.iso"), 6'203'355'136},
        {QStringLiteral("ubuntu-24.04.1-live-server-amd64.iso"), 2'773'874'688},
        {QStringLiteral("blender-4.3.2-linux-x64.tar.xz"), 372'228'488},
        {QStringLiteral("qt-everywhere-src-6.8.2.tar.xz"), 1'148'946'772},
        {QStringLiteral("node-v22.12.0-linux-x64.tar.xz"), 29'643'140},
        {QStringLiteral("VSCodeUserSetup-x64-1.96.2.exe"), 102'790'328},
    };
    if (const auto it = known.constFind(file); it != known.constEnd())
        return *it;
    const quint32 h = stableHash(source);
    const QString ext = QFileInfo(file).suffix().toLower();
    auto in = [h](qint64 lo, qint64 hi) { return lo + qint64(h % quint32(qMin<qint64>(hi - lo, 0xffffffffLL))); };
    if (QStringList{"pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "txt", "md", "epub", "csv"}.contains(ext))
        return in(180'000, 24'000'000);
    if (QStringList{"jpg", "jpeg", "png", "heic", "gif", "webp"}.contains(ext))
        return in(90'000, 9'000'000);
    if (QStringList{"mp3", "flac", "m4a", "ogg", "wav", "opus"}.contains(ext))
        return in(3'000'000, 60'000'000);
    if (ext == QLatin1String("iso"))
        return in(700'000'000, 4'700'000'000LL);
    if (QStringList{"mp4", "mkv", "mov", "avi", "webm", "m3u8"}.contains(ext))
        return in(250'000'000, 2'400'000'000LL);
    if (QStringList{"exe", "msi", "dmg", "deb", "rpm", "appimage", "apk", "pkg"}.contains(ext))
        return in(20'000'000, 320'000'000);
    if (QStringList{"zip", "rar", "7z", "tar", "gz", "xz", "zst", "bz2", "tgz"}.contains(ext))
        return in(15'000'000, 900'000'000);
    return in(1'000'000, 200'000'000);
}

QFuture<ResolveResult> DemoResolver::resolve(const QUrl &url, const QHash<QString, QString> &)
{
    ResolveResult r;
    const QString source = url.toString();
    const QString name = nameFromSource(source);
    if (url.scheme() == QLatin1String("magnet") || url.path().endsWith(QLatin1String(".torrent"))) {
        r.items = torrentFiles(source);
        for (auto &it : r.items)
            it.url = source;
    } else if (url.host() == QLatin1String("qfile.qq.com")) {
        r.items = shareFiles(url.path().section(QLatin1Char('/'), -1));
        for (auto &it : r.items)
            it.url = source;
    } else {
        ResolvedItem it;
        it.title = name;
        it.url = source;
        it.size = httpSize(source);
        it.extra.insert(QStringLiteral("resumable"), true);
        r.items.append(it);
    }
    if (delayMs <= 0)
        return QtFuture::makeReadyValueFuture(r);
    auto promise = std::make_shared<QPromise<ResolveResult>>();
    promise->start();
    QTimer::singleShot(delayMs, [promise, r] {
        promise->addResult(r);
        promise->finish();
    });
    return promise->future();
}

} // namespace hxidm::app
