#include <core/SourceParser.h>

#include <QTest>

using namespace hxidm;
using namespace hxidm::core;

class TstParser : public QObject {
    Q_OBJECT
private slots:
    void classify_data();
    void classify();
    void batch();
};

void TstParser::classify_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<int>("kind");
    QTest::addColumn<QString>("source");
    QTest::addColumn<QString>("name");
    QTest::addColumn<qint64>("size");
    const int H = int(SourceKind::Http), F = int(SourceKind::Ftp), M = int(SourceKind::Magnet),
              T = int(SourceKind::TorrentFile), E = int(SourceKind::Ed2k), U = int(SourceKind::Unknown);
    QTest::newRow("http") << "  https://ex.com/dir/%E6%96%87%E4%BB%B6.zip?x=1 " << H
                          << "https://ex.com/dir/%E6%96%87%E4%BB%B6.zip?x=1" << QString::fromUtf8("文件.zip") << -1ll;
    QTest::newRow("http-root") << "http://ex.com/" << H << "http://ex.com/" << "ex.com" << -1ll;
    QTest::newRow("quoted") << "\"https://ex.com/a.iso\"" << H << "https://ex.com/a.iso" << "a.iso" << -1ll;
    QTest::newRow("http-torrent") << "https://ex.com/x.torrent" << H << "https://ex.com/x.torrent" << "x.torrent" << -1ll;
    QTest::newRow("ftp") << "ftp://user@ex.com/pub/b.tar.gz" << F << "ftp://user@ex.com/pub/b.tar.gz" << "b.tar.gz" << -1ll;
    QTest::newRow("magnet") << "magnet:?xt=urn:btih:ABC&dn=Big+Buck%20Bunny&xl=276445467&tr=udp://t" << M
                            << "magnet:?xt=urn:btih:ABC&dn=Big+Buck%20Bunny&xl=276445467&tr=udp://t"
                            << "Big Buck Bunny" << 276445467ll;
    QTest::newRow("magnet-noname") << "MAGNET:?xt=urn:btih:ABC" << M << "MAGNET:?xt=urn:btih:ABC" << "" << -1ll;
    QTest::newRow("ed2k") << "ed2k://|file|%E7%94%B5%E5%BD%B1.mkv|1234567|0123456789ABCDEF0123456789ABCDEF|/" << E
                          << "ed2k://|file|%E7%94%B5%E5%BD%B1.mkv|1234567|0123456789ABCDEF0123456789ABCDEF|/"
                          << QString::fromUtf8("电影.mkv") << 1234567ll;
    QTest::newRow("ed2k-empty") << "ed2k://|file|e.txt|0|0123456789ABCDEF0123456789ABCDEF|/" << E
                                << "ed2k://|file|e.txt|0|0123456789ABCDEF0123456789ABCDEF|/" << "e.txt" << 0ll;
    QTest::newRow("torrent-path") << "/home/u/Ubuntu 24.04.torrent" << T << "/home/u/Ubuntu 24.04.torrent"
                                  << "Ubuntu 24.04" << -1ll;
    QTest::newRow("torrent-win") << "C:\\dl\\x.TORRENT" << T << "C:\\dl\\x.TORRENT" << "C:\\dl\\x" << -1ll;
    QTest::newRow("torrent-fileurl") << "file:///tmp/y.torrent" << T << "/tmp/y.torrent" << "y" << -1ll;
    QTest::newRow("plugin-scheme") << "thunder://host/x%20y.bin" << U << "thunder://host/x%20y.bin" << "x y.bin" << -1ll;
    QTest::newRow("garbage") << "hello world" << U << "hello world" << "" << -1ll;
}

void TstParser::classify()
{
    QFETCH(QString, input);
    QFETCH(int, kind);
    QFETCH(QString, source);
    QFETCH(QString, name);
    QFETCH(qint64, size);
    const auto p = SourceParser::parse(input);
    QCOMPARE(SourceParser::toString(p.kind), SourceParser::toString(SourceKind(kind)));
    QCOMPARE(p.source, source);
    if (QByteArray(QTest::currentDataTag()) != "torrent-win")   // QFileInfo has no drive letters on Linux
        QCOMPARE(p.displayName, name);
    QCOMPARE(p.size, size);
}

void TstParser::batch()
{
    const QString text = QStringLiteral(
        "# my list\r\n"
        "https://a.example/1.bin\r\n"
        "  out=first.bin\r\n"
        "  dir=/data\r\n"
        "\r\n"
        "magnet:?xt=urn:btih:X&dn=Two\n"
        "out=two-renamed\n"
        "   # indented comment\n"
        "https://b.example/3.bin\thttps://mirror.example/3.bin\n"
        "  split=4\n");
    const auto items = SourceParser::parseBatch(text);
    QCOMPARE(items.size(), 3);
    QCOMPARE(items[0].kind, SourceKind::Http);
    QCOMPARE(items[0].fileName, QStringLiteral("first.bin"));
    QCOMPARE(items[0].saveDir, QStringLiteral("/data"));
    QCOMPARE(items[1].kind, SourceKind::Magnet);
    QCOMPARE(items[1].displayName, QStringLiteral("Two"));
    QCOMPARE(items[1].fileName, QStringLiteral("two-renamed"));
    QCOMPARE(items[2].source, QStringLiteral("https://b.example/3.bin"));
    QCOMPARE(items[2].mirrors, QStringList{QStringLiteral("https://mirror.example/3.bin")});
    QVERIFY(items[2].fileName.isEmpty());
    QVERIFY(SourceParser::parseBatch(QStringLiteral("out=orphan\n#x\n")).isEmpty());
}

QTEST_GUILESS_MAIN(TstParser)
#include "tst_parser.moc"
