// The app's models and controller over the real DemoTaskManager: what the sidebar counts, what the filters show,
// what a batch add creates, the TXT export on disk, and the pure formatting helpers.
#include "AppController.h"
#include "BuildInfo.h"
#include "DemoTaskManager.h"
#include "PluginListModel.h"
#include "ShareText.h"
#include "TaskFormat.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QSet>
#include <QTest>
#include <algorithm>

using namespace hxidm;
using namespace hxidm::app;

namespace {
// Room in the default queue, for tests about something other than queue limits.
void roomy(DemoTaskManager &tm)
{
    tm.setQueue(QueueConfig{QStringLiteral("default"), 20, 0, {}, {}});
}

QDateTime at(int h, int m) { return QDateTime(QDate(2027, 1, 1), QTime(h, m)); }
} // namespace

class TstAppModels : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { DemoResolver::delayMs = 0; }   // previewArrivesLater turns it back on

    // the sidebar and 设置 → 关于 show project(VERSION) from CMake and the git build id
    void buildInfoIsProjectVersion()
    {
        const QVariantMap b = buildInfo();
        const QString project = QStringLiteral(HXIDM_PROJECT_VERSION);
        QCOMPARE(b["version"].toString(), project);
        const QString rev = b["rev"].toString();
        QCOMPARE(b["release"].toBool(), HXIDM_RELEASE != 0);
        if (b["release"].toBool()) {   // -DHXIDM_RELEASE=ON: the plain version everywhere
            QCOMPARE(b["full"].toString(), project);
            QCOMPARE(b["short"].toString(), u'v' + project);
            return;
        }
        QCOMPARE(b["full"].toString(), project + u'-' + b["id"].toString());
        if (rev.isEmpty()) {
            QCOMPARE(b["id"].toString(), QStringLiteral("unknown"));
            QCOMPARE(b["short"].toString(), u'v' + project);
        } else {
            QVERIFY(b["id"].toString().startsWith(u'r' + rev + QStringLiteral("+g") + b["commit"].toString()));
            QCOMPARE(b["short"].toString(), QStringLiteral("v%1 · r%2").arg(project, rev));
        }
    }

    void seriesTitles()
    {
        QCOMPARE(seriesKey(QStringLiteral("Frieren.S01E27.1080p.WEB-DL.mkv")), QStringLiteral("Frieren"));
        QCOMPARE(seriesKey(QStringLiteral("直播回放 第05话.mp4")), QStringLiteral("直播回放"));
        QCOMPARE(seriesKey(QStringLiteral("[Sub] Show Name - 05 [1080p].mkv")), QStringLiteral("[Sub] Show Name"));
        QCOMPARE(seriesKey(QStringLiteral("ubuntu-24.04.1-desktop-amd64.iso")), QString());
    }

    void mapPartsAreRuns()
    {
        ProgressMap m{6, QByteArray("\xff\xff\x40\x00\x00\xff", 6)};
        const QVariantList parts = mapParts(m);
        QCOMPARE(parts.size(), 4);
        QCOMPARE(parts[0].toMap().value("tone").toString(), QStringLiteral("brand"));
        QCOMPARE(parts[0].toMap().value("value").toInt(), 2);
        QCOMPARE(parts[1].toMap().value("tone").toString(), QStringLiteral("info"));
        QCOMPARE(parts[2].toMap().value("value").toInt(), 2);
        ProgressMap big{1000, QByteArray(1000, char(0xff))};
        QCOMPARE(mapParts(big, 160).size(), 1);
        QCOMPARE(mapParts(big, 160)[0].toMap().value("value").toInt(), 160);
    }

    void exportEscapesAndTrackers()
    {
        TaskSnapshot t;
        t.displayName = QStringLiteral("a\tb\\c");
        t.spec.source = QStringLiteral("https://x/y");
        t.progress.total = 42;
        QCOMPARE(exportLine(t), QStringLiteral("a\\tb\\\\c\thttps://x/y\t42"));
        QCOMPARE(trackersOf(QStringLiteral("magnet:?xt=urn:btih:abc&tr=udp%3A%2F%2Ft1%3A80&tr=wss%3A%2F%2Ft2")),
                 (QStringList{QStringLiteral("udp://t1:80"), QStringLiteral("wss://t2")}));
        QCOMPARE(nameFromSource(QStringLiteral("magnet:?xt=urn:btih:abc&dn=Big+Buck")), QStringLiteral("Big Buck"));
    }

    // What the badge says: a task waiting on the user is never "downloading" and never shows transfer.
    void stateLabelsAndActivity()
    {
        TaskSnapshot t;
        t.state = TaskState::Selecting;
        QCOMPARE(stateLabel(t), QStringLiteral("等待选择文件"));
        QVERIFY(!isActive(t.state));
        QVERIFY(!isTransferring(t.state));
        t.state = TaskState::Resolving;
        QCOMPARE(stateLabel(t), QStringLiteral("解析中"));
        QVERIFY(isActive(t.state) && !isTransferring(t.state));
        t.state = TaskState::Queued;
        QCOMPARE(stateLabel(t), QStringLiteral("排队中"));
        t.state = TaskState::Downloading;
        QCOMPARE(stateLabel(t), QStringLiteral("连接中"));   // nothing received, nothing flowing
        t.progress.done = 10;
        QCOMPARE(stateLabel(t), QStringLiteral("下载中"));
        QVERIFY(isTransferring(t.state));
        t.state = TaskState::Paused;
        QCOMPARE(stateLabel(t), QStringLiteral("已暂停"));
        t.state = TaskState::Completed;
        QCOMPARE(stateLabel(t), QStringLiteral("已完成"));
        t.state = TaskState::Failed;
        QCOMPARE(stateLabel(t), QStringLiteral("出错"));
        t.error.message = QStringLiteral("HTTP 403");
        QCOMPARE(stateLabel(t), QStringLiteral("出错：HTTP 403"));
    }

    // A resolver share named by its code gets its name, size and category from its files.
    void multiFileShare()
    {
        TaskSnapshot t;
        t.spec.source = QStringLiteral("https://qfile.qq.com/q/nhdH23PxdY");
        t.displayName = QStringLiteral("nhdH23PxdY");
        t.engine = QStringLiteral("http");
        t.progress.total = -1;
        t.files = {FileEntry{0, QStringLiteral("课程/a.mp4"), 600, 0, true, 4},
                   FileEntry{1, QStringLiteral("课程/b.pdf"), 30, 0, true, 4},
                   FileEntry{2, QStringLiteral("课程/c.mp4"), -1, 0, true, 4}};
        QCOMPARE(displayNameOf(t), QStringLiteral("课程"));
        QCOMPARE(fileCountOf(t), 3);
        QCOMPARE(totalOf(t), qint64(-1));             // a ticked file of unknown size: no short sum
        QVERIFY(!totalExactOf(t));
        QCOMPARE(categoryOf(t), QStringLiteral("video"));
        t.files[2].wanted = false;
        QCOMPARE(totalOf(t), qint64(630));            // the unknown one is not wanted
        t.files[0].wanted = false;
        QCOMPARE(totalOf(t), qint64(30));             // only what will be downloaded
        t.files[1].wanted = false;
        QCOMPARE(totalOf(t), qint64(-1));             // nothing ticked, and not every size known
        t.files[2].size = 70;
        QCOMPARE(totalOf(t), qint64(700));            // nothing ticked: the whole list
        t.files[2].size = -1;
        for (auto &f : t.files)
            f.wanted = true;
        t.files[1].path = QStringLiteral("b.pdf");    // no single folder
        QCOMPARE(displayNameOf(t), QStringLiteral("a.mp4 等 3 个文件"));
        t.displayName = QStringLiteral("期末资料");      // core knows a real name: keep it
        QCOMPARE(displayNameOf(t), QStringLiteral("期末资料"));
        t.progress.total = 5000;                      // a known total wins
        QCOMPARE(totalOf(t), qint64(5000));
        t.files.resize(1);
        QCOMPARE(fileCountOf(t), 0);                  // one file is not a multi-file task
        TaskSnapshot bt;                              // a torrent keeps its dn name
        bt.spec.source = QStringLiteral("magnet:?xt=urn:btih:abc&dn=Show");
        bt.engine = QStringLiteral("bt");
        bt.files = t.files + t.files;
        QCOMPARE(displayNameOf(bt), QStringLiteral("Show"));
    }

    // The demo's QQ 闪传 story through the model: nothing waits on a selection, names / sizes / per-file bytes are
    // real, and the sidebar counts agree with the filters.
    void shareRolesAndCounts()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        auto *model = qobject_cast<TaskListModel *>(app.tasks());
        auto *filter = qobject_cast<TaskFilterModel *>(app.filtered());
        QCOMPARE(model->counts().value("selecting").toInt(), 0);
        for (const auto &t : tm.tasks())
            QVERIFY(t.state != TaskState::Selecting);

        // 毕业旅行 waits for a 默认 slot: queued, no bytes, says why.
        const QVariantMap photos = model->get(model->idOfName(QStringLiteral("毕业旅行 2026")));
        QCOMPARE(photos.value("state").toString(), QStringLiteral("queued"));
        QCOMPARE(photos.value("waitReason").toString(), QStringLiteral("等待空位（3/3）"));
        QCOMPARE(photos.value("fileCount").toInt(), 15);
        QVERIFY(!photos.value("transferring").toBool());
        QCOMPARE(photos.value("progress").toDouble(), 0.0);

        const QVariantMap course = model->get(model->idOfName(QStringLiteral("操作系统课程")));
        QCOMPARE(course.value("stateLabel").toString(), QStringLiteral("下载中"));
        QCOMPARE(course.value("fileCount").toInt(), 4);
        QCOMPARE(course.value("category").toString(), QStringLiteral("video"));
        QVERIFY(course.value("transferring").toBool());
        double fileBytes = 0;
        for (const auto &f : course.value("files").toList())
            fileBytes += f.toMap().value("done").toDouble();
        QCOMPARE(fileBytes, course.value("done").toDouble());      // the bar is the files' bytes
        QCOMPARE(course.value("progress").toDouble(), course.value("done").toDouble() / course.value("total").toDouble());
        QCOMPARE(course.value("files").toList().first().toMap().value("state").toString(), QStringLiteral("done"));
        const QVariantList segs = course.value("segments").toList();
        QCOMPARE(segs.first().toMap().value("file").toInt(), 0);
        QCOMPARE(segs.last().toMap().value("file").toInt(), 3);
        const QVariantList files = course.value("files").toList();
        for (const auto &v : segs) {                                  // offsets inside the segment's own file
            const auto m = v.toMap();
            const double size = files.at(m.value("file").toInt()).toMap().value("size").toDouble();
            QVERIFY(m.value("begin").toDouble() >= 0 && m.value("end").toDouble() <= size);
        }

        const QVariantMap done = model->get(model->idOfName(QStringLiteral("项目验收 2026")));
        QCOMPARE(done.value("stateLabel").toString(), QStringLiteral("已完成"));
        QCOMPARE(done.value("progress").toDouble(), 1.0);
        QCOMPARE(model->get(model->idOfName(QStringLiteral("ubuntu-24.04.1-desktop-amd64.iso"))).value("fileCount").toInt(), 0);

        roomy(tm);
        // A task that does ask sits under 待选择, not 下载中, and shows no progress.
        const int downloading = model->counts().value("downloading").toInt();
        const QVariantList ask = app.add(QStringLiteral("magnet:?xt=urn:btih:q&dn=Q"), dir.path(), {},
                                         {{QStringLiteral("askSelection"), true}});
        tm.advance(2.0);
        QCOMPARE(model->counts().value("selecting").toInt(), 1);
        QCOMPARE(model->counts().value("downloading").toInt(), downloading);
        filter->setFilter(QStringLiteral("selecting"));
        QCOMPARE(filter->count(), 1);
        filter->setFilter(QStringLiteral("downloading"));
        QCOMPARE(filter->count(), downloading);
        const QVariantMap q = model->get(ask[0].toULongLong());
        QCOMPARE(q.value("stateLabel").toString(), QStringLiteral("等待选择文件"));
        QCOMPARE(q.value("progress").toDouble(), 0.0);
        QVERIFY(q.value("total").toDouble() > 0);                  // the known files' sizes, not 未知大小
        QVERIFY(!q.value("transferring").toBool());
    }

    // Unticking a file while the task runs: the total drops, that file stops gaining bytes, the task finishes
    // without it; ticking it again brings the task back.
    void untickWhileDownloading()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        auto *model = qobject_cast<TaskListModel *>(app.tasks());
        roomy(tm);
        const qulonglong id = model->idOfName(QStringLiteral("操作系统课程"));
        const TaskId tid{id};
        const auto before = *tm.task(tid);
        const qint64 lastSize = before.files[2].size;
        QCOMPARE(before.files[2].done, qint64(0));
        app.setFileWanted(id, 2, false);
        QTRY_COMPARE(tm.task(tid)->progress.total, before.progress.total - lastSize);
        tm.advance(600.0);
        const auto after = *tm.task(tid);
        QCOMPARE(after.files[2].done, qint64(0));                          // no bytes for an unticked file
        QCOMPARE(int(after.state), int(TaskState::Completed));
        QCOMPARE(after.progress.done, after.progress.total);
        QCOMPARE(model->get(id).value("files").toList().at(2).toMap().value("state").toString(), QStringLiteral("skipped"));
        app.setFileWanted(id, 2, true);
        QTRY_COMPARE(int(tm.task(tid)->state), int(TaskState::Downloading));
        QCOMPARE(tm.task(tid)->progress.total, before.progress.total);
    }

    // What open / the size column can promise.
    void openTargetAndExactness()
    {
        TaskSnapshot t;
        t.spec.saveDir = QStringLiteral("/dl");
        t.displayName = QStringLiteral("a.iso");
        t.state = TaskState::Downloading;
        QCOMPARE(openTargetOf(t), QStringLiteral("/dl"));            // unfinished: its folder
        t.state = TaskState::Completed;
        QCOMPARE(openTargetOf(t), QStringLiteral("/dl/a.iso"));
        t.files = {FileEntry{0, QStringLiteral("课程/a.mp4"), 10, 10, true, 4},
                   FileEntry{1, QStringLiteral("课程/b.pdf"), 5, 5, true, 4}};
        QCOMPARE(openTargetOf(t), QStringLiteral("/dl/课程"));       // a share opens its folder
        t.files[1].path = QStringLiteral("b.pdf");
        QCOMPARE(openTargetOf(t), QStringLiteral("/dl"));

        TaskSnapshot m;
        m.engine = QStringLiteral("hls");
        m.state = TaskState::Downloading;
        m.progress.total = 900;
        QVERIFY(!totalExactOf(m));                                     // extrapolated from fragments
        m.state = TaskState::Completed;
        QVERIFY(totalExactOf(m));
        TaskSnapshot f;
        f.engine = QStringLiteral("multi");
        f.progress.total = -1;
        f.files = {FileEntry{0, QStringLiteral("x"), 10, 0, true, 4}};
        QCOMPARE(fileCountOf(f), 1);                                   // a multi task counts even one file
        QVERIFY(totalExactOf(f));
        f.files.append(FileEntry{1, QStringLiteral("y"), -1, 0, true, 4});
        QVERIFY(!totalExactOf(f));
    }

    // Segments of a multi task map to their file by the wanted files' cumulative sizes (core's layout).
    void segmentsMapToFiles()
    {
        TaskSnapshot t;
        t.engine = QStringLiteral("multi");
        t.files = {FileEntry{0, QStringLiteral("a"), 100, 0, true, 4}, FileEntry{1, QStringLiteral("b"), 50, 0, false, 4},
                   FileEntry{2, QStringLiteral("c"), 80, 0, true, 4}};
        t.progress.segments = {Segment{0, 60, 60, -1, SegmentState::Done, 0}, Segment{60, 100, 10, 1, SegmentState::Active, 5},
                               Segment{100, 180, 0, -1, SegmentState::Pending, 0}};
        const QVariantList segs = TaskListModel::roleValue(t, TaskListModel::SegmentsRole).toList();
        QCOMPARE(segs[1].toMap().value("file").toInt(), 0);
        QCOMPARE(segs[1].toMap().value("begin").toDouble(), 60.0);
        QCOMPARE(segs[2].toMap().value("file").toInt(), 2);              // b is unticked, so c follows a
        QCOMPARE(segs[2].toMap().value("begin").toDouble(), 0.0);
        QCOMPARE(segs[2].toMap().value("end").toDouble(), 80.0);
        QCOMPARE(segs[2].toMap().value("taskBegin").toDouble(), 100.0);
    }

    // A progress tick of a running multi-file share (#26): dataChanged names only the roles that moved (plus
    // DisplayRole for the proxy), and the list roles are built once per change: QML reads the whole role on every
    // files[i] / segments[i], so a rebuild per read made the row O(segments²) per tick (1.5 cores at 30 MiB/s).
    void progressTickIsNarrowAndListsAreShared()
    {
        DemoTaskManager tm;
        tm.setRunning(false);
        roomy(tm);
        TaskListModel model(&tm);
        const qulonglong id = model.idOfName(QStringLiteral("操作系统课程"));
        const int row = model.rowOf(TaskId{id});
        QVERIFY(row >= 0);
        const QModelIndex i = model.index(row);
        const QList<int> lists = {TaskListModel::FilesRole, TaskListModel::SegmentsRole,
                                  TaskListModel::SegmentsLevelsRole, TaskListModel::MapPartsRole};
        for (int role : lists) {
            const QVariantList a = i.data(role).toList(), b = i.data(role).toList();
            QVERIFY2(!a.isEmpty(), qPrintable(QString::number(role)));
            QCOMPARE(a.constData(), b.constData());   // one build, shared by every read
        }
        const QVariantList segsBefore = i.data(TaskListModel::SegmentsRole).toList();

        QSignalSpy spy(&model, &QAbstractItemModel::dataChanged);
        tm.advance(0.25);
        QList<int> roles;
        for (const auto &args : spy)
            if (args.at(0).toModelIndex().row() == row)
                roles += args.at(2).value<QList<int>>();
        QVERIFY(roles.contains(TaskListModel::DoneRole));
        QVERIFY(roles.contains(Qt::DisplayRole));
        for (int quiet : {TaskListModel::NameRole, TaskListModel::SourceRole, TaskListModel::EngineRole,
                          TaskListModel::CategoryRole, TaskListModel::FileCountRole, TaskListModel::CreatedRole})
            QVERIFY2(!roles.contains(quiet), qPrintable(QString::number(quiet)));
        // a role that changed is rebuilt from the new snapshot; every cached list equals a fresh build
        if (roles.contains(TaskListModel::SegmentsRole))
            QVERIFY(i.data(TaskListModel::SegmentsRole).toList().constData() != segsBefore.constData());
        for (int role : lists)
            QCOMPARE(i.data(role), TaskListModel::roleValue(*model.snapshotAt(row), role));

        // nothing changed: no dataChanged at all
        spy.clear();
        QCOMPARE(TaskListModel::changedRoles(*model.snapshotAt(row), *model.snapshotAt(row)), QList<int>());
    }

    void sortKeys()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        settings.setValue(QStringLiteral("ui/sortKey"), QStringLiteral("size"));
        settings.setValue(QStringLiteral("ui/sortDescending"), true);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        auto *filter = qobject_cast<TaskFilterModel *>(app.filtered());
        QCOMPARE(filter->sortKey(), QStringLiteral("size"));
        QVERIFY(filter->sortDescending());
        auto col = [&](int role) {
            QVariantList out;
            for (int r = 0; r < filter->count(); ++r)
                out.append(filter->index(r, 0).data(role));
            return out;
        };
        QCOMPARE(col(TaskListModel::NameRole).first().toString(), QStringLiteral("dataset-2026.tar.zst"));   // 18.4 GiB
        const QVariantList sizes = col(TaskListModel::TotalRole);
        for (int i = 1; i < sizes.size(); ++i)
            QVERIFY(sizes[i - 1].toDouble() >= sizes[i].toDouble());
        QSignalSpy spy(filter, &TaskFilterModel::sortKeyChanged);
        app.setSetting(QStringLiteral("ui/sortKey"), QStringLiteral("progress"));
        app.setSetting(QStringLiteral("ui/sortDescending"), false);
        QCOMPARE(spy.count(), 1);
        const QVariantList prog = col(TaskListModel::ProgressRole);
        for (int i = 1; i < prog.size(); ++i)
            QVERIFY(prog[i - 1].toDouble() <= prog[i].toDouble());
        app.setSetting(QStringLiteral("ui/sortKey"), QStringLiteral("time"));
        QCOMPARE(col(TaskListModel::NameRole).first().toString(), QStringLiteral("ubuntu-24.04.1-desktop-amd64.iso"));
        filter->setSortKey(QStringLiteral("bogus"));
        QCOMPARE(filter->sortKey(), QStringLiteral("time"));
    }

    void pluginRolesAndFields()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        QDir(dir.path()).mkpath("p");
        QFile mf(dir.filePath("p/manifest.json"));
        QVERIFY(mf.open(QIODevice::WriteOnly));
        mf.write("{\"kind\":\"accelerator\",\"matches\":[\"^https?://\"],\"icon\":\"zap\"}");
        mf.close();
        PluginListModel model(&settings);
        PluginInfo info{QStringLiteral("hx.t"), QStringLiteral("T"), QStringLiteral("1"), {},
                        QJsonDocument::fromJson("{\"properties\":{\"cookie\":{\"type\":\"string\",\"secret\":true},"
                                                "\"rules\":{\"type\":\"array\",\"default\":[]},"
                                                "\"n\":{\"type\":\"integer\",\"default\":3}}}").object()};
        model.setPlugins({info});
        model.setDetails(QStringLiteral("hx.t"), {{QStringLiteral("runtime"), QStringLiteral("js")},
                                                  {QStringLiteral("path"), dir.filePath("p")},
                                                  {QStringLiteral("error"), QStringLiteral("boom")}});
        const QModelIndex i = model.index(0);
        QCOMPARE(i.data(PluginListModel::KindRole).toList(), QVariantList{QStringLiteral("accelerator")});
        QCOMPARE(i.data(PluginListModel::MatchesRole).toList(), QVariantList{QStringLiteral("^https?://")});
        QCOMPARE(i.data(PluginListModel::IconRole).toString(), QStringLiteral("zap"));
        QCOMPARE(i.data(PluginListModel::ErrorRole).toString(), QStringLiteral("boom"));
        QCOMPARE(i.data(PluginListModel::RuntimeRole).toString(), QStringLiteral("js"));
        QHash<QString, QVariantMap> fields;
        for (const auto &f : i.data(PluginListModel::FieldsRole).toList())
            fields.insert(f.toMap().value("key").toString(), f.toMap());
        QCOMPARE(fields["cookie"].value("type").toString(), QStringLiteral("secret"));
        QCOMPARE(fields["rules"].value("type").toString(), QStringLiteral("json"));
        QCOMPARE(fields["rules"].value("value").toString(), QStringLiteral("[]"));

        QJsonObject configured;
        model.onConfigured = [&](const QString &, const QJsonObject &o) { configured = o; };
        model.setField(0, QStringLiteral("rules"), QStringLiteral("[{\"from\":\"a\",\"to\":\"b\"}]"));
        QVERIFY(configured.value("rules").isArray());
        QCOMPARE(configured.value("rules").toArray().first().toObject().value("to").toString(), QStringLiteral("b"));
        model.setField(0, QStringLiteral("rules"), QStringLiteral("[{oops"));   // half typed: keeps the last good
        QCOMPARE(configured.value("rules").toArray().size(), 1);

        QString reloaded;
        QVERIFY(!model.reload(0));                                      // no host attached
        model.onReload = [&](const QString &id) { reloaded = id; return true; };
        QVERIFY(model.reload(0));
        QCOMPARE(reloaded, QStringLiteral("hx.t"));
    }

    void addStartPaused()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        roomy(tm);
        const QVariantList ids = app.add(QStringLiteral("https://a.example/x.zip\nmagnet:?xt=urn:btih:a&dn=A"),
                                         dir.path(), {}, {{QStringLiteral("startPaused"), true}});
        QCOMPARE(ids.size(), 2);
        tm.advance(5.0);
        for (const auto &v : ids) {
            const auto t = tm.task(TaskId{v.toULongLong()});
            QCOMPARE(int(t->state), int(TaskState::Paused));
            QCOMPARE(t->progress.done, qint64(0));
        }
        app.resume(ids);
        tm.advance(3.0);   // resolving, then bytes
        QVERIFY(tm.task(TaskId{ids[0].toULongLong()})->progress.done > 0);
    }

    void countsAndFilters()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        tm.setClock([] { return at(20, 30); });   // 夜间 is closed
        AppController app(&tm, &settings, true);
        auto *model = qobject_cast<TaskListModel *>(app.tasks());
        auto *filter = qobject_cast<TaskFilterModel *>(app.filtered());
        const QVariantMap c = model->counts();
        QCOMPARE(c.value("all").toInt(), model->rowCount());
        QCOMPARE(c.value("completed").toInt(), 6);
        QCOMPARE(c.value("queue:夜间").toInt(), 1);
        QCOMPARE(c.value("queued").toInt(), 3);          // 毕业旅行, debian (默认 full), node (夜间 window)
        QCOMPARE(c.value("transferring").toInt(), 5);    // 默认 3 + 视频 2
        QCOMPARE(c.value("downloading").toInt(), 8);     // in progress = transferring + queued
        app.sampleSpeed();
        QCOMPARE(c.value("transferring").toInt(), app.activeCount());   // the sidebar and the speed card agree
        for (const char *f : {"downloading", "queued", "transferring", "completed", "paused", "failed"}) {
            filter->setFilter(QString::fromLatin1(f));
            QCOMPARE(filter->count(), c.value(QString::fromLatin1(f)).toInt());
        }

        filter->setFilter(QStringLiteral("cat:torrent"));
        QCOMPARE(filter->count(), 2);
        filter->setFilter(QStringLiteral("all"));
        filter->setSearch(QStringLiteral("frieren"));
        QCOMPARE(filter->count(), 3);
        filter->setSearch({});
        filter->setGroupBySeries(true);
        QCOMPARE(filter->index(0, 0).data(TaskListModel::SeriesRole).toString(), QStringLiteral("Frieren"));
    }

    void batchAddResolvesSelectionAndExports()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        roomy(tm);
        const int before = tm.tasks().size();
        const QVariantList ids = app.add(QStringLiteral("https://a.example/x.zip\n\n# note\nhttps://b.example/y.iso out=z.iso"),
                                         dir.path(), {}, {});
        QCOMPARE(ids.size(), 2);
        QCOMPARE(tm.tasks().size(), before + 2);
        QCOMPARE(tm.task(TaskId{ids[1].toULongLong()})->spec.fileName, QStringLiteral("z.iso"));
        QCOMPARE(tm.task(TaskId{ids[0].toULongLong()})->spec.options.value("maxConnections").toInt(), 16);

        const QVariantList magnet = app.add(QStringLiteral("magnet:?xt=urn:btih:abc&dn=Pick"), dir.path(), {},
                                            {{QStringLiteral("wantedByLine"), QVariantList{QVariantList{0, 2}}}});
        const TaskId mid{magnet[0].toULongLong()};
        tm.advance(2.0);   // resolving ends; the task downloads with the pick applied, no Selecting stop
        QTRY_VERIFY(!tm.task(mid)->files[1].wanted);
        QCOMPARE(int(tm.task(mid)->state), int(TaskState::Downloading));
        const auto files = tm.task(mid)->files;
        QVERIFY(files[0].wanted && !files[1].wanted && files[2].wanted);

        const QString path = dir.filePath("out.txt");
        QCOMPARE(app.exportTxt(ids, path), 2);
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QStringList lines = QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(lines.size(), 2);
        QVERIFY(lines[1].startsWith(QStringLiteral("z.iso\thttps://b.example/y.iso\t")));
    }

    void shareTextBecomesLinks()
    {
        // Fake share id and codes; links with a code are built from pieces so secret scanners skip the fixtures.
        const QString share = QStringLiteral("https://pan.quark.cn/s/0000fake0000");
        const auto coded = [](const QString &link, const QString &code) { return link + u'?' + QStringLiteral("pwd") + u'=' + code; };
        const QString blob = QStringLiteral("我用夸克网盘分享了「资料」，点击链接即可保存。\n链接：") + share + QStringLiteral("\n提取码：abcd");
        QCOMPARE(normalizeShareText(blob), coded(share, QStringLiteral("abcd")));
        QCOMPARE(normalizeShareText(QStringLiteral("链接: ") + share + QStringLiteral(" 密码:efgh")), coded(share, QStringLiteral("efgh")));
        const QString plain = QStringLiteral("https://a.example/x.zip out=y.zip\nmagnet:?xt=urn:btih:abc");
        QCOMPARE(normalizeShareText(plain), plain);
        QCOMPARE(normalizeShareText(coded(share, QStringLiteral("1111")) + QStringLiteral(" 提取码：2222")).count(QStringLiteral("pwd")), 1);
        QCOMPARE(withPasscode(share + QStringLiteral("\nhttps://a.example/x.zip"), QStringLiteral("ijkl"), {share}),
                 coded(share, QStringLiteral("ijkl")) + QStringLiteral("\nhttps://a.example/x.zip"));
    }

    // Three multi-file lines as the new-download dialog sends them (issue #20): each line carries its own files,
    // no task stops in Selecting, and a pick on one line never reaches another.
    void batchSelectionPerLine_data()
    {
        QTest::addColumn<QVariantList>("byLine");
        QTest::addColumn<QVariantList>("expectFirstWanted");   // files[0..1].wanted per line
        const QVariantList all{0, 1, 2, 3, 4};
        QTest::newRow("untouched") << QVariantList{all, all, all}
                                   << QVariantList{true, true, true};
        QTest::newRow("one line picked") << QVariantList{all, QVariantList{0}, all}
                                         << QVariantList{true, false, true};
    }
    void batchSelectionPerLine()
    {
        QFETCH(QVariantList, byLine);
        QFETCH(QVariantList, expectFirstWanted);
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        roomy(tm);
        const QVariantList ids = app.add(QStringLiteral("magnet:?xt=urn:btih:a&dn=A\nmagnet:?xt=urn:btih:b&dn=B\n"
                                                        "magnet:?xt=urn:btih:c&dn=C"),
                                         dir.path(), {}, {{QStringLiteral("wantedByLine"), byLine}});
        QCOMPARE(ids.size(), 3);
        tm.advance(2.0);   // resolving ends
        QTest::qWait(0);   // the picks land queued
        QCoreApplication::processEvents();
        for (int i = 0; i < 3; ++i) {
            const TaskId id{ids[i].toULongLong()};
            QCOMPARE(int(tm.task(id)->state), int(TaskState::Downloading));
            const auto files = tm.task(id)->files;
            QCOMPARE(files.size(), 5);
            QCOMPARE(files[1].wanted, expectFirstWanted[i].toBool());
            for (const auto &f : files)
                QCOMPARE(f.wanted, byLine[i].toList().contains(f.index));
            QCOMPARE(tm.task(id)->spec.options.value(QStringLiteral("wantedFiles")).toList(), byLine[i].toList());
            QVERIFY(!tm.task(id)->spec.options.contains(QStringLiteral("wantedByLine")));
        }
    }

    // A line without a preview entry (browser, API, clipboard) downloads every file straight away.
    void batchLineWithoutPreviewDownloadsAll()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        roomy(tm);
        const QVariantList ids = app.add(QStringLiteral("magnet:?xt=urn:btih:a&dn=A\nmagnet:?xt=urn:btih:b&dn=B"),
                                         dir.path(), {},
                                         {{QStringLiteral("wantedByLine"), QVariantList{QVariant(), QVariantList{1}}}});
        tm.advance(2.0);
        const TaskId a{ids[0].toULongLong()}, b{ids[1].toULongLong()};
        QTRY_VERIFY(!tm.task(b)->files[0].wanted);
        QCOMPARE(int(tm.task(a)->state), int(TaskState::Downloading));
        const auto files = tm.task(a)->files;
        QVERIFY(std::all_of(files.cbegin(), files.cend(), [](const FileEntry &f) { return f.wanted; }));
        QCOMPARE(tm.task(b)->progress.total, tm.task(b)->files[1].size);
    }

    // The preview's pick reaches core as wantedFiles and is applied there: even a task that would ask never stops in
    // Selecting, and the app keeps no pick of its own to replay.
    void presetPickSkipsSelecting()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        roomy(tm);
        const QVariantList ids = app.add(QStringLiteral("magnet:?xt=urn:btih:a&dn=A"), dir.path(), {},
                                         {{QStringLiteral("askSelection"), true},
                                          {QStringLiteral("wantedByLine"), QVariantList{QVariantList{0}}}});
        const TaskId id{ids[0].toULongLong()};
        QVERIFY(tm.task(id)->files[0].wanted && !tm.task(id)->files[1].wanted);   // from the first snapshot on
        for (int i = 0; i < 8; ++i) {
            tm.advance(0.25);
            QVERIFY(tm.task(id)->state != TaskState::Selecting);
        }
        QCOMPARE(int(tm.task(id)->state), int(TaskState::Downloading));
        QCOMPARE(tm.task(id)->progress.total, tm.task(id)->files[0].size);
    }

    void previewAnswersPerLine()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        AppController app(&tm, &settings, true);
        QSignalSpy spy(&app, &AppController::previewReady);
        QSignalSpy each(&app, &AppController::previewItemReady);
        app.preview(QStringLiteral("https://a.example/x.zip out=named.zip\nmagnet:?xt=urn:btih:abc&dn=T"));
        QTRY_COMPARE(spy.size(), 1);
        const QVariantList items = spy[0][0].toList();
        QCOMPARE(items.size(), 2);
        QCOMPARE(each.size(), 2);                                          // one per line, as each resolves
        QSet<int> lines;
        for (const auto &e : each)
            lines.insert(e[0].toInt());
        QCOMPARE(lines, (QSet<int>{0, 1}));
        QCOMPARE(items[0].toMap().value("resumable").toBool(), true);      // the probe says ranges work
        QVERIFY(!items[1].toMap().contains("resumable"));                  // a torrent: not a question
        QVERIFY(QFileInfo(app.executablePath()).isAbsolute());
        QCOMPARE(items[0].toMap().value("name").toString(), QStringLiteral("named.zip"));
        QVERIFY(items[0].toMap().value("size").toDouble() > 0);
        QVERIFY(items[1].toMap().value("files").toList().size() > 1);
    }

    // A torrent's map is its per-piece bitfield: the files' bytes add up to done, every cell is one piece and its
    // level is that piece's bytes, and pieces come rarest first, scattered, never left to right.
    void btPiecesAreARealBitfield()
    {
        DemoTaskManager tm;
        tm.setRunning(false);
        roomy(tm);
        tm.advance(5.0);
        int checked = 0;
        for (const auto &t : tm.tasks()) {
            if (t.engine != QLatin1String("bt"))
                continue;
            qint64 sum = 0, drawn = 0, space = 0;
            for (const auto &f : t.files) {
                sum += f.wanted ? f.done : 0;
                drawn += f.done;
                space += qMax<qint64>(0, f.size);
                QVERIFY(f.done <= qMax<qint64>(0, f.size));
            }
            QCOMPARE(sum, t.progress.done);
            const QByteArray lv = t.progress.map.levels;
            QCOMPARE(t.progress.map.cells, int(lv.size()));
            QVERIFY2(lv.size() >= 500, qPrintable(t.displayName));          // pieces, not a fixed cell count
            double filled = 0;
            int full = 0, runs = 0, lastFull = -1, firstEmpty = -1;
            for (int i = 0; i < lv.size(); ++i) {
                const int v = static_cast<unsigned char>(lv[i]);
                filled += v / 255.0;
                if (v == 255) {
                    ++full;
                    lastFull = i;
                    if (i == 0 || static_cast<unsigned char>(lv[i - 1]) != 255)
                        ++runs;
                } else if (v == 0 && firstEmpty < 0) {
                    firstEmpty = i;
                }
            }
            QVERIFY2(qAbs(filled / lv.size() - double(drawn) / double(space)) < 0.01, qPrintable(t.displayName));
            QVERIFY(full > 10);
            QVERIFY2(runs > full / 4, qPrintable(t.displayName));          // scattered: many short runs
            QVERIFY(firstEmpty >= 0 && firstEmpty < lastFull);              // gaps before the last piece held
            ++checked;
        }
        QCOMPARE(checked, 2);   // Big Buck Bunny and debian
    }

    // HLS progress is by fragments with real bytes: fragments arrive in playlist order a few at a time, so the map
    // is full cells, at most 3 in flight, then empty; the total is extrapolated and never claimed exact.
    void hlsProgressByFragments()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        auto *model = qobject_cast<TaskListModel *>(app.tasks());
        tm.advance(3.0);
        const auto t = *tm.task(TaskId{model->idOfName(QStringLiteral("直播回放 第05话.mp4"))});
        QCOMPARE(t.progress.map.cells, 240);
        const QByteArray lv = t.progress.map.levels;
        int i = 0, full = 0, partial = 0;
        while (i < lv.size() && static_cast<unsigned char>(lv[i]) == 255)
            ++i, ++full;
        while (i < lv.size() && static_cast<unsigned char>(lv[i]) > 0)
            ++i, ++partial;
        for (; i < lv.size(); ++i)
            QCOMPARE(int(static_cast<unsigned char>(lv[i])), 0);
        QVERIFY(full > 30 && partial <= 3);
        QVERIFY(t.progress.done > 0 && t.progress.total > t.progress.done);
        QVERIFY(!model->get(t.id.value).value("totalExact").toBool());
        // the estimate is the finished fragments' average: within 30% of the fragment share
        const double byCount = double(full) / 240.0, byBytes = double(t.progress.done) / double(t.progress.total);
        QVERIFY(qAbs(byCount - byBytes) < 0.3 * byCount + 0.02);
    }

    // A QQ 闪传 share link previews under the share's own folder name, not its code, like the task it becomes.
    void previewNamesShareByFolder()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        AppController app(&tm, &settings, true);
        QSignalSpy spy(&app, &AppController::previewReady);
        app.preview(QStringLiteral("https://qfile.qq.com/q/aXk29Lq0Pe"));
        QTRY_COMPARE(spy.size(), 1);
        const QVariantMap item = spy[0][0].toList().value(0).toMap();
        QCOMPARE(item.value("name").toString(), QStringLiteral("操作系统课程"));
        QCOMPARE(item.value("files").toList().size(), 4);
    }

    // Queues as core runs them: 默认 holds 3, 视频 2, 夜间 only inside 02:00–07:00; a freed slot goes to the
    // longest-waiting task; every queued task says why it waits.
    void demoQueuesHonourLimits()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        tm.setClock([] { return at(20, 30); });
        AppController app(&tm, &settings, true);
        auto *model = qobject_cast<TaskListModel *>(app.tasks());
        auto slotsIn = [&](const QString &queue) {
            int n = 0;
            for (const auto &t : tm.tasks())
                n += t.spec.queue == queue && holdsQueueSlot(t.state);
            return n;
        };
        for (const auto &q : tm.queues())
            QVERIFY2(slotsIn(q.name) <= q.maxActive, qPrintable(q.name));
        QCOMPARE(slotsIn(QStringLiteral("default")), 3);
        QCOMPARE(slotsIn(QStringLiteral("视频")), 2);
        QCOMPARE(slotsIn(QStringLiteral("夜间")), 0);
        const qulonglong node = model->idOfName(QStringLiteral("node-v22.12.0-linux-x64.tar.xz"));
        const qulonglong debian = model->idOfName(QStringLiteral("debian-12.8.0-amd64-DVD"));
        const qulonglong photos = model->idOfName(QStringLiteral("毕业旅行 2026"));
        const QString nodeWait = model->get(node).value("waitReason").toString();
        QVERIFY2(nodeWait.startsWith(QStringLiteral("等待计划")) && nodeWait.contains(QStringLiteral("02:00")), qPrintable(nodeWait));
        QCOMPARE(model->get(debian).value("waitReason").toString(), QStringLiteral("等待空位（3/3）"));
        QCOMPARE(model->get(model->idOfName(QStringLiteral("ubuntu-24.04.1-desktop-amd64.iso"))).value("waitReason").toString(), QString());

        app.pause({model->idOfName(QStringLiteral("ubuntu-24.04.1-desktop-amd64.iso"))});   // a slot frees
        QCOMPARE(tm.task(TaskId{photos})->state == TaskState::Queued, false);             // FIFO: 毕业旅行 first
        QCOMPARE(int(tm.task(TaskId{debian})->state), int(TaskState::Queued));
        QCOMPARE(slotsIn(QStringLiteral("default")), 3);

        app.setQueue(QStringLiteral("default"), 4, {}, {});                                // the limit is the queue's
        QVERIFY(holdsQueueSlot(tm.task(TaskId{debian})->state));
        QCOMPARE(model->get(debian).value("waitReason").toString(), QString());

        tm.setClock([] { return at(3, 0); });                                             // inside 02:00–07:00
        QVERIFY(holdsQueueSlot(tm.task(TaskId{node})->state));
        tm.setClock([] { return at(8, 0); });                                             // closed again: back in line
        QCOMPARE(int(tm.task(TaskId{node})->state), int(TaskState::Queued));
    }

    // 按计划启动和停止 off: no queue reports a schedule and 夜间 runs now; on: its 02:00–07:00 pair is back.
    void scheduleSwitchMatchesQueues()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        tm.setClock([] { return at(20, 30); });
        AppController app(&tm, &settings, true);
        auto *model = qobject_cast<TaskListModel *>(app.tasks());
        const TaskId node{model->idOfName(QStringLiteral("node-v22.12.0-linux-x64.tar.xz"))};
        tm.setScheduleEnabled(false);
        for (const auto &q : app.queues())
            QVERIFY(q.toMap().value("startCron").toString().isEmpty() && q.toMap().value("stopCron").toString().isEmpty());
        QVERIFY(holdsQueueSlot(tm.task(node)->state));
        app.setQueue(QStringLiteral("夜间"), 2, {}, {});   // the form saves a limit while the switch is off
        tm.setScheduleEnabled(true);
        QString start;
        for (const auto &q : app.queues())
            if (q.toMap().value("name") == QStringLiteral("夜间")) {
                start = q.toMap().value("startCron").toString();
                QCOMPARE(q.toMap().value("maxActive").toInt(), 2);
            }
        QCOMPARE(start, QStringLiteral("0 2 * * *"));
        QCOMPARE(int(tm.task(node)->state), int(TaskState::Queued));
    }

    void waitReasonWords()
    {
        TaskSnapshot t;
        t.state = TaskState::Queued;
        t.spec.queue = QStringLiteral("夜间");
        const QList<QueueConfig> qs{QueueConfig{QStringLiteral("夜间"), 1, 0, QStringLiteral("30 2 * * *"), {}}};
        QCOMPARE(waitReasonOf(t, qs, 0, at(1, 0)), QStringLiteral("等待计划 02:30 开始"));
        QCOMPARE(waitReasonOf(t, qs, 0, at(20, 0)), QStringLiteral("等待计划 明天 02:30 开始"));
        QCOMPARE(waitReasonOf(t, qs, 1, at(3, 0)), QStringLiteral("等待空位（1/1）"));
        t.spec.queue = QStringLiteral("default");
        QCOMPARE(waitReasonOf(t, qs, 2, at(3, 0)), QStringLiteral("即将开始"));   // an unknown queue holds 3
        QCOMPARE(waitReasonOf(t, qs, 3, at(3, 0)), QStringLiteral("等待空位（3/3）"));
        const QList<QueueConfig> odd{QueueConfig{QStringLiteral("default"), 1, 0, QStringLiteral("*/5 * * * *"), {}}};
        QCOMPARE(waitReasonOf(t, odd, 0, at(3, 0)), QStringLiteral("等待计划开始"));
        t.state = TaskState::Downloading;
        QCOMPARE(waitReasonOf(t, qs, 3, at(3, 0)), QString());
    }

    // The new-download preview shows exactly the files and sizes the task then has; demo torrents differ.
    void previewMatchesTasks()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        auto *model = qobject_cast<TaskListModel *>(app.tasks());
        QSignalSpy spy(&app, &AppController::previewReady);
        const QString bbb = tm.task(TaskId{model->idOfName(QStringLiteral("Big Buck Bunny 2008 1080p"))})->spec.source;
        app.preview(QStringLiteral("https://qfile.qq.com/q/cotciGglhO\nhttps://qfile.qq.com/q/aXk29Lq0Pe\n") + bbb
                    + QStringLiteral("\nmagnet:?xt=urn:btih:08ada5a7a6183aae1e09d831df6748d566095a10&dn=Sintel.2010.1080p"
                                     "\nmagnet:?xt=urn:btih:c9e15763f722f23e98a29decdfae341b98d53056&dn=Cosmos.Laundromat.2015"
                                     "\nhttps://releases.ubuntu.com/24.04.1/ubuntu-24.04.1-live-server-amd64.iso"));
        QTRY_COMPARE(spy.size(), 1);
        const QVariantList items = spy[0][0].toList();
        auto sameFiles = [&](const QVariantMap &item, const QString &task) {
            const QVariantList want = model->get(model->idOfName(task)).value("files").toList();
            const QVariantList got = item.value("files").toList();
            QCOMPARE(got.size(), want.size());
            for (int i = 0; i < got.size(); ++i) {
                QCOMPARE(got[i].toMap().value("path").toString(), want[i].toMap().value("path").toString());
                QCOMPARE(got[i].toMap().value("size").toDouble(), want[i].toMap().value("size").toDouble());
            }
        };
        sameFiles(items[0].toMap(), QStringLiteral("毕业旅行 2026"));
        sameFiles(items[1].toMap(), QStringLiteral("操作系统课程"));     // another code of the same share
        sameFiles(items[2].toMap(), QStringLiteral("Big Buck Bunny 2008 1080p"));
        QCOMPARE(items[1].toMap().value("name").toString(), QStringLiteral("操作系统课程"));
        QSet<double> totals;
        for (int i = 2; i <= 4; ++i)
            totals.insert(items[i].toMap().value("size").toDouble());
        QCOMPARE(totals.size(), 3);                                        // three torrents, three sizes
        QCOMPARE(items[5].toMap().value("size").toDouble(), 2773874688.0);  // ≈ 2.6 GiB, as published

        roomy(tm);
        const QVariantList ids = app.add(QStringLiteral("https://releases.ubuntu.com/24.04.1/ubuntu-24.04.1-live-server-amd64.iso\n"
                                                        "https://qfile.qq.com/q/aXk29Lq0Pe"), dir.path(), {}, {});
        QCOMPARE(tm.task(TaskId{ids[0].toULongLong()})->progress.total, qint64(2773874688));
        const auto share = *tm.task(TaskId{ids[1].toULongLong()});
        QCOMPARE(share.files.size(), items[1].toMap().value("files").toList().size());
        QCOMPARE(double(share.progress.total), items[1].toMap().value("size").toDouble());
    }

    // The preview answers after a probe / metadata delay, so the dialog can show its fetching state first.
    void previewArrivesLater()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        AppController app(&tm, &settings, true);
        DemoResolver::delayMs = 200;
        QSignalSpy spy(&app, &AppController::previewReady);
        app.preview(QStringLiteral("magnet:?xt=urn:btih:abc&dn=T"));
        QCoreApplication::processEvents();
        QCOMPARE(spy.size(), 0);
        QTRY_COMPARE(spy.size(), 1);
        DemoResolver::delayMs = 0;
    }

    // statesOf follows the ids; stateRev moves with states (and adds / removes), never with bytes.
    void statesOfAndStateRev()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        tm.setClock([] { return at(20, 30); });
        AppController app(&tm, &settings, true);
        auto *model = qobject_cast<TaskListModel *>(app.tasks());
        const qulonglong ubuntu = model->idOfName(QStringLiteral("ubuntu-24.04.1-desktop-amd64.iso"));
        const qulonglong qt = model->idOfName(QStringLiteral("qt-everywhere-src-6.8.2.tar.xz"));
        QCOMPARE(model->statesOf({ubuntu, qt, 999999}),
                 (QStringList{QStringLiteral("downloading"), QStringLiteral("paused"), QString()}));
        QSignalSpy rev(model, &TaskListModel::stateRevChanged);
        const int r0 = model->stateRev();
        QSignalSpy updated(model, &TaskListModel::taskUpdated);
        tm.advance(0.5);                                   // bytes only
        QVERIFY(updated.size() > 0);
        QCOMPARE(rev.size(), 0);
        QCOMPARE(model->stateRev(), r0);
        app.pause({ubuntu});
        QVERIFY(model->stateRev() > r0);
        QCOMPARE(model->statesOf({ubuntu}), QStringList{QStringLiteral("paused")});
        const int r1 = model->stateRev();
        app.remove({qt}, false);
        QVERIFY(model->stateRev() > r1);
        QCOMPARE(model->statesOf({qt}), QStringList{QString()});
    }

    // 更换链接: new source, the bytes stay, the task is back in its queue and moves on; logged in Chinese.
    void relinkKeepsBytes()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        auto *model = qobject_cast<TaskListModel *>(app.tasks());
        roomy(tm);
        QVERIFY(app.canRelink());
        const qulonglong id = model->idOfName(QStringLiteral("dataset-2026.tar.zst"));
        const auto before = *tm.task(TaskId{id});
        QCOMPARE(int(before.state), int(TaskState::Failed));
        QVERIFY(before.progress.done > 0);
        const QString fresh = QStringLiteral("https://data.example.com/s/dataset-2026.tar.zst?sig=9ab1&exp=1767400000");
        QVERIFY(!app.relink(id, QStringLiteral("  ")));
        QVERIFY(app.relink(id, fresh));
        const auto after = *tm.task(TaskId{id});
        QCOMPARE(after.spec.source, fresh);
        QVERIFY(after.error.message.isEmpty());
        QVERIFY(after.state != TaskState::Failed);
        QCOMPARE(after.progress.done, before.progress.done);   // nothing thrown away
        tm.advance(1.0);
        QVERIFY(tm.task(TaskId{id})->progress.done > before.progress.done);
        QVERIFY(app.taskLog(id).last().contains(QStringLiteral("更换链接：")) || app.taskLog(id).join('\n').contains(QStringLiteral("更换链接：")));
        QVERIFY(app.taskLog(id).first().contains(QStringLiteral("已载入，出错")));
        QVERIFY(!app.taskLog(id).join('\n').contains(QStringLiteral("failed")));
    }

    void finishedAtAndSourceHost()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        auto *model = qobject_cast<TaskListModel *>(app.tasks());
        const QVariantMap vs = model->get(model->idOfName(QStringLiteral("VSCodeUserSetup-x64-1.96.2.exe")));
        QVERIFY(vs.value("finishedAt").toDateTime().isValid());
        QVERIFY(vs.value("finishedAt").toDateTime() > vs.value("createdAt").toDateTime());
        QCOMPARE(vs.value("sourceHost").toString(), QStringLiteral("update.code.visualstudio.com"));
        const QVariantMap running = model->get(model->idOfName(QStringLiteral("ubuntu-24.04.1-desktop-amd64.iso")));
        QVERIFY(!running.value("finishedAt").toDateTime().isValid());
        QCOMPARE(running.value("sourceHost").toString(), QStringLiteral("releases.ubuntu.com"));
        QCOMPARE(model->get(model->idOfName(QStringLiteral("Big Buck Bunny 2008 1080p"))).value("sourceHost").toString(), QString());
        QCOMPARE(sourceHostOf(QStringLiteral("https://www.example.com/a.zip")), QStringLiteral("example.com"));
    }

    // The mirror-list plugin's rules (a JSON array setting) through the form's contract: the field is text, the
    // text goes back as is, the plugin and the settings file get the structure, and a fresh model reads it back.
    void pluginJsonRulesRoundTrip()
    {
        QTemporaryDir dir;
        const QString ini = dir.filePath("s.ini");
        QFile mf(QStringLiteral(HXIDM_SOURCE_DIR "/plugins/mirror-list/manifest.json"));
        QVERIFY(mf.open(QIODevice::ReadOnly));
        const QJsonObject manifest = QJsonDocument::fromJson(mf.readAll()).object();
        const PluginInfo info{manifest.value("id").toString(), manifest.value("name").toString(),
                              manifest.value("version").toString(), {}, manifest.value("settings").toObject()};
        auto field = [](const PluginListModel &m, const QString &key) {
            for (const auto &f : m.index(0).data(PluginListModel::FieldsRole).toList())
                if (f.toMap().value("key") == key)
                    return f.toMap();
            return QVariantMap{};
        };
        const QString rules = QStringLiteral("[{\"from\":\"^https://releases\\\\.ubuntu\\\\.com/(.*)$\","
                                             "\"to\":\"https://mirrors.tuna.tsinghua.edu.cn/ubuntu-releases/$1\"},"
                                             "{\"from\":\"^https://download\\\\.qt\\\\.io/(.*)$\",\"to\":\"https://mirrors.ustc.edu.cn/qtproject/$1\"}]");
        {
            AppSettings settings(ini, nullptr);
            PluginListModel model(&settings);
            model.setPlugins({info});
            QCOMPARE(field(model, "rules").value("type").toString(), QStringLiteral("json"));
            QCOMPARE(field(model, "rules").value("value").toString(), QStringLiteral("[]"));
            QJsonObject configured;
            model.onConfigured = [&](const QString &, const QJsonObject &o) { configured = o; };
            model.setField(0, QStringLiteral("rules"), rules);                       // raw text from the editor
            QCOMPARE(configured.value("rules").toArray().size(), 2);
            QCOMPARE(configured.value("rules").toArray().at(1).toObject().value("to").toString(),
                     QStringLiteral("https://mirrors.ustc.edu.cn/qtproject/$1"));
            const QString shown = field(model, "rules").value("value").toString();   // what the editor shows
            QVERIFY(shown.contains('\n'));                                           // long: one rule per line
            QCOMPARE(QJsonDocument::fromJson(shown.toUtf8()), QJsonDocument::fromJson(rules.toUtf8()));
            model.setField(0, QStringLiteral("rules"), shown);                       // saving it unchanged is stable
            QCOMPARE(field(model, "rules").value("value").toString(), shown);
            model.setField(0, QStringLiteral("rules"), QStringLiteral("[{\"from\":"));   // half typed: ignored
            QCOMPARE(configured.value("rules").toArray().size(), 2);
            // an older form sent the parsed structure instead of text: taken as is
            model.setField(0, QStringLiteral("rules"),
                           QVariantList{QVariantMap{{"from", "a"}, {"to", "b"}}});
            QCOMPARE(configured.value("rules").toArray().size(), 1);
            model.setField(0, QStringLiteral("rules"), rules);
        }
        AppSettings settings(ini, nullptr);
        PluginListModel again(&settings);
        again.setPlugins({info});
        QCOMPARE(QJsonDocument::fromJson(field(again, "rules").value("value").toString().toUtf8()),
                 QJsonDocument::fromJson(rules.toUtf8()));
        QCOMPARE(field(again, "replaceSource").value("type").toString(), QStringLiteral("bool"));
    }

    // enabled is a bool even from an ini string; matches / kind are lists even when the manifest has a string;
    // the manifest is read once (setDetails), and an oversized one is not read at all.
    void pluginListRobustness()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        QDir(dir.path()).mkpath("p");
        QDir(dir.path()).mkpath("big");
        QFile mf(dir.filePath("p/manifest.json"));
        QVERIFY(mf.open(QIODevice::WriteOnly));
        mf.write("{\"kind\":\"resolver\",\"matches\":\"^https://qfile\\\\.qq\\\\.com/q/\",\"icon\":\"link\"}");
        mf.close();
        QFile big(dir.filePath("big/manifest.json"));
        QVERIFY(big.open(QIODevice::WriteOnly));
        big.write("{\"kind\":\"hook\",\"pad\":\"" + QByteArray(PluginListModel::kManifestMax, 'x') + "\"}");
        big.close();
        PluginListModel model(&settings);
        model.setPlugins({PluginInfo{QStringLiteral("hx.a"), QStringLiteral("A"), QStringLiteral("1"), {}, {}},
                          PluginInfo{QStringLiteral("hx.b"), QStringLiteral("B"), QStringLiteral("1"), {}, {}}});
        model.setDetails(QStringLiteral("hx.a"), {{QStringLiteral("path"), dir.filePath("p")}});
        model.setDetails(QStringLiteral("hx.b"), {{QStringLiteral("path"), dir.filePath("big")}});
        QVERIFY(QFile::remove(dir.filePath("p/manifest.json")));   // read once: still known
        const QModelIndex a = model.index(0), b = model.index(1);
        QCOMPARE(a.data(PluginListModel::MatchesRole).toList(), QVariantList{QStringLiteral("^https://qfile\\.qq\\.com/q/")});
        QCOMPARE(a.data(PluginListModel::KindRole).toList(), QVariantList{QStringLiteral("resolver")});
        QCOMPARE(a.data(PluginListModel::IconRole).toString(), QStringLiteral("link"));
        QCOMPARE(b.data(PluginListModel::KindRole).toList(), QVariantList{});
        QVERIFY(!b.data(PluginListModel::MatchesRole).isValid());   // not known: no 接管 line, not "all links"
        settings.setValue(QStringLiteral("plugins/hx.a/enabled"), QStringLiteral("false"));
        QCOMPARE(a.data(PluginListModel::EnabledRole).typeId(), int(QMetaType::Bool));
        QCOMPARE(a.data(PluginListModel::EnabledRole).toBool(), false);
        QCOMPARE(b.data(PluginListModel::EnabledRole).toBool(), true);
    }
};

QTEST_MAIN(TstAppModels)
#include "tst_appmodels.moc"
