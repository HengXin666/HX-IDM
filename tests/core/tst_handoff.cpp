// Resolver metadata reaches the task (options group.name / unpack.password / share.code), and an item that is a
// page or share of its own (a 网盘 link on an article page, an article on a list page) becomes a task of its own,
// resolved again, carrying the group name and passwords (#32).
#include "TestEngine.h"

#include <core/ResolvedItems.h>
#include <core/core.h>

#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using namespace hxidm::core;
using namespace hxidm::test;
using namespace std::chrono_literals;

#define STATE(m, id) hxidm::stateName((m)->task(id) ? (m)->task(id)->state : TaskState::Failed)
#define S(x) hxidm::stateName(TaskState::x)

namespace {
// Items by the url asked for (query included), on one host
class MapResolver : public Resolver {
public:
    MapResolver(QString id, QString host) : m_id(std::move(id)), m_host(std::move(host)) {}
    QHash<QString, QList<ResolvedItem>> pages;
    QStringList asked;
    QString id() const override { return m_id; }
    QString name() const override { return m_id; }
    int priority() const override { return 5; }
    bool matches(const QUrl &u) const override { return u.host() == m_host; }
    QFuture<ResolveResult> resolve(const QUrl &u, const QHash<QString, QString> &) override
    {
        asked << u.toString();
        const auto it = pages.constFind(u.toString());
        if (it == pages.cend())
            return QtFuture::makeReadyValueFuture(ResolveResult{{}, QStringLiteral("no page"), false});
        return QtFuture::makeReadyValueFuture(ResolveResult{*it, {}, false});
    }

private:
    QString m_id, m_host;
};

ResolvedItem item(const QString &title, const QString &url, qint64 size, const QVariantMap &extra)
{
    ResolvedItem i{title, url, size};
    i.extra = extra;
    return i;
}

const QVariantMap kArticle{{"group.name", "文章"}, {"unpack.password", "p1"}};
} // namespace

class TstHandoff : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        m_engine.stats = {};
        for (MapResolver *r : {&m_page, &m_share}) {
            r->pages.clear();
            r->asked.clear();
        }
    }
    void cleanup() { m_dir.reset(); }
    void liftHelpers();
    void singleItemKeepsItsMetadata();
    void shareOnAPageGetsItsOwnTask();
    void onlyAShareGoesOnInPlace();
    void listPageArticlesBecomeTasks();

private:
    std::unique_ptr<TaskManagerImpl> make()
    {
        TaskManagerOptions o;
        o.dataDir = m_dir->path();
        o.pollInterval = 20ms;
        o.resumeSaveInterval = 30ms;
        o.retryBase = 10ms;
        auto m = makeTaskManagerImpl(std::move(o));
        m->registry().addEngine(&m_engine);
        m->registry().addResolver(&m_page);
        m->registry().addResolver(&m_share);
        return m;
    }
    static TaskId other(TaskManagerImpl &m, TaskId id)
    {
        for (const auto &t : m.tasks())
            if (t.id != id)
                return t.id;
        return {};
    }
    std::unique_ptr<QTemporaryDir> m_dir;
    TestEngine m_engine;
    MapResolver m_page{QStringLiteral("page"), QStringLiteral("page.test")};
    MapResolver m_share{QStringLiteral("share"), QStringLiteral("share.test")};
};

void TstHandoff::liftHelpers()
{
    TaskSpec s;
    s.options.insert("unpack.password", "mine");
    liftItemMeta(s, item("a", "x", 1, {{"group.name", " G "}, {"unpack.password", "p1\nmine\n p2 "}, {"share.code", "c"}}));
    QCOMPARE(s.options.value("group.name").toString(), QStringLiteral("G"));
    QCOMPARE(s.options.value("unpack.password").toString(), QStringLiteral("mine\np1\np2"));
    QCOMPARE(s.options.value("share.code").toString(), QStringLiteral("c"));
    liftItemMeta(s, item("b", "y", 1, {{"group.name", "other"}}));   // the task's own value wins
    QCOMPARE(s.options.value("group.name").toString(), QStringLiteral("G"));

    TaskSpec g;
    liftGroupMeta(g, {item("a", "x", 1, kArticle), item("b", "y", 1, {{"unpack.password", "p2"}})});
    QCOMPARE(g.options.value("group.name").toString(), QStringLiteral("文章"));
    QCOMPARE(g.options.value("unpack.password").toString(), QStringLiteral("p1\np2"));
    TaskSpec mixed;
    liftGroupMeta(mixed, {item("a", "x", 1, {{"group.name", "A"}}), item("b", "y", 1, {{"group.name", "B"}})});
    QVERIFY(!mixed.options.contains("group.name"));   // two groups: none for the task

    TaskSpec task;
    task.saveDir = "/tmp/d";
    task.queue = "q";
    task.headers.insert("Cookie", "page=secret");
    task.options = {{"wantedFiles", QVariantList{0}}, {"share.code", "old"}, {"maxConnections", 4}};
    const TaskSpec h = handoffSpec(task, item("s", "https://share.test/s?pwd=ab", -1, {{"share.code", "ab"}}));
    QCOMPARE(h.source, QStringLiteral("https://share.test/s?pwd=ab"));
    QCOMPARE(h.saveDir, QStringLiteral("/tmp/d"));
    QCOMPARE(h.queue, QStringLiteral("q"));
    QVERIFY(!h.headers.contains("Cookie"));   // the page's login never goes to another host
    QVERIFY(!h.options.contains("wantedFiles"));
    QCOMPARE(h.options.value("share.code").toString(), QStringLiteral("ab"));
    QCOMPARE(h.options.value("maxConnections").toInt(), 4);
    QCOMPARE(resolveHops(h), 1);
    QCOMPARE(resolveHops(handoffSpec(h, item("t", "u", 1, {}))), 2);
}

