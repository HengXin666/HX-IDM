// Naming and placement of resolver results.
#include <core/ResolvedItems.h>

#include <QTest>

using namespace hxidm;
using namespace hxidm::core;

class TstResolvedItems : public QObject {
    Q_OBJECT
private slots:
    void pathPartsAreSafe()
    {
        QCOMPARE(itemPathParts("../a//./b\\\\c.mp3"), (QStringList{"a", "b", "c.mp3"}));
        QCOMPARE(itemPathParts("d:/x?.txt"), (QStringList{"d_", "x_.txt"}));
        QVERIFY(itemPathParts("/../").isEmpty());
    }
    void pathPartsAreWindowsSafe()
    {
        QCOMPARE(itemPathParts("dir. /name.. "), (QStringList{"dir", "name"}));
        QCOMPARE(itemPathParts("CON/nul.txt/Com3/lpt9.mp3/console.txt"),
                 (QStringList{"_CON", "_nul.txt", "_Com3", "_lpt9.mp3", "console.txt"}));
        QVERIFY(itemPathParts(" . / .. ").isEmpty());
    }
    void planNamesAreUnique()
    {
        TaskSpec task;
        task.saveDir = "/d";
        const auto plans = planItems(task, {{"F/a.mp3", "https://x/1"},
                                            {"F/A.MP3", "https://x/2"},     // same file on Windows and macOS
                                            {"F/a.mp3", "https://x/3"},
                                            {"ep1", "https://x/dl?id=1"},   // no extension, url names nothing
                                            {"ep1", "https://x/dl?id=2"},
                                            {"clip", "https://x/v/clip.mp4?t=1"},   // the url has the extension
                                            {"", "https://x/"},
                                            {"G/a.mp3", "https://x/4"}});
        QStringList paths;
        for (const auto &p : plans)
            paths.append(p.path);
        QCOMPARE(paths, (QStringList{"F/a.mp3", "F/A (2).MP3", "F/a (3).mp3", "ep1", "ep1 (2)", "clip.mp4", "file",
                                     "G/a.mp3"}));
        QCOMPARE(plans[1].spec.saveDir, QStringLiteral("/d/F"));
        QCOMPARE(plans[1].spec.fileName, QStringLiteral("A (2).MP3"));
        QCOMPARE(plans[4].spec.fileName, QStringLiteral("ep1 (2)"));
        QCOMPARE(plans[4].spec.source, QStringLiteral("https://x/dl?id=2"));
    }
    void nameByCommonFolder()
    {
        QCOMPARE(multiItemName({{"F/a.mp3"}, {"F/s/b.mp3"}}), QStringLiteral("F"));
        QCOMPARE(multiItemName({{"F/a.mp3"}, {"G/b.mp3"}}), QStringLiteral("a.mp3 等 2 个文件"));
        QCOMPARE(multiItemName({{"F/a.mp3"}, {"b.mp3"}, {"F/c"}}), QStringLiteral("a.mp3 等 3 个文件"));
        QCOMPARE(multiItemName({{"F"}, {"F/b.mp3"}}), QStringLiteral("F 等 2 个文件"));
    }
    void totalNeedsEverySize()
    {
        QCOMPARE(multiItemTotal({{"a", "", 5}, {"b", "", 7}}), 12);
        QCOMPARE(multiItemTotal({{"a", "", 5}, {"b", "", -1}}), -1);
    }
    void placeKeepsUserName()
    {
        TaskSpec s;
        s.saveDir = "/d";
        placeItem(s, {"F/s/a.mp3"});
        QCOMPARE(s.saveDir, QStringLiteral("/d/F/s"));
        QCOMPARE(s.fileName, QStringLiteral("a.mp3"));

        TaskSpec named;
        named.saveDir = "/d";
        named.fileName = "mine.bin";
        placeItem(named, {"F/a.mp3"});
        QCOMPARE(named.saveDir, QStringLiteral("/d"));
        QCOMPARE(named.fileName, QStringLiteral("mine.bin"));

        TaskSpec label;
        label.saveDir = "/d";
        placeItem(label, {"ep1"});
        QVERIFY(label.fileName.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TstResolvedItems)
#include "tst_resolveditems.moc"
