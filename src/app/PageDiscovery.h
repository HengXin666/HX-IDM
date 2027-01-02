// What one web page offers to download: fetched with the user's browser cookie (Registry cookie sources), scanned
// off the UI thread, asked of the site resolvers that match it, and sized with HEAD.
//   PageDiscovery d(registry);
//   connect(&d, &PageDiscovery::finished, ...);   d.run(QUrl("https://example.com/post/1"));
// scanPage() is the pure part: direct file links (by extension), media (<video>/<source>/og:video, quoted .m3u8 /
// .mp4 like the generic media sniffer), netdisk shares (with the 提取码 next to them), magnets, and the other links
// as Kind::Link for the caller to test against resolvers. Cookie values never go to logs.
#pragma once

#include <hxidm/services.h>

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <memory>

class QNetworkReply;

namespace hxidm::app {

struct Downloadable {
    enum class Kind : std::uint8_t { File, Media, Netdisk, Magnet, Site, SitePage, Link };
    Kind kind = Kind::Link;
    QString url;
    QString title;           // link text, resolver title or file name
    QString fileName;        // from the url or Content-Disposition
    QString code;            // netdisk 提取码 found next to the link or in ?pwd=
    QString provider;        // netdisk name ("夸克网盘") or the resolver's name
    QString mime;
    qint64 size = -1;
    int siteIndex = -1;      // Kind::Site: index in the resolver's result (options.wantedFiles)
};

struct PageScan {
    QUrl page;
    QUrl finalUrl;           // after redirects
    QString title;
    QList<Downloadable> items;
    QString error;           // the page could not be fetched
    QString siteError;       // a matching site resolver declined ("needs login: …")
    bool needsLogin = false;
    bool pageIsFile = false; // the tab itself is a download (items has that one file)
    bool sentCookie = false;
    qint64 elapsedMs = 0;
};

QString netdiskName(const QUrl &url);   // "百度网盘" ... for a share link; empty otherwise
QString fileNameOf(const QUrl &url);
QString normalizedUrl(const QString &url);   // no fragment, no trailing slash: the de-dup key
QList<Downloadable> scanPage(const QString &html, const QUrl &base, QString *title = nullptr);

class PageDiscovery : public QObject {
    Q_OBJECT
public:
    explicit PageDiscovery(Registry &registry, QObject *parent = nullptr);
    void setProbeSizes(bool on) { m_probe = on; }
    void setTimeout(int ms) { m_timeoutMs = ms; }
    void run(const QUrl &page);
    void abort();

signals:
    void finished(const hxidm::app::PageScan &scan);

private:
    struct Run;
    void fetch(std::shared_ptr<Run> run, const QUrl &url, int hop);
    void onPage(std::shared_ptr<Run> run, QNetworkReply *reply, int hop);
    void resolveSite(std::shared_ptr<Run> run);
    void askResolver(std::shared_ptr<Run> run, QList<Resolver *> resolvers, qsizetype index);
    void matchLinks(std::shared_ptr<Run> run);
    void probe(std::shared_ptr<Run> run);
    void probeOne(std::shared_ptr<Run> run, qsizetype index, const QUrl &url, int hop);
    void done(std::shared_ptr<Run> run);

    Registry &m_registry;
    QNetworkAccessManager m_nam;
    std::shared_ptr<Run> m_run;
    bool m_probe = true;
    int m_timeoutMs = 15000;
};

} // namespace hxidm::app

Q_DECLARE_METATYPE(hxidm::app::PageScan)
