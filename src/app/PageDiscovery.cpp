#include "PageDiscovery.h"
// Regexes are thread_local: scanPage runs on pool threads at once, and a shared QRegularExpression is not safe to match from several threads.

#include <QElapsedTimer>
#include <algorithm>
#include <QFutureWatcher>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>
#include <QUrlQuery>
#include <QtConcurrent/QtConcurrentRun>

namespace hxidm::app {

namespace {

constexpr int kMaxHops = 5;
constexpr qint64 kMaxPage = 8 * 1024 * 1024;
constexpr int kMaxProbes = 60;
constexpr int kProbeParallel = 4;
constexpr qsizetype kMaxSitePages = 200;
const char kUserAgent[] = "Mozilla/5.0 (X11; Linux x86_64; rv:128.0) Gecko/20100101 Firefox/128.0";

const QStringList &fileExts()
{
    static const QStringList e{
        QStringLiteral("zip"), QStringLiteral("rar"), QStringLiteral("7z"), QStringLiteral("tar"), QStringLiteral("gz"),
        QStringLiteral("tgz"), QStringLiteral("bz2"), QStringLiteral("xz"), QStringLiteral("zst"), QStringLiteral("iso"),
        QStringLiteral("img"), QStringLiteral("dmg"), QStringLiteral("exe"), QStringLiteral("msi"), QStringLiteral("apk"),
        QStringLiteral("ipa"), QStringLiteral("deb"), QStringLiteral("rpm"), QStringLiteral("appimage"),
        QStringLiteral("pkg"), QStringLiteral("jar"), QStringLiteral("pdf"), QStringLiteral("epub"), QStringLiteral("mobi"),
        QStringLiteral("azw3"), QStringLiteral("cbz"), QStringLiteral("cbr"), QStringLiteral("djvu"), QStringLiteral("doc"),
        QStringLiteral("docx"), QStringLiteral("xls"), QStringLiteral("xlsx"), QStringLiteral("ppt"), QStringLiteral("pptx"),
        QStringLiteral("torrent"), QStringLiteral("srt"), QStringLiteral("ass"), QStringLiteral("flac"), QStringLiteral("ape"),
        QStringLiteral("wav"), QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("aac"), QStringLiteral("ogg"),
        QStringLiteral("opus"), QStringLiteral("bin")};
    return e;
}

const QStringList &mediaExts()
{
    static const QStringList e{QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("webm"), QStringLiteral("avi"),
                               QStringLiteral("mov"), QStringLiteral("flv"), QStringLiteral("wmv"), QStringLiteral("m4v"),
                               QStringLiteral("m3u8"), QStringLiteral("mpd")};
    return e;
}

QString extOf(const QUrl &url)
{
    const QString name = url.path().section(u'/', -1).toLower();
    thread_local const QRegularExpression split(QStringLiteral("\\.(7z|zip|rar)\\.\\d{3}$"));
    if (split.match(name).hasMatch())
        return QStringLiteral("zip");   // a volume of a split archive
    thread_local const QRegularExpression part(QStringLiteral("\\.part\\d+\\.rar$"));
    if (part.match(name).hasMatch())
        return QStringLiteral("rar");
    const qsizetype dot = name.lastIndexOf(u'.');
    return dot < 0 ? QString() : name.mid(dot + 1);
}

QString decodeEntities(QString s)
{
    thread_local const QRegularExpression ent(QStringLiteral("&(#x[0-9a-fA-F]+|#\\d+|amp|lt|gt|quot|apos|nbsp);"));
    QString out;
    qsizetype last = 0;
    auto it = ent.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        out += QStringView(s).mid(last, m.capturedStart() - last);
        const QString e = m.captured(1);
        if (e.startsWith(QLatin1String("#x")) || e.startsWith(QLatin1String("#X")))
            out += QChar(char16_t(e.mid(2).toUInt(nullptr, 16)));
        else if (e.startsWith(u'#'))
            out += QChar(char16_t(e.mid(1).toUInt()));
        else
            out += e == QLatin1String("amp") ? u'&' : e == QLatin1String("lt") ? u'<' : e == QLatin1String("gt") ? u'>'
                 : e == QLatin1String("quot") ? u'"' : e == QLatin1String("apos") ? u'\'' : u' ';
        last = m.capturedEnd();
    }
    out += QStringView(s).mid(last);
    return out;
}

QString textOf(const QString &html)
{
    thread_local const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    QString t = html;
    t.remove(tags);
    return decodeEntities(t).simplified();
}

QString codeNear(const QString &text)
{
    thread_local const QRegularExpression re(
        QStringLiteral("(?<!解压)(?<!解壓)(?:提取码|提取碼|访问码|訪問碼|密码|密碼|pwd|code)\\s*[:：=]?\\s*([A-Za-z0-9]{4,8})(?![A-Za-z0-9])"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(text);
    return m.hasMatch() ? m.captured(1) : QString();
}

QString codeInQuery(const QUrl &url)
{
    const QUrlQuery q(url);
    for (const char *k : {"pwd", "passcode", "password"}) {
        const QString v = q.queryItemValue(QLatin1String(k));
        if (!v.isEmpty())
            return v;
    }
    return {};
}

QString dispositionName(const QByteArray &header)
{
    thread_local const QRegularExpression star(QStringLiteral("filename\\*\\s*=\\s*([^']*)'[^']*'([^;]+)"),
                                         QRegularExpression::CaseInsensitiveOption);
    thread_local const QRegularExpression plain(QStringLiteral("filename\\s*=\\s*\"?([^\";]+)\"?"),
                                          QRegularExpression::CaseInsensitiveOption);
    const QString h = QString::fromLatin1(header);
    if (const auto m = star.match(h); m.hasMatch())
        return QUrl::fromPercentEncoding(m.captured(2).trimmed().toLatin1());
    if (const auto m = plain.match(h); m.hasMatch())
        return QString::fromUtf8(m.captured(1).trimmed().toLatin1());
    return {};
}

bool htmlish(const QByteArray &contentType)
{
    const QByteArray t = contentType.toLower();
    return t.isEmpty() || t.contains("html") || t.contains("xml") || t.startsWith("text/") || t.contains("json");
}

QFuture<QString> cookieAsync(const QList<CookieSource *> &sources, const QUrl &url)
{
    return QtConcurrent::run([sources, url] {
        for (CookieSource *c : sources) {
            QString v = c->cookieHeaderFor(url);
            if (!v.isEmpty())
                return v;
        }
        return QString();
    });
}

QNetworkRequest requestFor(const QUrl &url, const QString &cookie, const QUrl &referer, int timeoutMs)
{
    QNetworkRequest req(url);
    // every hop is ours: the Cookie is looked up again for each host a redirect names (it never follows blindly)
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(timeoutMs);
    req.setHeader(QNetworkRequest::UserAgentHeader, QByteArray(kUserAgent));
    req.setRawHeader("Accept", "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8");
    req.setRawHeader("Accept-Language", "zh-CN,zh;q=0.9,en;q=0.8");
    if (!cookie.isEmpty())
        req.setRawHeader("Cookie", cookie.toUtf8());
    if (referer.isValid())
        req.setRawHeader("Referer", referer.toEncoded());
    return req;
}

} // namespace

QString netdiskName(const QUrl &url)
{
    struct Disk { const char *re; const char *name; };
    static const Disk table[] = {
        {"(^|\\.)(pan|yun)\\.baidu\\.com$", "百度网盘"},
        {"(^|\\.)pan\\.quark\\.cn$", "夸克网盘"},
        {"(^|\\.)(aliyundrive\\.com|alipan\\.com)$", "阿里云盘"},
        {"(^|\\.)(123pan\\.com|123pan\\.cn|123684\\.com|123865\\.com|123912\\.com|123592\\.com)$", "123云盘"},
        {"(^|\\.)(lanzou[a-z]?\\.com|lanzn\\.com|ilanzou\\.com)$", "蓝奏云"},
        {"(^|\\.)pan\\.xunlei\\.com$", "迅雷云盘"},
        {"(^|\\.)cloud\\.189\\.cn$", "天翼云盘"},
        {"(^|\\.)(115\\.com|115cdn\\.com|anxia\\.com)$", "115网盘"},
        {"(^|\\.)(caiyun|yun)\\.139\\.com$", "移动云盘"},
        {"(^|\\.)drive\\.uc\\.cn$", "UC网盘"},
        {"(^|\\.)qfile\\.qq\\.com$", "QQ 闪传"},
        {"(^|\\.)mega\\.(nz|co\\.nz)$", "MEGA"},
        {"(^|\\.)(onedrive\\.live\\.com|1drv\\.ms|sharepoint\\.com)$", "OneDrive"},
        {"(^|\\.)drive\\.google\\.com$", "Google Drive"},
    };
    thread_local const auto disks = [] {
        QList<std::pair<QRegularExpression, QString>> out;
        for (const Disk &d : table)
            out.append({QRegularExpression(QLatin1String(d.re)), QString::fromUtf8(d.name)});
        return out;
    }();
    const QString host = url.host().toLower();
    if (host.isEmpty())
        return {};
    const QString path = url.path();
    if ((path.isEmpty() || path == QLatin1String("/")) && !url.hasQuery())
        return {};   // the site's home page, not a share
    for (const auto &[re, name] : disks) {
        if (re.match(host).hasMatch())
            return name;
    }
    return {};
}

QString fileNameOf(const QUrl &url)
{
    return QUrl::fromPercentEncoding(url.path(QUrl::FullyEncoded).section(u'/', -1).toUtf8());
}

QString normalizedUrl(const QString &url)
{
    const QUrl u(url.trimmed());
    if (!u.isValid() || u.scheme() == QLatin1String("magnet"))
        return url.trimmed();
    return u.adjusted(QUrl::RemoveFragment | QUrl::StripTrailingSlash | QUrl::NormalizePathSegments).toString();
}

QList<Downloadable> scanPage(const QString &html, const QUrl &pageUrl, QString *title)
{
    using K = Downloadable::Kind;
    const auto ci = QRegularExpression::CaseInsensitiveOption;
    const auto ciDot = ci | QRegularExpression::DotMatchesEverythingOption;
    QUrl base = pageUrl;
    if (const auto m = QRegularExpression(QStringLiteral("<base\\b[^>]*\\bhref\\s*=\\s*[\"']([^\"']+)"), ci).match(html);
        m.hasMatch())
        base = pageUrl.resolved(QUrl(decodeEntities(m.captured(1).trimmed())));
    if (title) {
        const auto m = QRegularExpression(QStringLiteral("<title[^>]*>(.*?)</title>"), ciDot).match(html);
        *title = m.hasMatch() ? textOf(m.captured(1)) : QString();
    }

    QList<Downloadable> out;
    QSet<QString> seen;
    const auto add = [&](Downloadable d) {
        const QUrl u(d.url);
        const QString key = d.kind == K::Netdisk ? normalizedUrl(u.adjusted(QUrl::RemoveQuery).toString())
                                                 : normalizedUrl(d.url);
        if (seen.contains(key))
            return;
        seen.insert(key);
        if (d.fileName.isEmpty() && (d.kind == K::File || d.kind == K::Media))
            d.fileName = fileNameOf(u);
        if (d.title.isEmpty() || d.title == d.url)
            d.title = d.fileName.isEmpty() ? d.url : d.fileName;
        out.append(std::move(d));
    };
    const auto classify = [&](const QString &raw, const QString &text, const QString &after) {
        const QString href = decodeEntities(raw.trimmed());
        if (href.isEmpty() || href.startsWith(u'#') || href.startsWith(QLatin1String("javascript:"), Qt::CaseInsensitive)
            || href.startsWith(QLatin1String("mailto:"), Qt::CaseInsensitive))
            return;
        Downloadable d;
        d.title = text;
        if (href.startsWith(QLatin1String("magnet:"), Qt::CaseInsensitive)) {
            d.kind = K::Magnet;
            d.url = href;
            const QString dn = QUrlQuery(QUrl(href)).queryItemValue(QStringLiteral("dn"), QUrl::FullyDecoded);
            if (d.title.isEmpty())
                d.title = dn.isEmpty() ? href.left(60) : dn;
            add(d);
            return;
        }
        const QUrl u = base.resolved(QUrl(href));
        if (u.scheme() != QLatin1String("http") && u.scheme() != QLatin1String("https"))
            return;
        d.url = u.toString(QUrl::FullyEncoded);
        if (const QString disk = netdiskName(u); !disk.isEmpty()) {
            d.kind = K::Netdisk;
            d.provider = disk;
            d.code = codeInQuery(u);
            if (d.code.isEmpty())
                d.code = codeNear(after);
            add(d);
            return;
        }
        const QString ext = extOf(u);
        if (mediaExts().contains(ext))
            d.kind = K::Media;
        else if (fileExts().contains(ext))
            d.kind = K::File;
        add(d);   // K::Link when neither: the caller tests it against the site resolvers
    };

    // <a href> with its text and what follows it (a 提取码 usually sits right after the link)
    const QRegularExpression anchor(QStringLiteral("<a\\b[^>]*?\\bhref\\s*=\\s*([\"'])(.*?)\\1[^>]*>(.*?)</a\\s*>"), ciDot);
    for (auto it = anchor.globalMatch(html); it.hasNext();) {
        const auto m = it.next();
        classify(m.captured(2), textOf(m.captured(3)), textOf(html.mid(m.capturedEnd(), 240)));
    }
    // media tags and meta (the generic media sniffer's rules)
    const QRegularExpression tag(QStringLiteral("<(video|source|audio)\\b[^>]*>"), ci);
    const QRegularExpression src(QStringLiteral("\\ssrc\\s*=\\s*[\"']([^\"']+)[\"']"), ci);
    const QRegularExpression type(QStringLiteral("\\stype\\s*=\\s*[\"']([^\"']+)[\"']"), ci);
    for (auto it = tag.globalMatch(html); it.hasNext();) {
        const QString t = it.next().captured(0);
        if (const auto s = src.match(t); s.hasMatch()) {
            const QUrl u = base.resolved(QUrl(decodeEntities(s.captured(1).trimmed())));
            if (u.scheme().startsWith(QLatin1String("http"))) {
                Downloadable d{K::Media, u.toString(QUrl::FullyEncoded)};
                d.mime = type.match(t).captured(1);
                add(d);
            }
        }
    }
    const QRegularExpression meta(QStringLiteral("<meta\\b[^>]*>"), ci);
    const QRegularExpression ogVideo(QStringLiteral("(property|name)\\s*=\\s*[\"'](og:video(:url|:secure_url)?|twitter:player:stream)[\"']"), ci);
    const QRegularExpression content(QStringLiteral("\\scontent\\s*=\\s*[\"']([^\"']+)[\"']"), ci);
    for (auto it = meta.globalMatch(html); it.hasNext();) {
        const QString t = it.next().captured(0);
        if (!ogVideo.match(t).hasMatch())
            continue;
        if (const auto c = content.match(t); c.hasMatch()) {
            const QUrl u = base.resolved(QUrl(decodeEntities(c.captured(1).trimmed())));
            if (u.scheme().startsWith(QLatin1String("http")))
                add(Downloadable{K::Media, u.toString(QUrl::FullyEncoded)});
        }
    }
    // quoted media urls in scripts: with a scheme or a path only (a bare "clip.mp4" is a label, #28)
    const QRegularExpression rooted(QStringLiteral("^(https?:)?//|^/"), ci);
    const QRegularExpression quoted(QStringLiteral("[\"'(]((?:https?:)?[^\"'()\\s<>]*\\.(?:m3u8|mp4|webm|mpd|flv|mkv|mov|m4v)(?:\\?[^\"'()\\s<>]*)?)[\"')]"), ci);
    for (auto it = quoted.globalMatch(html); it.hasNext();) {
        const QString raw = decodeEntities(it.next().captured(1)).replace(QLatin1String("\\/"), QLatin1String("/"));
        if (!rooted.match(raw).hasMatch())
            continue;
        const QUrl u = base.resolved(QUrl(raw));
        if (u.scheme().startsWith(QLatin1String("http")))
            add(Downloadable{K::Media, u.toString(QUrl::FullyEncoded)});
    }
    // netdisk shares written as plain text ("链接: https://pan.baidu.com/s/1abc 提取码: x1y2")
    const QString text = textOf(html);
    const QRegularExpression bare(QStringLiteral("https?://[^\\s\"'<>，。；、）)\\]]+"), ci);
    for (auto it = bare.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        const QUrl u(m.captured(0));
        if (netdiskName(u).isEmpty())
            continue;
        classify(m.captured(0), QString(), text.mid(m.capturedEnd(), 80));
    }
    return out;
}

// ---- PageDiscovery ----

struct PageDiscovery::Run {
    PageScan scan;
    QList<CookieSource *> sources;
    QString pageCookie;
    QElapsedTimer clock;
    bool aborted = false;
    QList<QPointer<QNetworkReply>> replies;
    QList<qsizetype> probeQueue;
    bool queued = false;
    int probing = 0;
};

PageDiscovery::PageDiscovery(Registry &registry, QObject *parent) : QObject(parent), m_registry(registry)
{
    qRegisterMetaType<hxidm::app::PageScan>();
}

void PageDiscovery::run(const QUrl &page)
{
    abort();
    auto run = std::make_shared<Run>();
    run->scan.page = page;
    run->scan.finalUrl = page;
    run->sources = m_registry.cookieSources();
    run->clock.start();
    m_run = run;
    fetch(run, page, 0);
}

void PageDiscovery::abort()
{
    if (!m_run)
        return;
    m_run->aborted = true;
    for (const auto &r : std::as_const(m_run->replies)) {
        if (r)
            r->abort();
    }
    m_run.reset();
}

void PageDiscovery::fetch(std::shared_ptr<Run> run, const QUrl &url, int hop)
{
    cookieAsync(run->sources, url).then(this, [this, run, url, hop](const QString &cookie) {
        if (run->aborted)
            return;
        if (hop == 0) {
            run->pageCookie = cookie;
            run->scan.sentCookie = !cookie.isEmpty();
        }
        QNetworkReply *reply = m_nam.get(requestFor(url, cookie, {}, m_timeoutMs));
        run->replies.append(reply);
        // the tab itself is a file: keep its name and size, do not download it here
        connect(reply, &QNetworkReply::metaDataChanged, this, [run, reply] {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status < 200 || status >= 300)
                return;
            const QByteArray disposition = reply->rawHeader("Content-Disposition");
            if (htmlish(reply->header(QNetworkRequest::ContentTypeHeader).toByteArray())
                && !disposition.toLower().startsWith("attachment"))
                return;
            Downloadable d{Downloadable::Kind::File, reply->url().toString(QUrl::FullyEncoded)};
            d.fileName = dispositionName(disposition);
            if (d.fileName.isEmpty())
                d.fileName = fileNameOf(reply->url());
            d.title = d.fileName;
            d.size = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
            if (d.size <= 0)
                d.size = -1;
            run->scan.pageIsFile = true;
            run->scan.items = {d};
            reply->abort();
        });
        connect(reply, &QNetworkReply::finished, this, [this, run, reply, hop] { onPage(run, reply, hop); });
    });
}

void PageDiscovery::onPage(std::shared_ptr<Run> run, QNetworkReply *reply, int hop)
{
    reply->deleteLater();
    if (run->aborted)
        return;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (run->scan.pageIsFile) {
        done(run);
        return;
    }
    const QUrl location = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
    if (status >= 300 && status < 400 && location.isValid()) {
        if (hop >= kMaxHops) {
            run->scan.error = QStringLiteral("重定向太多");
            resolveSite(run);
            return;
        }
        const QUrl next = reply->url().resolved(location);
        run->scan.finalUrl = next;
        fetch(run, next, hop + 1);
        return;
    }
    if (reply->error() != QNetworkReply::NoError && status == 0) {
        run->scan.error = reply->errorString();
        resolveSite(run);
        return;
    }
    if (status >= 400)
        run->scan.error = QStringLiteral("HTTP %1").arg(status);
    const QByteArray body = reply->read(kMaxPage);
    const QUrl base = reply->url();
    QtConcurrent::run([body, base] {
        QStringDecoder decoder = QStringDecoder::decoderForHtml(body);
        const QString html = decoder.isValid() ? QString(decoder.decode(body)) : QString::fromUtf8(body);
        PageScan s;
        s.items = scanPage(html, base, &s.title);
        return s;
    }).then(this, [this, run](const PageScan &s) {
        if (run->aborted)
            return;
        run->scan.title = s.title;
        run->scan.items = s.items;
        resolveSite(run);
    });
}

void PageDiscovery::resolveSite(std::shared_ptr<Run> run)
{
    QList<Resolver *> site;
    for (Resolver *r : m_registry.resolversFor(run->scan.page)) {
        if (r->priority() >= 0)   // a catch-all page sniffer (negative) is what scanPage already does
            site.append(r);
    }
    askResolver(run, site, 0);
}

void PageDiscovery::askResolver(std::shared_ptr<Run> run, QList<Resolver *> resolvers, qsizetype index)
{
    if (run->aborted)
        return;
    if (index >= resolvers.size()) {
        matchLinks(run);
        return;
    }
    Resolver *r = resolvers[index];
    QHash<QString, QString> headers;
    if (!run->pageCookie.isEmpty())
        headers.insert(QStringLiteral("Cookie"), run->pageCookie);
    r->resolve(run->scan.page, headers).then(this, [this, run, resolvers, index, r](const ResolveResult &res) {
        if (run->aborted)
            return;
        if (!res.error.isEmpty() || res.items.isEmpty()) {
            if (!res.error.isEmpty()) {
                run->scan.siteError = QStringLiteral("%1: %2").arg(r->name(), res.error);
                run->scan.needsLogin = run->scan.needsLogin || res.needsLogin;
            }
            askResolver(run, resolvers, index + 1);
            return;
        }
        run->scan.siteError.clear();
        run->scan.needsLogin = false;
        QSet<QString> fromSite;
        QList<Downloadable> site;
        for (qsizetype i = 0; i < res.items.size(); ++i) {
            const ResolvedItem &it = res.items[i];
            Downloadable d{Downloadable::Kind::Site, it.url};
            d.title = it.title.isEmpty() ? it.url : it.title;
            d.size = it.size;
            d.mime = it.mime;
            d.provider = r->name();
            d.siteIndex = int(i);
            d.code = it.extra.value(QStringLiteral("share.code")).toString();
            fromSite.insert(normalizedUrl(QUrl(it.url).adjusted(QUrl::RemoveQuery).toString()));
            site.append(d);
        }
        // the page's own links the resolver already gave (a share with its code) are shown once, as its items
        QList<Downloadable> rest;
        for (const Downloadable &d : std::as_const(run->scan.items)) {
            if (!fromSite.contains(normalizedUrl(QUrl(d.url).adjusted(QUrl::RemoveQuery).toString())))
                rest.append(d);
        }
        run->scan.items = site + rest;
        matchLinks(run);
    });
}

void PageDiscovery::matchLinks(std::shared_ptr<Run> run)
{
    using K = Downloadable::Kind;
    const bool siteResolved = std::any_of(run->scan.items.cbegin(), run->scan.items.cend(),
                                          [](const Downloadable &d) { return d.kind == K::Site; });
    QList<Downloadable> out;
    qsizetype pages = 0;
    for (Downloadable d : std::as_const(run->scan.items)) {
        if (d.kind != K::Link) {
            out.append(d);
            continue;
        }
        // links to pages a site resolver takes (an article list): only when the page itself was not resolved
        if (siteResolved || pages >= kMaxSitePages || normalizedUrl(d.url) == normalizedUrl(run->scan.page.toString()))
            continue;
        for (Resolver *r : m_registry.resolversFor(QUrl(d.url))) {
            if (r->priority() < 0)
                continue;
            d.kind = K::SitePage;
            d.provider = r->name();
            out.append(d);
            ++pages;
            break;
        }
    }
    run->scan.items = out;
    probe(run);
}

void PageDiscovery::probe(std::shared_ptr<Run> run)
{
    using K = Downloadable::Kind;
    if (m_probe && !run->queued) {
        run->queued = true;
        for (qsizetype i = 0; i < run->scan.items.size() && run->probeQueue.size() < kMaxProbes; ++i) {
            const Downloadable &d = run->scan.items[i];
            const QString ext = extOf(QUrl(d.url));
            if ((d.kind == K::File || d.kind == K::Media) && d.size < 0 && ext != QLatin1String("m3u8")
                && ext != QLatin1String("mpd"))
                run->probeQueue.append(i);
        }
    }
    if (run->probeQueue.isEmpty() && run->probing == 0) {
        done(run);
        return;
    }
    while (run->probing < kProbeParallel && !run->probeQueue.isEmpty()) {
        const qsizetype i = run->probeQueue.takeFirst();
        ++run->probing;
        probeOne(run, i, QUrl(run->scan.items[i].url), 0);
    }
}

void PageDiscovery::probeOne(std::shared_ptr<Run> run, qsizetype index, const QUrl &url, int hop)
{
    cookieAsync(run->sources, url).then(this, [this, run, index, url, hop](const QString &cookie) {
        if (run->aborted)
            return;
        QNetworkReply *reply = m_nam.head(requestFor(url, cookie, run->scan.finalUrl, m_timeoutMs));
        run->replies.append(reply);
        connect(reply, &QNetworkReply::finished, this, [this, run, index, reply, hop] {
            reply->deleteLater();
            if (run->aborted)
                return;
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QUrl location = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
            if (status >= 300 && status < 400 && location.isValid() && hop < kMaxHops) {
                probeOne(run, index, reply->url().resolved(location), hop + 1);
                return;
            }
            if (status >= 200 && status < 300 && index < run->scan.items.size()) {
                Downloadable &d = run->scan.items[index];
                const qint64 len = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
                if (len > 0)
                    d.size = len;
                if (const QString n = dispositionName(reply->rawHeader("Content-Disposition")); !n.isEmpty()) {
                    if (d.title == d.fileName)
                        d.title = n;
                    d.fileName = n;
                }
            }
            --run->probing;
            if (run->probeQueue.isEmpty() && run->probing == 0)
                done(run);
            else
                probe(run);
        });
    });
}

void PageDiscovery::done(std::shared_ptr<Run> run)
{
    if (run->aborted)
        return;
    run->aborted = true;   // late replies are ignored
    if (!run->scan.error.isEmpty() && !run->scan.items.isEmpty() && run->scan.pageIsFile)
        run->scan.error.clear();
    run->scan.elapsedMs = run->clock.elapsed();
    if (m_run == run)
        m_run.reset();
    emit finished(run->scan);
}

} // namespace hxidm::app
