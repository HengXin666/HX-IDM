#include "TaskFormat.h"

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
    return s == TaskState::Downloading || s == TaskState::Resolving || s == TaskState::Selecting
        || s == TaskState::Verifying || s == TaskState::Queued;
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
    const QString name = t.displayName.isEmpty() ? nameFromSource(t.spec.source) : t.displayName;
    const QString ext = QFileInfo(name).suffix().toLower();
    for (const auto &g : extGroups())
        if (g.exts.contains(ext))
            return QString::fromLatin1(g.category);
    return QStringLiteral("other");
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
    const QString name = t.displayName.isEmpty() ? nameFromSource(t.spec.source) : t.displayName;
    return esc(name) + QLatin1Char('\t') + esc(t.spec.source) + QLatin1Char('\t')
        + (t.progress.total >= 0 ? QString::number(t.progress.total) : QString());
}

} // namespace hxidm::app
