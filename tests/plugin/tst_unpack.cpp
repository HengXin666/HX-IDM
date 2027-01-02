// 下载完自动解压 (plugins/unpack) against real archives made here with 7-Zip. Extraction only goes through HX-Erabu's
// CLI; the AppImage cannot run in the container, so a stand-in `hx-erabu extract` script built on 7z (tests only)
// answers with Erabu's exit codes, and a second one records argv and stdin. Covers byte sniffing (disguised .mp4 /
// .txt / no extension, documents left alone), volume sets, password hints, password order, 需要密码 / 密码错误,
// multi-volume and half-downloaded volumes, a zip appended to an mp4, three nested layers, delete after success,
// 没找到 HX-Erabu / HX-Erabu 无法运行, group and volume waiting in the hook, a real download through TaskManager +
// http engine, and the .so loading with PluginHost forwarding taskNote.
#include "testhttpserver.h"
#include "testregistry.h"

#include <archivesniff.h>
#include <core/core.h>
#include <http.h>
#include <plugin/pluginhost.h>
#include <unpackhook.h>
#include <unpacker.h>

#include <QDirIterator>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace hxidm;
using namespace hxidm::unpack;
using namespace std::chrono_literals;

namespace {
QString g_7z;
QString g_erabu;   // the 7z-backed stand-in for hx-erabu

// `hx-erabu extract ARCHIVE -o DIR [--password-file -]` on top of 7z, exit codes as erabu::archive::Status
constexpr auto kErabuOn7z = R"(#!/bin/sh
[ "$1" = extract ] && [ "$3" = -o ] || exit 1
arc="$2"; out="$4"; given=; pw=
if [ "$5" = --password-file ]; then IFS= read -r pw; given=1; fi
if [ -n "$given" ]; then res=$(printf '%s
' "$pw" | "$SEVENZ" x -y -bd "-o$out" -- "$arc" 2>&1); rc=$?
else res=$("$SEVENZ" x -y -bd "-o$out" -- "$arc" 2>&1 </dev/null); rc=$?; fi
case "$res" in *"Wrong password"*) if [ -n "$given" ]; then exit 5; else exit 4; fi ;; esac
[ "$rc" = 255 ] && exit 4
case "$res" in *"Missing volume"*|*"Unexpected end of archive"*) exit 3 ;; esac
if [ "$rc" = 0 ] || [ "$rc" = 1 ]; then exit 0; fi
case "$res" in *"open the file as archive"*|*"open as archive"*) exit 2 ;; esac
exit 6
)";

bool sevenZ(const QString &cwd, QStringList args)
{
    QProcess p;
    p.setWorkingDirectory(cwd);
    p.setProcessChannelMode(QProcess::MergedChannels);
    args.insert(1, QStringLiteral("-bd"));
    p.start(g_7z, args);
    p.waitForFinished(60000);
    if (p.exitCode() != 0)
        qWarning().noquote() << p.readAll();
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

void writeFile(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QByteArray noise(int size, int seed)
{
    QByteArray b(size, Qt::Uninitialized);
    quint32 x = 2463534242u + quint32(seed);
    for (int i = 0; i < size; ++i) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        b[i] = char(x);
    }
    return b;
}

// What a share's "video": an MP4 ftyp box and some media bytes, then the archive
QByteArray mp4Carrier(const QByteArray &payload)
{
    return QByteArray::fromHex("00000018") + "ftypisom" + QByteArray(4, '\0') + "isommp41" + noise(5000, 9) + payload;
}

QStringList leftovers(const QString &dir)
{
    QStringList out;
    QDirIterator it(dir, {QStringLiteral(".hxidm-unpack-*")}, QDir::Dirs | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext())
        out << it.next();
    return out;
}

struct Run {
    QList<ArchiveResult> results;
    QStringList notes;
};

Run unpackNow(Unpacker::Request r)
{
    Run run;
    bool finished = false;
    auto *u = new Unpacker(std::move(r));
    QObject::connect(u, &Unpacker::note, [&](const QString &l) { run.notes << l; });
    QObject::connect(u, &Unpacker::finished, [&] {
        run.results = u->results();
        finished = true;
    });
    u->start();
    QDeadlineTimer deadline(60000);
    while (!finished && !deadline.hasExpired())
        QTest::qWait(10);
    return run;
}


TaskSnapshot completed(quint64 id, const QString &dir, const QStringList &names, const QString &group = {},
                       const QString &password = {})
{
    TaskSnapshot t;
    t.id = TaskId{id};
    t.state = TaskState::Completed;
    t.spec.saveDir = dir;
    if (!group.isEmpty())
        t.spec.options.insert(QStringLiteral("group.name"), group);
    if (!password.isEmpty())
        t.spec.options.insert(QStringLiteral("unpack.password"), password);
    for (int i = 0; i < names.size(); ++i)
        t.files << FileEntry{i, names[i], -1, -1, true, 4};
    return t;
}
} // namespace

