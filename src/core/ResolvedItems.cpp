// Names, sizes and save paths for resolver results.
#include "ResolvedItems.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <vector>

namespace hxidm::core {

namespace {
// CON, PRN, AUX, NUL, COM1-9, LPT1-9, with or without an extension ("nul.txt" is NUL too)
bool reservedOnWindows(const QString &name)
{
    static const QRegularExpression re(QStringLiteral(R"(^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\..*)?$)"),
                                       QRegularExpression::CaseInsensitiveOption);
    return re.match(name).hasMatch();
}

QString withNumber(const QString &name, int n)
{
    const QFileInfo fi(name);
    const QString suffix = fi.suffix();
    const QString base = suffix.isEmpty() ? name : fi.completeBaseName();
    return suffix.isEmpty() ? QStringLiteral("%1 (%2)").arg(base).arg(n)
                            : QStringLiteral("%1 (%2).%3").arg(base).arg(n).arg(suffix);
}
} // namespace

QStringList itemPathParts(const QString &title)
{
    static const QRegularExpression sep(QStringLiteral(R"([/\\])"));
    static const QRegularExpression bad(QStringLiteral(R"([<>:"|?*\x00-\x1f])"));
    static const QRegularExpression trailing(QStringLiteral(R"([. ]+$)"));
    QStringList parts;
    for (QString p : title.split(sep, Qt::SkipEmptyParts)) {
        p = p.replace(bad, QStringLiteral("_")).trimmed();
        if (p.isEmpty() || p == QLatin1String(".") || p == QLatin1String(".."))
            continue;
        p.remove(trailing);   // Windows drops them, so "a." and "a" would be one file
        if (p.isEmpty())
            continue;
        if (reservedOnWindows(p))
            p.prepend(QLatin1Char('_'));
        parts.append(p);
    }
    return parts;
}

QString multiItemName(const QList<ResolvedItem> &items)
{
    if (items.isEmpty())
        return {};
    QString folder;
    for (const auto &item : items) {
        const QStringList parts = itemPathParts(item.title);
        if (parts.size() < 2 || (!folder.isEmpty() && parts.first() != folder)) {
            folder.clear();
            break;
        }
        folder = parts.first();
    }
    if (!folder.isEmpty())
        return folder;
    const QStringList first = itemPathParts(items.first().title);
    const QString name = first.isEmpty() ? items.first().title : first.last();
    return QStringLiteral("%1 等 %2 个文件").arg(name).arg(items.size());
}

qint64 multiItemTotal(const QList<ResolvedItem> &items)
{
    qint64 total = 0;
    for (const auto &item : items) {
        if (item.size < 0)
            return -1;
        total += item.size;
    }
    return total;
}

namespace {
const QString kPassword = QStringLiteral("unpack.password");
const QString kShareCode = QStringLiteral("share.code");
const QString kGroup = QStringLiteral("group.name");

QStringList passwordLines(const QVariant &v)
{
    QStringList raw = v.typeId() == QMetaType::QStringList || v.typeId() == QMetaType::QVariantList
                          ? v.toStringList()
                          : v.toString().split(QLatin1Char('\n'));
    QStringList out;
    for (const QString &p : std::as_const(raw)) {
        const QString t = p.trimmed();
        if (!t.isEmpty() && !out.contains(t))
            out << t;
    }
    return out;
}

void mergePasswords(TaskSpec &spec, const QVariant &more)
{
    QStringList all = passwordLines(spec.options.value(kPassword));
    for (const QString &p : passwordLines(more))
        if (!all.contains(p))
            all << p;
    if (!all.isEmpty())
        spec.options.insert(kPassword, all.join(QLatin1Char('\n')));
}
} // namespace

void liftItemMeta(TaskSpec &spec, const ResolvedItem &item)
{
    for (const QString &k : {kShareCode, kGroup}) {
        const QString v = item.extra.value(k).toString().trimmed();
        if (!v.isEmpty() && spec.options.value(k).toString().trimmed().isEmpty())
            spec.options.insert(k, v);
    }
    mergePasswords(spec, item.extra.value(kPassword));
}

void liftGroupMeta(TaskSpec &spec, const QList<ResolvedItem> &items)
{
    QString group;
    bool agree = true;
    for (const ResolvedItem &item : items) {
        mergePasswords(spec, item.extra.value(kPassword));
        const QString g = item.extra.value(kGroup).toString().trimmed();
        if (g.isEmpty())
            continue;
        if (!group.isEmpty() && g != group)
            agree = false;
        group = g;
    }
    if (agree && !group.isEmpty() && spec.options.value(kGroup).toString().trimmed().isEmpty())
        spec.options.insert(kGroup, group);
}

TaskSpec handoffSpec(const TaskSpec &task, const ResolvedItem &item)
{
    TaskSpec s;
    s.source = item.url;
    s.saveDir = task.saveDir;
    s.queue = task.queue;
    s.headers = item.headers;   // never the page's own headers: its Cookie is for its host only
    s.mirrors = item.mirrors;
    s.options = task.options;
    for (const char *k : {"wantedFiles", "autoSelectAll", "variant", "share.code"})
        s.options.remove(QLatin1String(k));
    s.options.insert(QStringLiteral("resolveHops"), resolveHops(task) + 1);
    liftItemMeta(s, item);
    return s;
}

int resolveHops(const TaskSpec &spec)
{
    return spec.options.value(QStringLiteral("resolveHops")).toInt();
}

TaskSpec itemSpec(const TaskSpec &task, const ResolvedItem &item)
{
    TaskSpec s = task;
    s.source = item.url;
    s.fileName.clear();
    s.engine.clear();
    s.mirrors = item.mirrors;
    for (auto it = item.headers.begin(); it != item.headers.end(); ++it)
        s.headers.insert(it.key(), it.value());
    s.options.remove(QStringLiteral("wantedFiles"));
    liftItemMeta(s, item);
    placeItem(s, item);
    return s;
}

ProgressMap coverageMap(const QList<Segment> &segments, qint64 total, int maxCells)
{
    ProgressMap map;
    if (total <= 0)
        return map;
    map.cells = int(std::min<qint64>(maxCells, total));
    std::vector<qint64> covered(map.cells, 0);
    const auto boundary = [&](qint64 c) { return c * total / map.cells; };
    for (const Segment &s : segments) {
        qint64 a = std::max<qint64>(0, s.begin);
        const qint64 b = std::min(total, s.begin + s.done);
        int cell = int(a * map.cells / total);
        while (a < b) {
            while (boundary(cell + 1) <= a)
                ++cell;
            const qint64 upto = std::min(b, boundary(cell + 1));
            covered[cell] += upto - a;
            a = upto;
        }
    }
    map.levels = QByteArray(map.cells, '\0');
    for (int c = 0; c < map.cells; ++c) {
        const qint64 size = std::max<qint64>(1, boundary(c + 1) - boundary(c));
        map.levels[c] = char(std::min<qint64>(255, covered[c] * 255 / size));
    }
    return map;
}

std::optional<QList<qint32>> presetWanted(const TaskSpec &spec)
{
    const QVariant v = spec.options.value(QStringLiteral("wantedFiles"));
    if (!v.isValid())
        return std::nullopt;
    QList<qint32> out;
    for (const QVariant &i : v.toList())
        out.append(i.toInt());
    return out;
}

bool autoSelects(const TaskSpec &spec)
{
    return spec.options.value(QStringLiteral("autoSelect"), true).toBool();
}

void placeItem(TaskSpec &spec, const ResolvedItem &item)
{
    if (!spec.fileName.isEmpty())
        return;
    QStringList parts = itemPathParts(item.title);
    if (parts.isEmpty())
        return;
    const QString name = parts.takeLast();
    if (!parts.isEmpty())
        spec.saveDir = QDir(spec.saveDir).filePath(parts.join(QLatin1Char('/')));
    // A title without an extension is a label ("ep1"); the engine's own name is better then
    if (!QFileInfo(name).suffix().isEmpty())
        spec.fileName = name;
}

QList<ItemPlan> planItems(const TaskSpec &task, const QList<ResolvedItem> &items)
{
    QList<ItemPlan> out;
    QSet<QString> taken;   // lower-cased full paths
    const QDir root(task.saveDir);
    for (const auto &item : items) {
        ItemPlan plan;
        plan.spec = itemSpec(task, item);
        plan.size = item.size;
        if (plan.spec.fileName.isEmpty()) {   // no extension: several engines would name these alike
            const QStringList fromUrl = itemPathParts(QUrl(item.url).fileName());
            const QStringList fromTitle = itemPathParts(item.title);
            if (!fromUrl.isEmpty() && !QFileInfo(fromUrl.last()).suffix().isEmpty())
                plan.spec.fileName = fromUrl.last();
            else if (!fromTitle.isEmpty())
                plan.spec.fileName = fromTitle.last();
            else if (!fromUrl.isEmpty())
                plan.spec.fileName = fromUrl.last();
            else
                plan.spec.fileName = QStringLiteral("file");
        }
        const QDir dir(plan.spec.saveDir);
        QString name = plan.spec.fileName;
        for (int n = 2; taken.contains(dir.filePath(name).toLower()); ++n)
            name = withNumber(plan.spec.fileName, n);
        taken.insert(dir.filePath(name).toLower());
        plan.spec.fileName = name;
        plan.path = root.relativeFilePath(dir.filePath(name));
        out.append(plan);
    }
    return out;
}

} // namespace hxidm::core
