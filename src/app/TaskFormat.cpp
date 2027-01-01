#include "TaskFormat.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QUrlQuery>

namespace hxidm::app {

QString stateKey(TaskState s)
{
    switch (s) {
    case TaskState::Queued: return QStringLiteral("queued");
    case TaskState::Resolving: return QStringLiteral("resolving");
    case TaskState::Selecting: return QStringLiteral("selecting");
    case TaskState::Downloading: return QStringLiteral("downloading");
    case TaskState::Paused: return QStringLiteral("paused");
    case TaskState::Seeding: return QStringLiteral("seeding");
    case TaskState::Verifying: return QStringLiteral("verifying");
    case TaskState::Completed: return QStringLiteral("completed");
    case TaskState::Failed: return QStringLiteral("failed");
    }
    return {};
}

bool isActive(TaskState s)
{
    return s == TaskState::Downloading || s == TaskState::Resolving || s == TaskState::Verifying
        || s == TaskState::Queued;
}

bool isTransferring(TaskState s)
{
    return s == TaskState::Downloading || s == TaskState::Seeding;
}

QString stateLabel(const TaskSnapshot &t)
{
    switch (t.state) {
    case TaskState::Queued: return QObject::tr("排队中");
    case TaskState::Resolving: return QObject::tr("解析中");
    case TaskState::Selecting: return QObject::tr("等待选择文件");
    case TaskState::Downloading:
        // Nothing received and nothing flowing yet: still opening connections.
        return t.progress.done <= 0 && t.progress.downSpeed <= 0 ? QObject::tr("连接中") : QObject::tr("下载中");
    case TaskState::Paused: return QObject::tr("已暂停");
    case TaskState::Seeding: return QObject::tr("做种中");
    case TaskState::Verifying: return QObject::tr("校验中");
    case TaskState::Completed: return QObject::tr("已完成");
    case TaskState::Failed:
        return t.error.message.isEmpty() ? QObject::tr("出错") : QObject::tr("出错：%1").arg(t.error.message);
    }
    return {};
}

QString stateText(TaskState s)
{
    switch (s) {
    case TaskState::Queued: return QObject::tr("排队中");
    case TaskState::Resolving: return QObject::tr("解析中");
    case TaskState::Selecting: return QObject::tr("等待选择文件");
    case TaskState::Downloading: return QObject::tr("下载中");
    case TaskState::Paused: return QObject::tr("已暂停");
    case TaskState::Seeding: return QObject::tr("做种中");
    case TaskState::Verifying: return QObject::tr("校验中");
    case TaskState::Completed: return QObject::tr("已完成");
    case TaskState::Failed: return QObject::tr("出错");
    }
    return {};
}

bool holdsQueueSlot(TaskState s)
{
    return s == TaskState::Resolving || s == TaskState::Downloading || s == TaskState::Verifying;
}

QString cronNextText(const QString &cron, const QDateTime &now)
{
    const QStringList f = cron.simplified().split(QLatin1Char(' '));
    if (f.size() != 5)
        return {};
    bool okM = false, okH = false;
    const int minute = f[0].toInt(&okM), hour = f[1].toInt(&okH);
    if (!okM || !okH || minute < 0 || minute > 59 || hour < 0 || hour > 23)
        return {};
    const QString hhmm = QStringLiteral("%1:%2").arg(hour, 2, 10, QLatin1Char('0')).arg(minute, 2, 10, QLatin1Char('0'));
    return QTime(hour, minute) > now.time() ? hhmm : QObject::tr("明天 %1").arg(hhmm);
}

QString waitReasonOf(const TaskSnapshot &t, const QList<QueueConfig> &queues, int slotsTaken, const QDateTime &now)
{
    if (t.state != TaskState::Queued)
        return {};
    QueueConfig q;
    q.name = t.spec.queue;
    for (const auto &c : queues)
        if (c.name == t.spec.queue)
            q = c;
    const int max = qMax(1, q.maxActive);
    if (slotsTaken >= max)
        return QObject::tr("等待空位（%1/%2）").arg(slotsTaken).arg(max);
    if (!q.scheduleCron.isEmpty()) {
        const QString at = cronNextText(q.scheduleCron, now);
        return at.isEmpty() ? QObject::tr("等待计划开始") : QObject::tr("等待计划 %1 开始").arg(at);
    }
    return QObject::tr("即将开始");
}

QString sourceHostOf(const QString &source)
{
    const QUrl url(source);
    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https") && scheme != QLatin1String("ftp"))
        return {};
    QString host = url.host();
    if (host.startsWith(QLatin1String("www.")))
        host = host.mid(4);
    return host;
}

int fileCountOf(const TaskSnapshot &t)
{
    if (t.engine == QLatin1String("multi"))
        return int(t.files.size());
    return t.files.size() > 1 ? int(t.files.size()) : 0;
}

qint64 totalOf(const TaskSnapshot &t)
{
    if (t.progress.total > 0 || t.files.isEmpty())
        return t.progress.total;
    // The ticked files' sizes; one ticked file of unknown size makes the total unknown (-1), never a short sum.
    // Only when nothing is ticked does the whole list's size stand in.
    qint64 wanted = 0, all = 0;
    bool anyWanted = false, allKnown = true;
    for (const auto &f : t.files) {
        if (f.wanted) {
            anyWanted = true;
            if (f.size < 0)
                return -1;
            wanted += f.size;
        }
        if (f.size < 0)
            allKnown = false;
        else
            all += f.size;
    }
    if (anyWanted)
        return wanted > 0 ? wanted : t.progress.total;
    return allKnown && all > 0 ? all : -1;
}

bool totalExactOf(const TaskSnapshot &t)
{
    if (t.state == TaskState::Completed || t.state == TaskState::Seeding)
        return true;
    if (t.engine == QLatin1String("hls") || t.engine == QLatin1String("dash"))
        return false;   // extrapolated from the fragments fetched so far
    if (t.progress.total > 0)
        return true;
    if (t.files.isEmpty())
        return false;
    for (const auto &f : t.files)
        if (f.wanted && f.size <= 0)
            return false;
    return totalOf(t) > 0;
}

int fileRowAtOffset(const TaskSnapshot &t, qint64 offset, qint64 *base)
{
    if (fileCountOf(t) == 0 || t.engine == QLatin1String("bt") || offset < 0)
        return -1;
    qint64 at = 0;
    for (int i = 0; i < t.files.size(); ++i) {
        const auto &f = t.files.at(i);
        if (!f.wanted)
            continue;
        if (f.size < 0)
            return -1;
        if (offset < at + f.size) {
            if (base)
                *base = at;
            return i;
        }
        at += f.size;
    }
    return -1;
}

QString openTargetOf(const TaskSnapshot &t)
{
    const QDir dir(t.spec.saveDir);
    if (t.files.size() > 1) {
        const QString top = t.files.first().path.section(QLatin1Char('/'), 0, 0, QString::SectionSkipEmpty);
        bool oneDir = !top.isEmpty();
        for (const auto &f : t.files)
            oneDir = oneDir && f.path.contains(QLatin1Char('/'))
                && f.path.section(QLatin1Char('/'), 0, 0, QString::SectionSkipEmpty) == top;
        return oneDir ? dir.filePath(top) : t.spec.saveDir;
    }
    if (t.state != TaskState::Completed && t.state != TaskState::Seeding)
        return t.spec.saveDir;
    const QString name = !t.spec.fileName.isEmpty() ? t.spec.fileName
        : t.files.size() == 1 ? t.files.first().path : displayNameOf(t);
    return dir.filePath(name);
}

namespace {
// The share code a resolver link ends in (qfile.qq.com/q/<code>): what core names a task before it knows better.
bool isCodeName(const TaskSnapshot &t, const QString &name)
{
    if (name.isEmpty())
        return true;
    const QUrl url(t.spec.source);
    return name == url.fileName(QUrl::FullyDecoded) && QFileInfo(name).suffix().isEmpty();
}

QString leafOf(const QString &path)
{
    return path.section(QLatin1Char('/'), -1, -1, QString::SectionSkipEmpty);
}
} // namespace

QString displayNameOf(const TaskSnapshot &t)
{
    const QString core = t.displayName.isEmpty() ? nameFromSource(t.spec.source) : t.displayName;
    const bool torrent = t.engine == QLatin1String("bt") || t.spec.source.startsWith(QLatin1String("magnet:"));
    if (torrent || fileCountOf(t) == 0 || !isCodeName(t, t.displayName))
        return core;
    if (t.files.size() == 1)
        return leafOf(t.files.first().path);
    // One folder holding everything names the share; otherwise "first file 等 N 个文件".
    const QString top = t.files.first().path.section(QLatin1Char('/'), 0, 0, QString::SectionSkipEmpty);
    bool oneDir = t.files.first().path.contains(QLatin1Char('/'));
    for (const auto &f : t.files)
        oneDir = oneDir && f.path.section(QLatin1Char('/'), 0, 0, QString::SectionSkipEmpty) == top
            && f.path.contains(QLatin1Char('/'));
    if (oneDir && !top.isEmpty())
        return top;
    return QObject::tr("%1 等 %2 个文件").arg(leafOf(t.files.first().path)).arg(t.files.size());
}

namespace {
struct ExtGroup { const char *category; QStringList exts; };

const QList<ExtGroup> &extGroups()
{
    static const QList<ExtGroup> groups = {
        {"video", {"mp4", "mkv", "avi", "mov", "webm", "flv", "ts", "m4v", "wmv", "m3u8", "mpd"}},
        {"audio", {"mp3", "flac", "wav", "aac", "m4a", "ogg", "opus", "ape"}},
        {"document", {"pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "txt", "md", "epub", "csv"}},
        {"archive", {"zip", "rar", "7z", "tar", "gz", "xz", "zst", "bz2", "tgz"}},
        {"program", {"exe", "msi", "dmg", "deb", "rpm", "appimage", "apk", "iso", "pkg"}},
        {"torrent", {"torrent"}},
    };
    return groups;
}
} // namespace

QString categoryOf(const TaskSnapshot &t)
{
    if (t.engine == QLatin1String("bt") || t.spec.source.startsWith(QLatin1String("magnet:")))
        return QStringLiteral("torrent");
    if (t.engine == QLatin1String("hls") || t.engine == QLatin1String("dash"))
        return QStringLiteral("video");
    auto byExt = [](const QString &name) {
        const QString ext = QFileInfo(name).suffix().toLower();
        for (const auto &g : extGroups())
            if (g.exts.contains(ext))
                return QString::fromLatin1(g.category);
        return QStringLiteral("other");
    };
    const QString own = byExt(displayNameOf(t));
    if (own != QLatin1String("other") || t.files.size() < 2)
        return own;
    // A folder of files: the category holding most of its bytes (videos plus a PDF is a video download).
    QHash<QString, qint64> bytes;
    for (const auto &f : t.files)
        bytes[byExt(f.path)] += qMax<qint64>(f.size, 1);
    QString best = QStringLiteral("other");
    qint64 most = 0;
    for (auto it = bytes.cbegin(); it != bytes.cend(); ++it)
        if (it.value() > most || (it.value() == most && it.key() < best)) {
            most = it.value();
            best = it.key();
        }
    return best;
}

QString seriesKey(const QString &name)
{
    static const QList<QRegularExpression> patterns = {
        QRegularExpression(QStringLiteral(R"(^(.+?)[\s._-]*S\d{1,2}E\d{1,4})"), QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(QStringLiteral(R"(^(.+?)\s*第\s*\d+\s*[话話集期])")),
        QRegularExpression(QStringLiteral(R"(^(.+?)\s+-\s+\d{1,4}(?:\D|$))")),
    };
    for (const auto &re : patterns) {
        const auto m = re.match(name);
        if (m.hasMatch()) {
            QString title = m.captured(1);
            title.replace(QLatin1Char('.'), QLatin1Char(' ')).replace(QLatin1Char('_'), QLatin1Char(' '));
            return title.trimmed();
        }
    }
    return {};
}

qint64 etaSeconds(const TaskProgress &p)
{
    if (p.total <= 0 || p.downSpeed <= 0 || p.done >= p.total)
        return -1;
    return (p.total - p.done) / p.downSpeed;
}

QVariantList levelsOf(const ProgressMap &m)
{
    QVariantList out;
    out.reserve(m.levels.size());
    for (char c : m.levels)
        out.append(int(static_cast<unsigned char>(c)));
    return out;
}

QVariantList mapParts(const ProgressMap &m, int maxCells)
{
    QVariantList parts;
    const int n = int(m.levels.size());
    if (n == 0)
        return parts;
    const int cells = qMin(n, maxCells);
    auto bucket = [&](int cell) {
        const int from = cell * n / cells, to = qMax(from + 1, (cell + 1) * n / cells);
        int sum = 0;
        for (int i = from; i < to; ++i)
            sum += static_cast<unsigned char>(m.levels.at(i));
        const int avg = sum / (to - from);
        return avg >= 255 ? 2 : avg > 0 ? 1 : 0;
    };
    static const char *tones[] = {"neutral", "info", "brand"};
    const QStringList labels = {QObject::tr("未下载"), QObject::tr("进行中"), QObject::tr("已完成")};
    int runStart = 0, cur = bucket(0);
    auto flush = [&](int end) {
        parts.append(QVariantMap{{QStringLiteral("label"), labels.at(cur)},
                                 {QStringLiteral("value"), end - runStart},
                                 {QStringLiteral("tone"), QString::fromLatin1(tones[cur])}});
    };
    for (int c = 1; c < cells; ++c) {
        const int b = bucket(c);
        if (b != cur) {
            flush(c);
            runStart = c;
            cur = b;
        }
    }
    flush(cells);
    return parts;
}

QStringList trackersOf(const QString &source)
{
    if (!source.startsWith(QLatin1String("magnet:")))
        return {};
    const QUrlQuery q(QUrl(source).query());
    return q.allQueryItemValues(QStringLiteral("tr"), QUrl::FullyDecoded);
}

QString nameFromSource(const QString &source)
{
    if (source.startsWith(QLatin1String("magnet:"))) {
        QString query = QUrl(source).query(QUrl::FullyEncoded);
        query.replace(QLatin1Char('+'), QLatin1String("%20"));   // magnet links write spaces as '+'
        const QUrlQuery q(query);
        const QString dn = q.queryItemValue(QStringLiteral("dn"), QUrl::FullyDecoded);
        return dn.isEmpty() ? source.left(60) : dn;
    }
    const QUrl url(source);
    const QString file = url.fileName(QUrl::FullyDecoded);
    if (!file.isEmpty())
        return file;
    return url.host().isEmpty() ? source : url.host();
}

QString exportLine(const TaskSnapshot &t)
{
    auto esc = [](QString s) {
        s.replace(QLatin1Char('\\'), QLatin1String("\\\\"));
        s.replace(QLatin1Char('\t'), QLatin1String("\\t"));
        s.replace(QLatin1Char('\n'), QLatin1String("\\n"));
        return s;
    };
    const qint64 total = totalOf(t);
    return esc(displayNameOf(t)) + QLatin1Char('\t') + esc(t.spec.source) + QLatin1Char('\t')
        + (total >= 0 ? QString::number(total) : QString());
}

} // namespace hxidm::app