class TstUnpack : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void init() { m_dir = std::make_unique<QTemporaryDir>(); }
    void sniffByBytes();
    void volumesAndHints();
    void passwordOrderAndOutcomes();
    void hintFileBeside();
    void multiVolume();
    void disguisedMp4Zip();
    void nestedThreeLayers();
    void deleteAfterSuccess();
    void erabuCliArgsAndErrors();
    void hookWaitsForGroupAndVolumes();
    void pageTaskJoinsItsGroupWhenItStarts();
    void downloadThenUnpack();
    void pluginLoadsAndForwardsNotes();

private:
    QString path(const QString &rel) const { return m_dir->filePath(rel); }
    std::unique_ptr<QTemporaryDir> m_dir;
};

void TstUnpack::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    for (const char *n : {"7zz", "7z", "7za"})
        if (g_7z.isEmpty())
            g_7z = QStandardPaths::findExecutable(QString::fromLatin1(n));
    if (g_7z.isEmpty())
        QSKIP("7-Zip (7zz / 7z), which the stand-in hx-erabu runs on, is not installed");
    static QTemporaryDir bin;
    g_erabu = bin.filePath(QStringLiteral("hx-erabu"));
    writeFile(g_erabu, QByteArray(kErabuOn7z).replace("$SEVENZ", g_7z.toUtf8()));
    QFile(g_erabu).setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

void TstUnpack::sniffByBytes()
{
    writeFile(path("src/a.txt"), "hello");
    QVERIFY(sevenZ(path("src"), {"a", "-t7z", path("plain.7z"), "a.txt"}));
    QVERIFY(sevenZ(path("src"), {"a", "-tzip", path("z.zip"), "a.txt"}));
    QVERIFY(QFile::copy(path("plain.7z"), path("noext")));
    QVERIFY(QFile::copy(path("z.zip"), path("readme.txt")));
    writeFile(path("video.mp4"), mp4Carrier(readFile(path("z.zip"))));
    writeFile(path("real.mp4"), mp4Carrier(noise(200000, 3)));
    writeFile(path("notes.txt"), "解压密码: abc\njust text, nothing packed here\n");
    QVERIFY(sevenZ(path("src"), {"a", "-tzip", path("doc.docx"), "a.txt"}));   // a zip named as a document

    QCOMPARE(sniffArchive(path("plain.7z")).format, QStringLiteral("7z"));
    QVERIFY(!sniffArchive(path("plain.7z")).disguised);
    QCOMPARE(sniffArchive(path("noext")).format, QStringLiteral("7z"));
    QVERIFY(sniffArchive(path("noext")).disguised);
    QCOMPARE(sniffArchive(path("readme.txt")).format, QStringLiteral("zip"));
    QVERIFY(sniffArchive(path("readme.txt")).disguised);
    QCOMPARE(sniffArchive(path("video.mp4")).format, QStringLiteral("zip"));
    QVERIFY(!sniffArchive(path("real.mp4")).isArchive());
    QVERIFY(!sniffArchive(path("notes.txt")).isArchive());
    QVERIFY(!sniffArchive(path("doc.docx")).isArchive());

    // a raw 7z in the middle of a video (no zip directory at the end)
    writeFile(path("mid.mp4"), mp4Carrier(readFile(path("plain.7z")) + noise(3000, 4)));
    QCOMPARE(sniffArchive(path("mid.mp4")).format, QStringLiteral("7z"));
}