void TstHandoff::singleItemKeepsItsMetadata()
{
    m_page.pages["test://page.test/1"] = {item("文章/a.zip", "test://cdn/a?size=100", 100, kArticle)};
    auto m = make();
    const TaskId id = m->add(spec("test://page.test/1"));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m->tasks().size(), 1);
    const auto opts = m->task(id)->spec.options;
    QCOMPARE(opts.value("group.name").toString(), QStringLiteral("文章"));
    QCOMPARE(opts.value("unpack.password").toString(), QStringLiteral("p1"));
    QCOMPARE(m_engine.stats.specs.last().options.value("group.name").toString(), QStringLiteral("文章"));
}

void TstHandoff::shareOnAPageGetsItsOwnTask()
{
    const QString share = "test://share.test/s1?pwd=ab";
    m_page.pages["test://page.test/2"] = {
        item("文章/a.zip", "test://cdn/a?size=100", 100, kArticle),
        item("下载点 · 网盘", share, -1, {{"group.name", "文章"}, {"unpack.password", "p1\np2"}, {"share.code", "ab"}}),
        item("文章/b.zip", "test://cdn/b?size=50", 50, kArticle)};
    m_share.pages[share] = {item("文章.7z", "test://cdn/s?size=70", 70, {{"share.code", "ab"}})};
    auto m = make();
    const TaskId id = m->add(spec("test://page.test/2"));
    QTRY_COMPARE_WITH_TIMEOUT(m->tasks().size(), qsizetype(2), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    const auto page = *m->task(id);
    QCOMPARE(page.spec.options.value("wantedFiles").toList(), (QVariantList{0, 2}));   // a restart keeps these
    QCOMPARE(page.progress.total, 150);
    QVERIFY(!page.files[1].wanted);
    QCOMPARE(page.spec.options.value("group.name").toString(), QStringLiteral("文章"));
    QCOMPARE(page.spec.options.value("unpack.password").toString(), QStringLiteral("p1"));

    const TaskId sid = other(*m, id);
    QVERIFY(sid.valid());
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, sid), S(Completed), 5000);
    const auto s = m->task(sid);
    QCOMPARE(s->spec.source, QStringLiteral("test://cdn/s?size=70"));
    QCOMPARE(s->spec.saveDir, QStringLiteral("/tmp"));
    QCOMPARE(s->spec.options.value("group.name").toString(), QStringLiteral("文章"));
    QCOMPARE(s->spec.options.value("unpack.password").toString(), QStringLiteral("p1\np2"));
    QCOMPARE(s->spec.options.value("share.code").toString(), QStringLiteral("ab"));
    QCOMPARE(m_share.asked, QStringList{share});   // resolved again by the share's resolver, once
    QCOMPARE(m_page.asked.size(), 1);
}

void TstHandoff::onlyAShareGoesOnInPlace()
{
    const QString share = "test://share.test/s2";
    m_page.pages["test://page.test/3"] = {
        item("下载点 · 网盘", share, -1, {{"group.name", "文章"}, {"unpack.password", "pw"}})};
    m_share.pages[share] = {item("x.7z", "test://cdn/x?size=30", 30, {})};
    auto m = make();
    const TaskId id = m->add(spec("test://page.test/3"));
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    QCOMPARE(m->tasks().size(), 1);
    const auto t = *m->task(id);
    QCOMPARE(t.spec.source, QStringLiteral("test://cdn/x?size=30"));
    QCOMPARE(t.spec.options.value("group.name").toString(), QStringLiteral("文章"));
    QCOMPARE(t.spec.options.value("unpack.password").toString(), QStringLiteral("pw"));
    QCOMPARE(t.progress.done, 30);
    QCOMPARE(m_share.asked, QStringList{share});
}

void TstHandoff::listPageArticlesBecomeTasks()
{
    // a list page gives its articles; its own resolver takes them, and has no accelerator for them
    m_page.pages["test://page.test/list"] = {item("A", "test://page.test/a", -1, {}),
                                             item("B", "test://page.test/b", -1, {})};
    m_page.pages["test://page.test/a"] = {item("A/a.zip", "test://cdn/a?size=10", 10, {{"group.name", "A"}})};
    m_page.pages["test://page.test/b"] = {item("B/b.zip", "test://cdn/b?size=20", 20, {{"group.name", "B"}})};
    auto m = make();
    const TaskId id = m->add(spec("test://page.test/list"));
    QTRY_COMPARE_WITH_TIMEOUT(m->tasks().size(), qsizetype(2), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(STATE(m, id), S(Completed), 5000);
    for (const auto &t : m->tasks())
        QTRY_COMPARE_WITH_TIMEOUT(STATE(m, t.id), S(Completed), 5000);
    QStringList groups;
    for (const auto &t : m->tasks())
        groups << t.spec.options.value("group.name").toString();
    groups.sort();
    QCOMPARE(groups, (QStringList{"A", "B"}));
    QCOMPARE(m_page.asked.size(), 3);
}

QTEST_GUILESS_MAIN(TstHandoff)
#include "tst_handoff.moc"
