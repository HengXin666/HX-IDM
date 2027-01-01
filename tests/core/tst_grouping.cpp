#include <core/SeriesGrouping.h>

#include <QTest>

using namespace hxidm::core;

class TstGrouping : public QObject {
    Q_OBJECT
private slots:
    void parse_data();
    void parse();
    void group();
};

void TstGrouping::parse_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<QString>("title");   // empty = not recognised
    QTest::addColumn<int>("season");
    QTest::addColumn<int>("episode");
    auto row = [](const char *tag, const char *name, const char *title, int s, int e) {
        QTest::newRow(tag) << QString::fromUtf8(name) << QString::fromUtf8(title) << s << e;
    };
    row("sxe", "Show.S01E100", "Show", 1, 100);
    row("sxe-ext", "Show.S01E100.mkv", "Show", 1, 100);
    row("sxe-scene", "The.Last.Show.S02E05.1080p.WEB-DL.x264.mkv", "The Last Show", 2, 5);
    row("sxe-spaces", "My Show - S03E07 - Title.mp4", "My Show", 3, 7);
    row("sxe-lower", "show_name.s1e2.avi", "show name", 1, 2);
    row("sxe-v2", "Show.S01E03v2.mkv", "Show", 1, 3);
    row("sxe-zip", "Show.S01E04.zip", "Show", 1, 4);
    row("cn", "剧名第05话", "剧名", -1, 5);
    row("cn-ext", "剧名第05话.mp4", "剧名", -1, 5);
    row("cn-space", "某剧 第 12 集 END.mkv", "某剧", -1, 12);
    row("cn-numeral", "动画第十二话.mkv", "动画", -1, 12);
    row("cn-numeral2", "动画第二十一話.mkv", "动画", -1, 21);
    row("cn-fullwidth", "番剧第０３话", "番剧", -1, 3);
    row("cn-group", "[字幕组] 剧名 第07话 [1080p].mp4", "剧名", -1, 7);
    row("dash", "Show - 05", "Show", -1, 5);
    row("dash-video", "Show - 05.mkv", "Show", -1, 5);
    row("dash-v2", "Show - 05v2.mkv", "Show", -1, 5);
    row("dash-v2-space", "Show - 05 v2.mkv", "Show", -1, 5);
    row("dash-end", "Show - 12 END.mkv", "Show", -1, 12);
    row("dash-res", "Show - 05 [1080p].mkv", "Show", -1, 5);
    row("dash-anime", "[SubsPlease] Long Show Name - 1071 (1080p) [ABCD1234].mkv", "Long Show Name", -1, 1071);
    row("dash-all", "Show - 05v2 END [1080p].mp4", "Show", -1, 5);
    row("dash-nfo", "Show - 05.nfo", "Show", -1, 5);
    row("dash-sub", "Show - 05.srt", "Show", -1, 5);
    row("dash-sub-full", "Show - 05.mkv.pt_BR.forced.srt", "Show", -1, 5);
    row("dash-sub-lang", "Show - 05.en.ass", "Show", -1, 5);
    row("dash-sub-zh", "Show - 05.zh-Hans.default.vtt", "Show", -1, 5);
    row("dash-path", "/media/tv/Show/Show - 06.mkv", "Show", -1, 6);
    row("dash-hyphen-title", "Spider-Man - 03.mkv", "Spider-Man", -1, 3);
    row("dash-unknown-ext", "Show - 05.zip", "", 0, 0);
    row("dash-no-space", "Show-05.mkv", "", 0, 0);
    row("movie", "Some Movie (2020).mkv", "", 0, 0);
    row("plain", "ubuntu-24.04-desktop-amd64.iso", "", 0, 0);
    row("weekend", "Weekend", "", 0, 0);
}

void TstGrouping::parse()
{
    QFETCH(QString, name);
    QFETCH(QString, title);
    QFETCH(int, season);
    QFETCH(int, episode);
    const auto info = parseSeriesName(name);
    if (title.isEmpty()) {
        QVERIFY2(!info, qPrintable(info ? info->title : QString()));
        return;
    }
    QVERIFY(info);
    QCOMPARE(info->title, title);
    QCOMPARE(info->key, title.toCaseFolded());
    QCOMPARE(info->season, season);
    QCOMPARE(info->episode, episode);
}

void TstGrouping::group()
{
    const QStringList names{
        "Show - 06.mkv", "other.iso", "show - 05.mkv", "Show - 05.mkv.pt_BR.forced.srt",
        "Other.S01E02.mkv", "Other.S01E01.mkv",
    };
    const auto groups = groupSeries(names);
    QCOMPARE(groups.size(), 2);
    QCOMPARE(groups[0].title, QStringLiteral("Show"));
    QCOMPARE(groups[0].members, (QList<int>{2, 3, 0}));
    QCOMPARE(groups[1].title, QStringLiteral("Other"));
    QCOMPARE(groups[1].members, (QList<int>{5, 4}));
}

QTEST_GUILESS_MAIN(TstGrouping)
#include "tst_grouping.moc"
