// BrowserModel (app.browser): the 浏览器 page. Tabs open in the user's browser (CookieSource::openPages, read off
// the UI thread), what each page offers (PageDiscovery, up to kParallel pages at once) with a check per item —
// nothing starts by itself — and the de-dup status of each item: already a task (same url), already in the
// download folder (same file name and size), or found in another tab too.
//   QML: app.browser.refreshTabs(); app.browser.discover([]) (all) / discover([url]); app.browser.setChecked(key, true)
//        app.browser.downloadChecked() -> tasks added
// tabs: [{ url, title, window, index, active, state: "" | "loading" | "done" | "error", error, count, needsLogin }]
// items: [{ key, tab, kind, kindText, url, title, code, provider, size, checked, status, statusText }]
//   status: "new" | "task" (a task has this url) | "downloaded" (that task finished) | "exists" (same name + size in
//   the download folder) | "dup" (an earlier tab has it; only that one counts for 全选)
#pragma once

#include "PageDiscovery.h"

#include <QElapsedTimer>
#include <QObject>
#include <QVariantList>
#include <map>
#include <optional>
#include <memory>

namespace hxidm::app {

class AppSettings;

class BrowserModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool loadingTabs READ loadingTabs NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString note READ note NOTIFY changed)
    Q_PROPERTY(QVariantList tabs READ tabs NOTIFY changed)
    Q_PROPERTY(QVariantList items READ items NOTIFY changed)
    Q_PROPERTY(int checkedCount READ checkedCount NOTIFY changed)
    Q_PROPERTY(int tabsMs READ tabsMs NOTIFY changed)   // how long the last tab listing took (off the UI thread)
public:
    static constexpr int kParallel = 3;

    BrowserModel(TaskManager *tasks, AppSettings *settings, QObject *parent = nullptr);
    ~BrowserModel() override;

    bool available() const;
    bool loadingTabs() const { return m_loadingTabs; }
    bool busy() const { return !m_queue.isEmpty() || !m_running.empty(); }
    QString note() const;
    QVariantList tabs() const;
    QVariantList items() const;
    int checkedCount() const;
    int tabsMs() const { return m_tabsMs; }

    Q_INVOKABLE void refreshTabs();
    Q_INVOKABLE void discover(const QVariantList &tabUrls);   // empty = every tab
    Q_INVOKABLE void setChecked(const QString &key, bool on);
    // every item of tab (all tabs when empty) that is not already downloaded / duplicated; on=false clears them
    Q_INVOKABLE void checkAll(const QString &tab, bool on);
    Q_INVOKABLE int downloadChecked(const QString &dir = {});
    void setProbeSizes(bool on) { m_probe = on; }

signals:
    void changed();
    void tabsLoaded();
    void pageDone(const QString &url);
    void added(int count);

private:
    struct Tab {
        BrowserPage page;
        QString state, error;
        bool needsLogin = false;
        std::optional<PageScan> scan;
    };
    struct Item {
        QString key, tab;
        Downloadable d;
        bool checked = false;
        QString status;
    };
    void pump();
    void onScan(const QString &tab, const PageScan &scan);
    void rebuildItems();
    void updateStatus();
    Tab *findTab(const QString &url);

    TaskManager *m_tm;
    AppSettings *m_settings;
    QList<Tab> m_tabs;
    QList<Item> m_items;
    QStringList m_queue;
    std::map<QString, std::unique_ptr<PageDiscovery>> m_running;
    QString m_note;
    bool m_loadingTabs = false;
    bool m_probe = true;
    int m_tabsMs = -1;
    int m_tabsGen = 0;
};

} // namespace hxidm::app