void TstUnpack::volumesAndHints()
{
    QCOMPARE(volumeName("a.7z.001").base, QStringLiteral("a.7z"));
    QVERIFY(volumeName("a.7z.001").first);
    QVERIFY(!volumeName("a.7z.002").first);
    QVERIFY(volumeName("Pack.part1.rar").first);
    QVERIFY(volumeName("Pack.part01.rar").first);
    QVERIFY(!volumeName("Pack.part2.rar").first);
    QVERIFY(!volumeName("x.z01").first);
    QVERIFY(!volumeName("x.r00").first);
    QCOMPARE(volumeName("x.zip").index, -1);
    QCOMPARE(archiveStem("Pack.part1.rar"), QStringLiteral("Pack"));
    QCOMPARE(archiveStem("a.7z.001"), QStringLiteral("a"));
    QCOMPARE(archiveStem("v.mp4"), QStringLiteral("v"));

    for (const char *n : {"s.7z.001", "s.7z.002", "s.7z.003", "x.zip", "x.z01", "x.z02"})
        writeFile(path(QString::fromLatin1(n)), "v");
    QCOMPARE(volumeSet(path("s.7z.001")).size(), 3);
    QCOMPARE(volumeSet(path("x.zip")), QStringList({path("x.zip"), path("x.z01"), path("x.z02")}));
    QVERIFY(!volumeSetIncomplete(path("s.7z.001")));
    writeFile(path("s.7z.004.hxidm"), "partial");
    QVERIFY(volumeSetIncomplete(path("s.7z.001")));
    QFile::remove(path("s.7z.004.hxidm"));
    QFile::remove(path("s.7z.002"));
    QVERIFY(volumeSetIncomplete(path("s.7z.001")));

    QCOMPARE(passwordHintsIn("下载后解压密码：【mikuclub】。\n"), QStringList{"mikuclub"});
    QCOMPARE(passwordHintsIn("解压码 abc123"), QStringList{"abc123"});
    QCOMPARE(passwordHintsIn("密码: p1\npassword=p2"), QStringList({"p1", "p2"}));
    QVERIFY(passwordHintsIn("这是密码学的书").isEmpty());
}

void TstUnpack::passwordOrderAndOutcomes()
{
    writeFile(path("src/song/a.flac"), noise(30000, 1));
    writeFile(path("src/song/b.txt"), "lyrics");
    QVERIFY(sevenZ(path("src"), {"a", "-t7z", "-pright", "-mhe=on", path("dl/pack.7z"), "song"}));

    Run run = unpackNow({.files = {path("dl/pack.7z")}, .groupName = "文章标题", .passwords = {"wrong", "right"}, .erabu = g_erabu});
    QCOMPARE(run.results.size(), 1);
    QCOMPARE(run.results[0].outcome, Outcome::Extracted);
    // the one folder inside becomes the output, named after the group
    QCOMPARE(run.results[0].output, path("dl/文章标题"));
    QCOMPARE(readFile(path("dl/文章标题/a.flac")), noise(30000, 1));
    QCOMPARE(readFile(path("dl/文章标题/b.txt")), QByteArray("lyrics"));
    QVERIFY(QFile::exists(path("dl/pack.7z")));   // kept: deleteArchives is off
    QVERIFY(run.notes.first().startsWith(QStringLiteral("解压中")));
    QVERIFY(run.notes.last().startsWith(QStringLiteral("已解压")));

    run = unpackNow({.files = {path("dl/pack.7z")}, .erabu = g_erabu});
    QCOMPARE(run.results[0].outcome, Outcome::NeedPassword);
    QVERIFY(run.notes.last().startsWith(QStringLiteral("需要密码")));
    run = unpackNow({.files = {path("dl/pack.7z")}, .passwords = {"nope", "nope2"}, .erabu = g_erabu});
    QCOMPARE(run.results[0].outcome, Outcome::WrongPassword);
    QVERIFY(run.notes.last().startsWith(QStringLiteral("密码错误")));
    QVERIFY(!QFileInfo::exists(path("dl/pack")));
    QVERIFY(leftovers(path("dl")).isEmpty());
}

void TstUnpack::hintFileBeside()
{
    writeFile(path("src/x.bin"), noise(1000, 2));
    QVERIFY(sevenZ(path("src"), {"a", "-tzip", "-phinted", path("dl/files.zip"), "x.bin"}));
    writeFile(path("dl/说明.txt"), QStringLiteral("感谢下载\n解压密码：hinted\n").toUtf8());
    const Run run = unpackNow({.files = {path("dl/files.zip"), path("dl/说明.txt")}, .erabu = g_erabu});
    QCOMPARE(run.results.size(), 1);   // the .txt is not an archive
    QCOMPARE(run.results[0].outcome, Outcome::Extracted);
    QCOMPARE(readFile(path("dl/files/x.bin")), noise(1000, 2));
}

