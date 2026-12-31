#include "cards.h"

#include <QDir>
#include <cmath>
#include <algorithm>

namespace hxidm::island {

namespace {

QString nameOf(const TaskSnapshot &t)
{
    if (!t.displayName.isEmpty())
        return t.displayName;
    return t.spec.fileName.isEmpty() ? t.spec.source : t.spec.fileName;
}

QJsonObject action(const char *id, const QString &label, const char *icon, const char *style)
{
    return {{QStringLiteral("id"), QLatin1String(id)},
            {QStringLiteral("label"), label},
            {QStringLiteral("icon"), QLatin1String(icon)},
            {QStringLiteral("style"), QLatin1String(style)}};
}

// "主任务" or "主任务 + 另外 N 个"
QString headline(const QList<TaskSnapshot> &group)
{
    const QString top = nameOf(group.first());
    return group.size() == 1 ? top : QStringLiteral("%1 + 另外 %2 个").arg(top).arg(group.size() - 1);
}

QJsonObject baseCard(const char *id, const char *kind, const char *icon, int urgency)
{
    return {{QStringLiteral("id"), QLatin1String(id)},
            {QStringLiteral("kind"), QLatin1String(kind)},
            {QStringLiteral("icon"), QLatin1String(icon)},
            {QStringLiteral("urgency"), urgency},
            {QStringLiteral("progress"), -1},
            {QStringLiteral("openApp"), QStringLiteral("hxidm --show")}};
}

QJsonObject activeCard(QList<TaskSnapshot> active, qint64 upAll)
{
    std::stable_sort(active.begin(), active.end(), [](const TaskSnapshot &a, const TaskSnapshot &b) {
        return a.progress.downSpeed > b.progress.downSpeed;
    });
    qint64 down = 0, done = 0, total = 0;
    for (const TaskSnapshot &t : active) {
        down += t.progress.downSpeed;
        if (t.progress.total > 0) {
            done += std::min(t.progress.done, t.progress.total);
            total += t.progress.total;
        }
    }
    QJsonObject c = baseCard(kCardActive, "progress", "download", 1);
    c[QStringLiteral("title")] = QStringLiteral("HX-IDM 下载中 %1 个").arg(active.size());
    c[QStringLiteral("subtitle")] = headline(active);
    c[QStringLiteral("value")] = QStringLiteral("↓ %1  ↑ %2").arg(formatSpeed(down), formatSpeed(upAll));
    // Two decimals: finer steps would change the card on every tick without a visible difference.
    c[QStringLiteral("progress")] = total > 0 ? std::round(double(done) / double(total) * 100.0) / 100.0 : -1.0;
    c[QStringLiteral("active")] = true;
    c[QStringLiteral("actions")] = QJsonArray{action("pause_all", QStringLiteral("全部暂停"), "pause", "primary"),
                                              action("open", QStringLiteral("打开"), "app-window", "plain")};
    return c;
}

QJsonObject failedCard(const QList<TaskSnapshot> &failed)
{
    QJsonObject c = baseCard(kCardFailed, "reminder", "circle-alert", 2);
    c[QStringLiteral("title")] = failed.size() == 1 ? QStringLiteral("下载失败")
                                                    : QStringLiteral("下载失败 %1 个").arg(failed.size());
    const QString why = failed.first().error.message;
    c[QStringLiteral("subtitle")] = why.isEmpty() ? headline(failed) : QStringLiteral("%1: %2").arg(headline(failed), why);
    c[QStringLiteral("actions")] = QJsonArray{action("retry", QStringLiteral("重试"), "rotate-ccw", "primary"),
                                              action("open", QStringLiteral("打开"), "app-window", "plain")};
    return c;
}

QJsonObject selectCard(const QList<TaskSnapshot> &selecting)
{
    QJsonObject c = baseCard(kCardSelect, "approval", "magnet", 2);
    c[QStringLiteral("title")] = QStringLiteral("选择要下载的文件");
    c[QStringLiteral("subtitle")] = headline(selecting);
    c[QStringLiteral("actions")] = QJsonArray{action("open", QStringLiteral("打开"), "app-window", "primary")};
    return c;
}

} // namespace

bool isTransferring(TaskState s)
{
    return s == TaskState::Downloading || s == TaskState::Resolving || s == TaskState::Verifying;
}

QString formatSpeed(qint64 b)
{
    static const char *units[] = {"B/s", "KB/s", "MB/s", "GB/s"};
    double v = double(std::max<qint64>(b, 0));
    int u = 0;
    while (v >= 1024.0 && u < 3) {
        v /= 1024.0;
        ++u;
    }
    return u == 0 ? QStringLiteral("%1 B/s").arg(qint64(v))
                  : QStringLiteral("%1 %2").arg(v, 0, 'f', 1).arg(QLatin1String(units[u]));
}

QJsonArray buildCards(const QList<TaskSnapshot> &tasks)
{
    QList<TaskSnapshot> active, failed, selecting;
    qint64 up = 0;
    for (const TaskSnapshot &t : tasks) {
        if (isTransferring(t.state) || t.state == TaskState::Seeding)
            up += t.progress.upSpeed;
        if (isTransferring(t.state))
            active.append(t);
        else if (t.state == TaskState::Failed)
            failed.append(t);
        else if (t.state == TaskState::Selecting)
            selecting.append(t);
    }
    QJsonArray out;
    if (!selecting.isEmpty())
        out.append(selectCard(selecting));
    if (!failed.isEmpty())
        out.append(failedCard(failed));
    if (!active.isEmpty())
        out.append(activeCard(active, up));
    return out;
}

QString outputPath(const TaskSnapshot &t)
{
    const QDir dir(t.spec.saveDir);
    if (t.files.size() == 1)
        return dir.filePath(t.files.first().path);
    const QString name = t.spec.fileName.isEmpty() ? t.displayName : t.spec.fileName;
    return name.isEmpty() ? dir.absolutePath() : dir.filePath(name);
}

QJsonObject completionCard(const TaskSnapshot &t, int ttlMs)
{
    return {{QStringLiteral("kind"), QStringLiteral("reminder")},
            {QStringLiteral("title"), QStringLiteral("下载完成")},
            {QStringLiteral("subtitle"), nameOf(t)},
            {QStringLiteral("icon"), QStringLiteral("circle-check")},
            {QStringLiteral("urgency"), 1},
            {QStringLiteral("ttlMs"), ttlMs},
            {QStringLiteral("openApp"), QStringLiteral("hxidm --show")},
            {QStringLiteral("actions"),
             QJsonArray{action("open_folder", QStringLiteral("打开文件夹"), "folder-open", "plain"),
                        action("open_file", QStringLiteral("打开"), "file", "primary")}}};
}

} // namespace hxidm::island
