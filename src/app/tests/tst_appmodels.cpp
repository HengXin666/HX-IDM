// The app's models and controller over the real DemoTaskManager: what the sidebar counts, what the filters show,
// what a batch add creates, the TXT export on disk, and the pure formatting helpers.
#include "AppController.h"
#include "DemoTaskManager.h"
#include "ShareText.h"
#include "TaskFormat.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>

using namespace hxidm;
using namespace hxidm::app;

class TstAppModels : public QObject {
    Q_OBJECT
private slots:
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

    void countsAndFilters()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        auto *model = qobject_cast<TaskListModel *>(app.tasks());
        auto *filter = qobject_cast<TaskFilterModel *>(app.filtered());
        const QVariantMap c = model->counts();
        QCOMPARE(c.value("all").toInt(), model->rowCount());
        QCOMPARE(c.value("completed").toInt(), 5);
        QCOMPARE(c.value("queue:夜间").toInt(), 1);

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
        const int before = tm.tasks().size();
        const QVariantList ids = app.add(QStringLiteral("https://a.example/x.zip\n\n# note\nhttps://b.example/y.iso out=z.iso"),
                                         dir.path(), {}, {});
        QCOMPARE(ids.size(), 2);
        QCOMPARE(tm.tasks().size(), before + 2);
        QCOMPARE(tm.task(TaskId{ids[1].toULongLong()})->spec.fileName, QStringLiteral("z.iso"));
        QCOMPARE(tm.task(TaskId{ids[0].toULongLong()})->spec.options.value("maxConnections").toInt(), 8);

        const QVariantList magnet = app.add(QStringLiteral("magnet:?xt=urn:btih:abc&dn=Pick"), dir.path(), {},
                                            {{QStringLiteral("wantedByLine"), QVariantList{QVariantList{0, 2}}}});
        const TaskId mid{magnet[0].toULongLong()};
        tm.advance(2.0);   // resolving ends, the task asks for a selection
        QTRY_COMPARE(int(tm.task(mid)->state), int(TaskState::Downloading));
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
        const QVariantList ids = app.add(QStringLiteral("magnet:?xt=urn:btih:a&dn=A\nmagnet:?xt=urn:btih:b&dn=B\n"
                                                        "magnet:?xt=urn:btih:c&dn=C"),
                                         dir.path(), {}, {{QStringLiteral("wantedByLine"), byLine}});
        QCOMPARE(ids.size(), 3);
        tm.advance(2.0);   // resolving ends; each task would ask for a selection
        for (int i = 0; i < 3; ++i) {
            const TaskId id{ids[i].toULongLong()};
            QTRY_COMPARE(int(tm.task(id)->state), int(TaskState::Downloading));
            const auto files = tm.task(id)->files;
            QCOMPARE(files.size(), 5);
            QCOMPARE(files[1].wanted, expectFirstWanted[i].toBool());
            for (const auto &f : files)
                QCOMPARE(f.wanted, byLine[i].toList().contains(f.index));
            QCOMPARE(tm.task(id)->spec.options.value(QStringLiteral("wantedIndices")).toList(), byLine[i].toList());
            QVERIFY(!tm.task(id)->spec.options.contains(QStringLiteral("wantedByLine")));
        }
    }

    // A line without a preview entry (browser, API, clipboard) still asks for its files.
    void batchLineWithoutPreviewAsks()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        tm.setRunning(false);
        AppController app(&tm, &settings, true);
        const QVariantList ids = app.add(QStringLiteral("magnet:?xt=urn:btih:a&dn=A\nmagnet:?xt=urn:btih:b&dn=B"),
                                         dir.path(), {},
                                         {{QStringLiteral("wantedByLine"), QVariantList{QVariant(), QVariantList{1}}}});
        tm.advance(2.0);
        const TaskId a{ids[0].toULongLong()}, b{ids[1].toULongLong()};
        QTRY_COMPARE(int(tm.task(b)->state), int(TaskState::Downloading));
        QCOMPARE(int(tm.task(a)->state), int(TaskState::Selecting));
        const auto files = tm.task(a)->files;
        QVERIFY(std::all_of(files.cbegin(), files.cend(), [](const FileEntry &f) { return f.wanted; }));
    }

    void previewAnswersPerLine()
    {
        QTemporaryDir dir;
        AppSettings settings(dir.filePath("s.ini"), nullptr);
        DemoTaskManager tm;
        AppController app(&tm, &settings, true);
        QSignalSpy spy(&app, &AppController::previewReady);
        app.preview(QStringLiteral("https://a.example/x.zip out=named.zip\nmagnet:?xt=urn:btih:abc&dn=T"));
        QTRY_COMPARE(spy.size(), 1);
        const QVariantList items = spy[0][0].toList();
        QCOMPARE(items.size(), 2);
        QCOMPARE(items[0].toMap().value("name").toString(), QStringLiteral("named.zip"));
        QVERIFY(items[0].toMap().value("size").toDouble() > 0);
        QVERIFY(items[1].toMap().value("files").toList().size() > 1);
    }
};

QTEST_MAIN(TstAppModels)
#include "tst_appmodels.moc"