void TstUnpack::multiVolume()
{
    writeFile(path("src/big.bin"), noise(350000, 5));
    QVERIFY(sevenZ(path("src"), {"a", "-t7z", "-mx0", "-v100k", "-pvol", path("dl/set.7z"), "big.bin"}));
    QVERIFY(QFile::exists(path("dl/set.7z.003")));
    QStringList files;
    for (const QString &n : QDir(path("dl")).entryList(QDir::Files))
        files << path("dl/" + n);

    // the last volume still downloading: wait, do not touch anything
    QVERIFY(QFile::rename(path("dl/set.7z.004"), path("dl/set.7z.004.hxidm")));
    Run run = unpackNow({.files = files, .passwords = {"vol"}, .erabu = g_erabu});
    QCOMPARE(run.results.size(), 1);
    QCOMPARE(run.results[0].outcome, Outcome::MissingVolumes);
    QVERIFY(run.notes.last().startsWith(QStringLiteral("等待分卷")));
    QVERIFY(QFile::rename(path("dl/set.7z.004.hxidm"), path("dl/set.7z.004")));

    run = unpackNow({.files = files, .passwords = {"vol"}, .erabu = g_erabu});
    QCOMPARE(run.results.size(), 1);   // once for the set, not once per volume
    QCOMPARE(run.results[0].outcome, Outcome::Extracted);
    QCOMPARE(readFile(path("dl/set/big.bin")), noise(350000, 5));
}

void TstUnpack::disguisedMp4Zip()
{
    writeFile(path("src/pic.png"), noise(4000, 6));
    QVERIFY(sevenZ(path("src"), {"a", "-tzip", "-pmp4pw", path("z.zip"), "pic.png"}));
    writeFile(path("dl/第01集.mp4"), mp4Carrier(readFile(path("z.zip"))));
    const Run run = unpackNow({.files = {path("dl/第01集.mp4")}, .passwords = {"mp4pw"}, .erabu = g_erabu});
    QCOMPARE(run.results.size(), 1);
    QCOMPARE(run.results[0].outcome, Outcome::Extracted);
    QCOMPARE(readFile(path("dl/第01集/pic.png")), noise(4000, 6));
}

void TstUnpack::nestedThreeLayers()
{
    // layer 3: a zip disguised as data.txt; layer 2: a 7z with its password in a note beside it; layer 1: an mp4 carrier
    writeFile(path("l3/final.bin"), noise(5000, 7));
    QVERIFY(sevenZ(path("l3"), {"a", "-tzip", path("l2/data.txt"), "final.bin"}));
    QVERIFY(sevenZ(path("l2"), {"a", "-t7z", "-pinner", "-mhe=on", path("l1/inner.7z"), "data.txt"}));
    writeFile(path("l1/密码.txt"), QStringLiteral("解压密码: inner").toUtf8());
    QVERIFY(sevenZ(path("l1"), {"a", "-tzip", path("outer.zip"), "inner.7z", "密码.txt"}));
    writeFile(path("dl/ep.mp4"), mp4Carrier(readFile(path("outer.zip"))));

    const Run run = unpackNow({.files = {path("dl/ep.mp4")}, .groupName = "合集", .erabu = g_erabu});
    QCOMPARE(run.results.size(), 3);
    for (const ArchiveResult &r : run.results)
        QVERIFY2(r.outcome == Outcome::Extracted, qPrintable(r.archive + " " + outcomeWord(r.outcome) + " " + r.message));
    QCOMPARE(run.results[2].depth, 2);
    // every layer landed in the group folder: inner.7z and data.txt were alone beside their notes, so replaced by content
    QCOMPARE(readFile(path("dl/合集/final.bin")), noise(5000, 7));
    QVERIFY(QFile::exists(path("dl/合集/密码.txt")));
    QVERIFY(!QFile::exists(path("dl/合集/inner.7z")));
    QVERIFY(!QFile::exists(path("dl/合集/data.txt")));
    QVERIFY(QFile::exists(path("dl/ep.mp4")));
    QVERIFY(leftovers(path("dl")).isEmpty());
}

