#include "BrowserModel.h"

#include "AppSettings.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QTimer>
#include <QUrlQuery>
#include <QtConcurrent/QtConcurrentRun>

namespace hxidm::app {

namespace {
using K = Downloadable::Kind;

QString kindId(K k)
{
    switch (k) {
    case K::File: return QStringLiteral("file");
    case K::Media: return QStringLiteral("media");
    case K::Netdisk: return QStringLiteral("netdisk");
    case K::Magnet: return QStringLiteral("magnet");
    case K::Site: return QStringLiteral("site");
    case K::SitePage: return QStringLiteral("sitepage");
    case K::Link: return QStringLiteral("link");
    }
    return {};
}

QString kindText(const Downloadable &d)
{
    switch (d.kind) {
    case K::File: return QStringLiteral("文件");
    case K::Media: return QStringLiteral("媒体");
    case K::Netdisk: return d.provider;
    case K::Magnet: return QStringLiteral("磁力");
    case K::Site: return QStringLiteral("站点解析 · %1").arg(d.provider);
    case K::SitePage: return QStringLiteral("站点页面 · %1").arg(d.provider);
    case K::Link: return QStringLiteral("链接");
    }
    return {};
}

QString statusText(const QString &s)
{
    if (s == QLatin1String("downloaded"))
        return QStringLiteral("已下载");
    if (s == QLatin1String("task"))
        return QStringLiteral("已在任务中");
    if (s == QLatin1String("exists"))
        return QStringLiteral("文件夹里已有");
    if (s == QLatin1String("dup"))
        return QStringLiteral("其他标签页已有");
    return {};
}

// the de-dup key: a share is the same share with or without ?pwd=
QString dedupKey(const Downloadable &d)
{
    if (d.kind == K::Netdisk)
        return normalizedUrl(QUrl(d.url).adjusted(QUrl::RemoveQuery).toString());
    return normalizedUrl(d.url);
}

QString withCode(const Downloadable &d)
{
    if (d.kind != K::Netdisk || d.code.isEmpty())
        return d.url;
    QUrl u(d.url);
    QUrlQuery q(u);
    if (q.hasQueryItem(QStringLiteral("pwd")))
        return d.url;
    q.addQueryItem(QStringLiteral("pwd"), d.code);
    u.setQuery(q);
    return u.toString(QUrl::FullyEncoded);
}
} // namespace

BrowserModel::BrowserModel(TaskManager *tasks, AppSettings *settings, QObject *parent)
    : QObject(parent), m_tm(tasks), m_settings(settings)
{
    m_flush = new QTimer(this);
    m_flush->setSingleShot(true);
    m_flush->setInterval(250);
    connect(m_flush, &QTimer::timeout, this, &BrowserModel::flushItems);
    auto *again = new QTimer(this);   // task list changes: statuses follow, at most 4 times a second
    again->setSingleShot(true);
    again->setInterval(250);
    connect(again, &QTimer::timeout, this, [this] {
        if (updateStatus())
            touchItems();
    });
    const auto soon = [this, again] {
        if (!m_items.isEmpty() && !again->isActive())
            again->start();
    };
    connect(m_tm, &TaskManager::taskAdded, this, soon);
    connect(m_tm, &TaskManager::taskRemoved, this, soon);
    connect(m_tm, &TaskManager::event, this, [soon](const TaskEvent &e) {
        if (e.kind == TaskEvent::Kind::Completed)
            soon();
    });
}

BrowserModel::~BrowserModel()
{
    for (auto &[url, d] : m_running)
        d->abort();
}

QString BrowserModel::note() const
{
    return available() ? m_note : QStringLiteral("没有浏览器会话插件: 在「插件」页启用「浏览器会话 (Firefox)」 (演示模式没有)");
}

bool BrowserModel::available() const
{
    return !m_tm->registry().cookieSources().isEmpty();
}

void BrowserModel::refreshTabs()
{
    const QList<CookieSource *> sources = m_tm->registry().cookieSources();
    const int gen = ++m_tabsGen;
    m_loadingTabs = true;
    emit changed();
    // a session file of hundreds of tabs is decoded and parsed here, never on the UI thread
    QtConcurrent::run([sources] {
        QElapsedTimer t;
        t.start();
        QList<BrowserPage> pages;
        for (CookieSource *c : sources)
            pages += c->openPages();
        return std::make_pair(pages, int(t.elapsed()));
    }).then(this, [this, gen, sources](const std::pair<QList<BrowserPage>, int> &r) {
        if (gen != m_tabsGen)
            return;
        m_flush->stop();
        m_itemsDirty = false;   // rebuilt below
        m_loadingTabs = false;
        m_tabsMs = r.second;
        QList<Tab> tabs;
        QSet<QString> seen;
        for (const BrowserPage &p : r.first) {
            if (seen.contains(p.url))
                continue;   // the same page open twice is one row
            seen.insert(p.url);
            Tab t;
            t.page = p;
            if (Tab *old = findTab(p.url)) {
                t.state = old->state;
                t.error = old->error;
                t.needsLogin = old->needsLogin;
                t.scan = old->scan;
            }
            tabs.append(t);
        }
        m_tabs = tabs;
        m_exists.clear();
        m_note = sources.isEmpty() ? QStringLiteral("没有浏览器会话插件: 在「插件」页启用「浏览器会话 (Firefox)」")
               : m_tabs.isEmpty()  ? QStringLiteral("没找到 Firefox 打开的网页 (火狐没在运行, 或配置目录不对: 插件设置里可指定)")
                                   : QString();
        rebuildItems();
        touchTabs();
        touchItems();
        emit tabsLoaded();
        emit changed();
    });
}

void BrowserModel::touchTabs()
{
    m_tabsList.reset();
    emit tabsChanged();
}

void BrowserModel::touchItems()
{
    m_itemsList.reset();
    m_tabsList.reset();   // a tab's count is its items
    emit itemsChanged();
    emit tabsChanged();
}

bool BrowserModel::fileExists(const QString &path, qint64 size)
{
    if (!m_existsAge.isValid() || m_existsAge.hasExpired(3000)) {
        m_exists.clear();
        m_existsAge.start();
    }
    const QString key = path + u'\n' + QString::number(size);
    if (auto it = m_exists.constFind(key); it != m_exists.cend())
        return *it;
    const QFileInfo fi(path);
    const bool yes = fi.isFile() && fi.size() == size;
    m_exists.insert(key, yes);
    return yes;
}

BrowserModel::Tab *BrowserModel::findTab(const QString &url)
{
    for (Tab &t : m_tabs) {
        if (t.page.url == url)
            return &t;
    }
    return nullptr;
}

void BrowserModel::discover(const QVariantList &tabUrls)
{
    QStringList urls;
    for (const QVariant &v : tabUrls)
        urls.append(v.toString());
    if (urls.isEmpty()) {
        for (const Tab &t : std::as_const(m_tabs))
            urls.append(t.page.url);
    }
    for (const QString &u : std::as_const(urls)) {
        Tab *t = findTab(u);
        if (!t || m_queue.contains(u) || m_running.count(u))
            continue;
        t->state = QStringLiteral("loading");
        t->error.clear();
        m_queue.append(u);
    }
    pump();
    touchTabs();
    emit changed();
}

void BrowserModel::pump()
{
    while (int(m_running.size()) < kParallel && !m_queue.isEmpty()) {
        const QString url = m_queue.takeFirst();
        auto d = std::make_unique<PageDiscovery>(m_tm->registry());
        d->setProbeSizes(m_probe);
        connect(d.get(), &PageDiscovery::finished, this, [this, url](const PageScan &scan) { onScan(url, scan); });
        PageDiscovery *raw = d.get();
        m_running.emplace(url, std::move(d));
        raw->run(QUrl(url));
    }
}

void BrowserModel::onScan(const QString &tab, const PageScan &scan)
{
    if (auto it = m_running.find(tab); it != m_running.end()) {
        it->second.release()->deleteLater();   // we are inside its signal
        m_running.erase(it);
    }
    if (Tab *t = findTab(tab)) {
        t->scan = scan;
        t->needsLogin = scan.needsLogin;
        t->error = !scan.siteError.isEmpty() ? scan.siteError : scan.items.isEmpty() ? scan.error : QString();
        t->state = t->error.isEmpty() ? QStringLiteral("done") : QStringLiteral("error");
    }
    pump();
    m_itemsDirty = true;
    if (!busy())
        flushItems();   // the last page: show it now
    else if (!m_flush->isActive())
        m_flush->start();
    emit pageDone(tab);
}

void BrowserModel::flushItems()
{
    m_flush->stop();
    if (!m_itemsDirty)
        return;
    m_itemsDirty = false;
    rebuildItems();
    touchItems();
    emit changed();
}

void BrowserModel::rebuildItems()
{
    QSet<QString> checked;
    for (const Item &i : std::as_const(m_items)) {
        if (i.checked)
            checked.insert(i.key);
    }
    m_items.clear();
    for (const Tab &t : std::as_const(m_tabs)) {
        if (!t.scan)
            continue;
        for (const Downloadable &d : t.scan->items) {
            Item i;
            i.tab = t.page.url;
            i.d = d;
            i.key = t.page.url + u'\n' + kindId(d.kind) + u'\n' + d.url + u'\n' + QString::number(d.siteIndex);
            i.checked = checked.contains(i.key);
            m_items.append(i);
        }
    }
    updateStatus();
}

bool BrowserModel::updateStatus()
{
    // what the task list already has: by url, and per page task the files it holds
    QHash<QString, bool> byUrl;               // url -> finished
    QHash<QString, QSet<QString>> pageFiles;  // page url -> file paths of its task
    for (const TaskSnapshot &t : m_tm->tasks()) {
        const bool finished = t.state == TaskState::Completed || t.state == TaskState::Seeding;
        const QString key = normalizedUrl(t.spec.source);
        byUrl[key] = byUrl.value(key) || finished;
        QSet<QString> &files = pageFiles[key];
        for (const FileEntry &f : t.files)
            files.insert(f.path);
        if (!t.displayName.isEmpty())
            files.insert(t.displayName);
    }
    const QDir dir(m_settings->value(QStringLiteral("download/dir")).toString());
    QSet<QString> seen;
    bool moved = false;
    for (Item &i : m_items) {
        const Downloadable &d = i.d;
        QString status = QStringLiteral("new");
        const QString key = dedupKey(d);
        const QString withPwd = normalizedUrl(withCode(d));
        if (d.kind == K::Site && pageFiles.contains(normalizedUrl(i.tab))) {
            const QSet<QString> &files = pageFiles.value(normalizedUrl(i.tab));
            const QString leaf = d.title.section(u'/', -1);
            const bool has = std::any_of(files.cbegin(), files.cend(), [&](const QString &p) {
                return p == d.title || p.section(u'/', -1) == leaf;
            });
            if (has)
                status = byUrl.value(normalizedUrl(i.tab)) ? QStringLiteral("downloaded") : QStringLiteral("task");
        }
        if (status == QLatin1String("new")) {
            for (const QString &k : {key, withPwd}) {
                if (byUrl.contains(k)) {
                    status = byUrl.value(k) ? QStringLiteral("downloaded") : QStringLiteral("task");
                    break;
                }
            }
        }
        if (status == QLatin1String("new") && d.size > 0 && !dir.path().isEmpty()) {
            for (const QString &name : {d.fileName, d.title}) {
                if (name.isEmpty())
                    continue;
                if (fileExists(dir.filePath(name), d.size)) {
                    status = QStringLiteral("exists");
                    break;
                }
            }
        }
        if (status == QLatin1String("new") && seen.contains(key))
            status = QStringLiteral("dup");
        seen.insert(key);
        moved = moved || i.status != status;
        i.status = status;
    }
    return moved;
}

QVariantList BrowserModel::tabs() const
{
    if (m_tabsList)
        return *m_tabsList;
    QHash<QString, int> counts;
    for (const Item &i : m_items)
        ++counts[i.tab];
    QVariantList out;
    for (const Tab &t : m_tabs) {
        out.append(QVariantMap{{QStringLiteral("url"), t.page.url},
                               {QStringLiteral("title"), t.page.title.isEmpty() ? t.page.url : t.page.title},
                               {QStringLiteral("window"), t.page.window},
                               {QStringLiteral("index"), t.page.index},
                               {QStringLiteral("active"), t.page.active},
                               {QStringLiteral("state"), t.state},
                               {QStringLiteral("error"), t.error},
                               {QStringLiteral("needsLogin"), t.needsLogin},
                               {QStringLiteral("sentCookie"), t.scan ? t.scan->sentCookie : false},
                               {QStringLiteral("count"), counts.value(t.page.url)}});
    }
    m_tabsList = out;
    return out;
}

QVariantList BrowserModel::items() const
{
    if (m_itemsList)
        return *m_itemsList;
    QVariantList out;
    out.reserve(m_items.size());
    for (const Item &i : m_items) {
        out.append(QVariantMap{{QStringLiteral("key"), i.key},
                               {QStringLiteral("tab"), i.tab},
                               {QStringLiteral("kind"), kindId(i.d.kind)},
                               {QStringLiteral("kindText"), kindText(i.d)},
                               {QStringLiteral("url"), i.d.url},
                               {QStringLiteral("title"), i.d.title},
                               {QStringLiteral("fileName"), i.d.fileName},
                               {QStringLiteral("code"), i.d.code},
                               {QStringLiteral("provider"), i.d.provider},
                               {QStringLiteral("size"), double(i.d.size)},
                               {QStringLiteral("checked"), i.checked},
                               {QStringLiteral("status"), i.status},
                               {QStringLiteral("statusText"), statusText(i.status)}});
    }
    m_itemsList = out;
    return out;
}

int BrowserModel::checkedCount() const
{
    return int(std::count_if(m_items.cbegin(), m_items.cend(), [](const Item &i) { return i.checked; }));
}

void BrowserModel::setChecked(const QString &key, bool on)
{
    flushItems();
    for (Item &i : m_items) {
        if (i.key == key && i.checked != on) {
            i.checked = on;
            m_itemsList.reset();
            emit itemsChanged();
            return;
        }
    }
}

void BrowserModel::checkAll(const QString &tab, bool on)
{
    flushItems();
    for (Item &i : m_items) {
        if (!tab.isEmpty() && i.tab != tab)
            continue;
        i.checked = on && i.status == QLatin1String("new");
    }
    m_itemsList.reset();
    emit itemsChanged();
}

int BrowserModel::downloadChecked(const QString &dirIn)
{
    flushItems();
    const QString dir = dirIn.isEmpty() ? m_settings->value(QStringLiteral("download/dir")).toString() : dirIn;
    const QVariant connections = m_settings->value(QStringLiteral("download/connections"));
    const auto specFor = [&](const QString &source) {
        TaskSpec spec;
        spec.source = source;
        spec.saveDir = dir;
        if (connections.isValid())
            spec.options.insert(QStringLiteral("maxConnections"), connections);
        return spec;
    };
    int count = 0;
    // a site's items go back through its resolver as one task of the page (the normal add path: login cookie,
    // group name, passwords), with the picked indices as wantedFiles
    QHash<QString, QVariantList> sitePick;
    QHash<QString, int> siteTotal;
    QStringList siteOrder;
    for (const Item &i : std::as_const(m_items)) {
        if (i.d.kind == K::Site)
            ++siteTotal[i.tab];
    }
    for (Item &i : m_items) {
        if (!i.checked)
            continue;
        i.checked = false;
        if (i.d.kind == K::Site) {
            if (!sitePick.contains(i.tab))
                siteOrder.append(i.tab);
            sitePick[i.tab].append(i.d.siteIndex);
            continue;
        }
        TaskSpec spec = specFor(withCode(i.d));
        if (i.d.kind == K::File || i.d.kind == K::Media)
            spec.headers.insert(QStringLiteral("Referer"), i.tab);
        if (m_tm->add(spec).valid())
            ++count;
    }
    for (const QString &tab : std::as_const(siteOrder)) {
        TaskSpec spec = specFor(tab);
        if (sitePick.value(tab).size() < siteTotal.value(tab))
            spec.options.insert(QStringLiteral("wantedFiles"), sitePick.value(tab));
        if (m_tm->add(spec).valid())
            ++count;
    }
    updateStatus();
    touchItems();
    emit added(count);
    emit changed();
    return count;
}

} // namespace hxidm::app
