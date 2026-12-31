#include <core/TaskExport.h>

#include <QTest>

using namespace hxidm;
using namespace hxidm::core;

class TstExport : public QObject {
    Q_OBJECT
private slots:
    void escaping_data();
    void escaping();
    void unescapeSinglePass();
    void fileExport();
    void clipboardGuard();
    void fromSnapshots();
};

void TstExport::escaping_data()
{
    QTest::addColumn<QString>("raw");
    QTest::addColumn<QString>("escaped");
    QTest::newRow("plain") << "a.iso" << "a.iso";
    QTest::newRow("tab") << "a\tb" << "a\\tb";
    QTest::newRow("newlines") << "a\r\nb" << "a\\r\\nb";
    QTest::newRow("backslash") << "C:\\dl\\x" << "C:\\\\dl\\\\x";
    QTest::newRow("backslash-n") << "\\n" << "\\\\n";
    QTest::newRow("unicode") << QString::fromUtf8("文件 名.mkv") << QString::fromUtf8("文件 名.mkv");
}

void TstExport::escaping()
{
    QFETCH(QString, raw);
    QFETCH(QString, escaped);
    QCOMPARE(TaskExport::escapeField(raw), escaped);
    QCOMPARE(TaskExport::unescapeField(escaped), raw);
}

void TstExport::unescapeSinglePass()
{
    // "\\\\t" is an escaped backslash followed by 't', not a tab.
    QCOMPARE(TaskExport::unescapeField("\\\\t"), QStringLiteral("\\t"));
    QCOMPARE(TaskExport::unescapeField("a\\x"), QStringLiteral("a\\x"));
    QCOMPARE(TaskExport::unescapeField("end\\"), QStringLiteral("end\\"));
}

void TstExport::fileExport()
{
    const QList<ExportRow> rows{
        {QString::fromUtf8("电影\t1.mkv"), "https://ex.com/a?b=1", 1234},
        {"empty.txt", "ed2k://|file|empty.txt|0|0123456789ABCDEF0123456789ABCDEF|/", 0},
        {"=SUM(A1)", "", -1},
    };
    const QByteArray out = TaskExport::toTsv(rows, ExportHeader::forLocale(QLocale(QLocale::English)));
    const QByteArray want = QString::fromUtf8(
        "Name\tURL\tSize (bytes)\n"
        "电影\\t1.mkv\thttps://ex.com/a?b=1\t1234\n"
        "empty.txt\ted2k://|file|empty.txt|0|0123456789ABCDEF0123456789ABCDEF|/\t0\n"
        "=SUM(A1)\t\t\n").toUtf8();
    QCOMPARE(out, want);
    const auto parsed = TaskExport::parseTsv(out);
    QCOMPARE(parsed.size(), 4);
    QCOMPARE(parsed[1][0], QString::fromUtf8("电影\t1.mkv"));
    QCOMPARE(parsed[3], (QStringList{"=SUM(A1)", "", ""}));

    const auto zh = ExportHeader::forLocale(QLocale(QLocale::Chinese, QLocale::China));
    QVERIFY(TaskExport::toTsv({}, zh).startsWith(QString::fromUtf8("名称\tURL\t大小（字节）\n").toUtf8()));
}

void TstExport::clipboardGuard()
{
    const QList<ExportRow> rows{{"  =cmd", "+x", 5}, {"'quoted", "safe", -1}, {"@at", "-1", -1}};
    const auto out = TaskExport::parseTsv(TaskExport::toTsv(rows, ExportHeader::forLocale(QLocale::English),
                                                            ExportTarget::Clipboard));
    QCOMPARE(out[1], (QStringList{"'  =cmd", "'+x", "5"}));
    QCOMPARE(out[2], (QStringList{"''quoted", "safe", ""}));
    QCOMPARE(out[3], (QStringList{"'@at", "'-1", ""}));
}

void TstExport::fromSnapshots()
{
    TaskSnapshot a;
    a.displayName = "a.bin";
    a.spec.source = "https://ex.com/a.bin";
    a.progress.total = 10;
    TaskSnapshot b;
    b.spec.fileName = "b.bin";
    b.spec.source = "magnet:?xt=urn:btih:X";
    const auto rows = TaskExport::rowsFrom({a, b});
    QCOMPARE(rows.size(), 2);
    QCOMPARE(rows[0].size, 10);
    QCOMPARE(rows[1].name, QStringLiteral("b.bin"));
    QCOMPARE(rows[1].size, -1);
}

QTEST_GUILESS_MAIN(TstExport)
#include "tst_export.moc"