void TstUnpack::deleteAfterSuccess()
{
    writeFile(path("src/k.bin"), noise(50000, 8));
    QVERIFY(sevenZ(path("src"), {"a", "-t7z", "-mx0", "-v20k", path("dl/d.7z"), "k.bin"}));
    QStringList files;
    for (const QString &n : QDir(path("dl")).entryList(QDir::Files))
        files << path("dl/" + n);
    const Run run = unpackNow({.files = files, .erabu = g_erabu, .deleteArchives = true});
    QCOMPARE(run.results.value(0).outcome, Outcome::Extracted);
    QCOMPARE(readFile(path("dl/d/k.bin")), noise(50000, 8));
    QCOMPARE(QDir(path("dl")).entryList(QDir::Files), QStringList());   // every volume gone
}

void TstUnpack::erabuCliArgsAndErrors()
{
    // Stands in for `HX-Erabu.AppImage extract ARCHIVE -o DIR [--password-file -]`: records argv and stdin, answers
    // with archive::Status exit codes (5 wrong password), writes one file into -o
    const QString log = path("erabu.log");
    const QString fake = path("bin/hx-erabu");
    writeFile(fake, QStringLiteral("#!/bin/sh\n"
                                   "echo \"argv: $*\" >> '%1'\n"
                                   "pw=''; case \" $* \" in *' --password-file - '*) read -r pw ;; esac\n"
                                   "echo \"stdin: $pw\" >> '%1'\n"
                                   "[ \"$pw\" = right ] || exit 5\n"
                                   "mkdir -p \"$4\" && echo unpacked > \"$4/out.txt\"\n").arg(log).toUtf8());
    QFile(fake).setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    writeFile(path("src/a.txt"), "a");
    QVERIFY(sevenZ(path("src"), {"a", "-t7z", path("dl/e.7z"), "a.txt"}));

    QCOMPARE(resolveErabu(fake), fake);
    QVERIFY(resolveErabu(path("nowhere/HX-Erabu.AppImage")).isEmpty());
    Run run = unpackNow({.files = {path("dl/e.7z")}, .passwords = {"bad", "right"}, .erabu = fake});
    QCOMPARE(run.results.value(0).outcome, Outcome::Extracted);
    QCOMPARE(readFile(path("dl/e/out.txt")), QByteArray("unpacked\n"));
    const QStringList lines = QString::fromUtf8(readFile(log)).split(u'\n', Qt::SkipEmptyParts);
    QCOMPARE(lines.size(), 4);
    QVERIFY(lines[0].startsWith(QStringLiteral("argv: extract %1 -o %2/.hxidm-unpack-").arg(path("dl/e.7z"), path("dl"))));
    QVERIFY(lines[0].endsWith(QLatin1String(" --password-file -")));
    QVERIFY(!lines[0].contains(QLatin1String("bad")) && !lines[2].contains(QLatin1String("right")));   // never in argv
    QCOMPARE(lines[1], QStringLiteral("stdin: bad"));
    QCOMPARE(lines[3], QStringLiteral("stdin: right"));

    // No fallback extractor: an Erabu that cannot start (no FUSE for the AppImage: 127) or none at all is an error
    writeFile(fake, "#!/bin/sh\necho 'dlopen(): error loading libfuse.so.2' >&2\nexit 127\n");
    run = unpackNow({.files = {path("dl/e.7z")}, .erabu = fake});
    QCOMPARE(run.results.value(0).outcome, Outcome::Failed);
    QVERIFY2(run.notes.last().contains(QStringLiteral("HX-Erabu 无法运行")) && run.notes.last().contains(QLatin1String("libfuse")),
             qPrintable(run.notes.last()));
    run = unpackNow({.files = {path("dl/e.7z")}, .erabu = {}});
    QCOMPARE(run.results.value(0).outcome, Outcome::Failed);
    QVERIFY(run.notes.last().contains(QStringLiteral("没找到 HX-Erabu")));
    QVERIFY(!QFileInfo::exists(path("dl/e (2)")));
    QVERIFY(leftovers(path("dl")).isEmpty());
}

