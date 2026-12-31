#include "commands.h"

#include <QJsonArray>
#include <QJsonObject>

namespace hxidm::cli {

namespace {
int report(const api::ClientReply &r, QTextStream &out, QTextStream &err, bool json, const QString &okText)
{
    if (!r.ok()) {
        err << "error: " << r.message() << Qt::endl;
        return r.status == 401 ? 3 : 1;
    }
    if (json)
        out << r.body << Qt::endl;
    else
        out << okText << Qt::endl;
    return 0;
}
} // namespace

QString humanBytes(double bytes)
{
    if (bytes < 0)
        return QStringLiteral("?");
    static const char *units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    int i = 0;
    while (bytes >= 1024 && i < 4) {
        bytes /= 1024;
        ++i;
    }
    return QStringLiteral("%1 %2").arg(bytes, 0, 'f', i == 0 ? 0 : 1).arg(QLatin1String(units[i]));
}

int ping(const api::ApiClient &c, QTextStream &out, QTextStream &err, bool json)
{
    const auto r = c.get(QStringLiteral("/api/v1/info"));
    const auto info = r.json().object();
    return report(r, out, err, json,
                  QStringLiteral("ok: %1 %2 at %3")
                      .arg(info.value("name").toString(), info.value("version").toString(), c.baseUrl().toString()));
}

int add(const api::ApiClient &c, const QStringList &urls, const AddOptions &opt, QTextStream &out,
        QTextStream &err, bool json)
{
    QJsonObject body{{"urls", QJsonArray::fromStringList(urls)}};
    if (!opt.out.isEmpty())
        body.insert("fileName", opt.out);
    if (!opt.dir.isEmpty())
        body.insert("saveDir", opt.dir);
    if (!opt.queue.isEmpty())
        body.insert("queue", opt.queue);
    const auto r = c.post(QStringLiteral("/api/v1/tasks"), body);
    QStringList ids;
    for (const auto &t : r.json().object().value("tasks").toArray())
        ids.append(t.toObject().value("id").toString());
    return report(r, out, err, json, QStringLiteral("added: %1").arg(ids.join(u' ')));
}

int list(const api::ApiClient &c, QTextStream &out, QTextStream &err, bool json)
{
    const auto r = c.get(QStringLiteral("/api/v1/tasks"));
    if (!r.ok() || json)
        return report(r, out, err, json, {});
    const auto tasks = r.json().array();
    if (tasks.isEmpty()) {
        out << "no tasks" << Qt::endl;
        return 0;
    }
    out << QStringLiteral("%1  %2  %3  %4  %5").arg("ID", -6).arg("STATE", -11).arg("PROGRESS", 8).arg("SPEED", 12).arg("NAME")
        << Qt::endl;
    for (const auto &v : tasks) {
        const auto t = v.toObject();
        const QString name = t.value("name").toString().isEmpty() ? t.value("url").toString() : t.value("name").toString();
        out << QStringLiteral("%1  %2  %3%  %4  %5")
                   .arg(t.value("id").toString(), -6)
                   .arg(t.value("state").toString(), -11)
                   .arg(t.value("progress").toDouble() * 100, 7, 'f', 1)
                   .arg(humanBytes(t.value("downloadSpeed").toDouble()) + QStringLiteral("/s"), 12)
                   .arg(name)
            << Qt::endl;
    }
    return 0;
}

int act(const api::ApiClient &c, const QString &action, const QString &id, bool deleteFiles, QTextStream &out,
        QTextStream &err, bool json)
{
    const QString base = QStringLiteral("/api/v1/tasks/") + QString::fromUtf8(QUrl::toPercentEncoding(id));
    api::ClientReply r;
    if (action == QLatin1String("remove"))
        r = c.del(base + (deleteFiles ? QStringLiteral("?deleteFiles=true") : QString()));
    else
        r = c.put(base + (action == QLatin1String("pause") ? QStringLiteral("/pause") : QStringLiteral("/continue")));
    const QString past = action == QLatin1String("pause") ? QStringLiteral("paused")
                         : action == QLatin1String("resume") ? QStringLiteral("resumed")
                                                             : QStringLiteral("removed");
    return report(r, out, err, json, QStringLiteral("%1: %2").arg(past, id));
}

} // namespace hxidm::cli