// A page task learns its group (the article title) only from its resolve, after Added; a share handed off from
// that page is added with the group. The page task joins when it starts, so the share alone does not unpack early.
void TstUnpack::pageTaskJoinsItsGroupWhenItStarts()
{
    writeFile(path("src/k.bin"), noise(150000, 12));
    QVERIFY(sevenZ(path("src"), {"a", "-t7z", "-mx0", "-v100k", path("dl/k.7z"), "k.bin"}));
    UnpackHook hook;
    hook.setSettings(Settings::fromJson(QJsonObject{{"erabuPath", g_erabu}}));
    QStringList notes;
    connect(&hook, &UnpackHook::taskNote, this, [&](quint64, const QString &l) { notes << l; });
    QSignalSpy idle(&hook, &UnpackHook::idle);

    TaskSnapshot page = completed(1, path("dl"), {"k.7z.001"}, "文章");
    TaskSnapshot pageAdded = page;
    pageAdded.spec.options.remove(QStringLiteral("group.name"));
    const TaskSnapshot share = completed(2, path("dl"), {"k.7z.002"}, "文章");
    hook.onEvent({TaskEvent::Kind::Added, pageAdded});
    hook.onEvent({TaskEvent::Kind::Added, share});
    hook.onEvent({TaskEvent::Kind::Started, page});
    hook.onEvent({TaskEvent::Kind::Started, page});   // resumed: still one member
    hook.onEvent({TaskEvent::Kind::Completed, share});
    QCOMPARE(notes, QStringList{QStringLiteral("等待同组 1 个任务下载完再解压")});
    QVERIFY(!hook.busy());
    hook.onEvent({TaskEvent::Kind::Completed, page});
    QTRY_VERIFY_WITH_TIMEOUT(idle.count() > 0 && !hook.busy(), 30000);
    QVERIFY2(notes.last().startsWith(QStringLiteral("已解压")), qPrintable(notes.join('\n')));
    QCOMPARE(readFile(path("dl/文章/k.bin")), noise(150000, 12));
}

void TstUnpack::hookWaitsForGroupAndVolumes()
{
    writeFile(path("src/g.bin"), noise(150000, 10));
    QVERIFY(sevenZ(path("src"), {"a", "-t7z", "-mx0", "-v100k", "-pgp", path("dl/g.7z"), "g.bin"}));
    UnpackHook hook;
    hook.setSettings(Settings::fromJson(QJsonObject{{"erabuPath", g_erabu}, {"passwords", "x gp"}}));
    QStringList notes;
    QList<quint64> noteIds;
    connect(&hook, &UnpackHook::taskNote, this, [&](quint64 id, const QString &l) { noteIds << id; notes << l; });
    QSignalSpy idle(&hook, &UnpackHook::idle);

    // two tasks of one article, one volume each: nothing happens until both are done
    const TaskSnapshot a = completed(1, path("dl"), {"g.7z.001"}, "文章");
    const TaskSnapshot b = completed(2, path("dl"), {"g.7z.002"}, "文章");
    hook.onEvent({TaskEvent::Kind::Added, a});
    hook.onEvent({TaskEvent::Kind::Added, b});
    hook.onEvent({TaskEvent::Kind::Completed, a});
    QCOMPARE(notes, QStringList{QStringLiteral("等待同组 1 个任务下载完再解压")});
    QVERIFY(!hook.busy());
    hook.onEvent({TaskEvent::Kind::Completed, b});
    QTRY_VERIFY_WITH_TIMEOUT(idle.count() > 0 && !hook.busy(), 30000);
    QVERIFY2(notes.last().startsWith(QStringLiteral("已解压")), qPrintable(notes.join('\n')));
    QVERIFY(noteIds.contains(1) && noteIds.contains(2));
    QCOMPARE(readFile(path("dl/文章/g.bin")), noise(150000, 10));

    // no group: the first volume lands first, the set waits, the second volume's task brings it back
    writeFile(path("src2/h.bin"), noise(150000, 11));
    QVERIFY(sevenZ(path("src2"), {"a", "-t7z", "-mx0", "-v100k", path("dl2/h.7z"), "h.bin"}));
    QVERIFY(QFile::rename(path("dl2/h.7z.002"), path("dl2/h.7z.002.hxidm")));
    notes.clear();
    idle.clear();
    hook.onEvent({TaskEvent::Kind::Completed, completed(3, path("dl2"), {"h.7z.001"})});
    QTRY_VERIFY_WITH_TIMEOUT(idle.count() > 0, 30000);
    QCOMPARE(notes.last(), QStringLiteral("等待分卷：h.7z.001"));
    QVERIFY(QFile::rename(path("dl2/h.7z.002.hxidm"), path("dl2/h.7z.002")));
    idle.clear();
    hook.onEvent({TaskEvent::Kind::Completed, completed(4, path("dl2"), {"h.7z.002"})});
    QTRY_VERIFY_WITH_TIMEOUT(idle.count() > 0 && !hook.busy(), 30000);
    QVERIFY2(notes.last().startsWith(QStringLiteral("已解压")), qPrintable(notes.join('\n')));
    QCOMPARE(readFile(path("dl2/h/h.bin")), noise(150000, 11));
}

void TstUnpack::downloadThenUnpack()
{
    writeFile(path("src/track.flac"), noise(80000, 12));
    QVERIFY(sevenZ(path("src"), {"a", "-tzip", "-pmiku", path("share.zip"), "track.flac"}));
    TestHttpServer server;
    server.route("/f/abc", TestRoute{200, "application/octet-stream", mp4Carrier(readFile(path("share.zip"))), {}});

    auto http = http::makeEngine();
    auto tm = core::makeTaskManagerImpl({.dataDir = path("data"), .pollInterval = 20ms, .retryBase = 10ms, .maxRetries = 0});
    UnpackHook hook;
    hook.setSettings(Settings::fromJson(QJsonObject{{"erabuPath", g_erabu}}));
    tm->registry().addEngine(http.get());
    tm->registry().addHook(&hook);
    QStringList notes;
    connect(&hook, &UnpackHook::taskNote, this, [&](quint64, const QString &l) { notes << l; });

    TaskSpec spec;
    spec.source = server.url("/f/abc");
    spec.saveDir = path("dl");
    spec.fileName = QStringLiteral("分享视频.mp4");
    spec.options.insert(QStringLiteral("group.name"), QStringLiteral("终音社 文章"));
    spec.options.insert(QStringLiteral("unpack.password"), QStringLiteral("x\nmiku"));
    const TaskId id = tm->add(spec);
    QTRY_VERIFY_WITH_TIMEOUT(tm->task(id) && tm->task(id)->state == TaskState::Completed, 30000);
    QTRY_VERIFY_WITH_TIMEOUT(!notes.isEmpty() && notes.last().startsWith(QStringLiteral("已解压")), 30000);
    QCOMPARE(readFile(path("dl/终音社 文章/track.flac")), noise(80000, 12));
    tm.reset();
}

void TstUnpack::pluginLoadsAndForwardsNotes()
{
    TestRegistry reg;
    plugin::MemoryPluginSettingsStore store;
    plugin::PluginHost host(reg, {QStringLiteral(HXIDM_BUILT_PLUGINS)}, store);
    host.loadAll();
    const auto plugins = host.plugins();
    const auto it = std::find_if(plugins.begin(), plugins.end(), [](const auto &p) { return p.info.id == "hx.unpack"; });
    QVERIFY(it != plugins.end());
    QVERIFY2(it->error.isEmpty(), qPrintable(it->error));
    const QJsonObject props = it->info.settingsSchema.value("properties").toObject();
    QVERIFY(props.value("passwords").toObject().value("secret").toBool());
    QCOMPARE(props.value("deleteArchives").toObject().value("default").toBool(true), false);
    QVERIFY(host.configure("hx.unpack", QJsonObject{{"erabuPath", g_erabu}}));

    writeFile(path("src/a.txt"), "a");
    QVERIFY(sevenZ(path("src"), {"a", "-tzip", path("dl/p.zip"), "a.txt"}));
    QSignalSpy notes(&host, &plugin::PluginHost::taskNote);
    const auto hooks = reg.hooks();
    const auto h = std::find_if(hooks.begin(), hooks.end(), [](Hook *x) { return x->id() == "unpack"; });
    QVERIFY(h != hooks.end());
    (*h)->onEvent({TaskEvent::Kind::Completed, completed(7, path("dl"), {"p.zip"})});
    QTRY_VERIFY_WITH_TIMEOUT(!notes.isEmpty() && notes.last().at(1).toString().startsWith(QStringLiteral("已解压")), 30000);
    QCOMPARE(notes.last().at(0).value<quint64>(), quint64(7));
    QCOMPARE(readFile(path("dl/p/a.txt")), QByteArray("a"));
}

QTEST_GUILESS_MAIN(TstUnpack)
#include "tst_unpack.moc"
