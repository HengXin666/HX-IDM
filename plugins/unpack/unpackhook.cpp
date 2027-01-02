#include "unpackhook.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QRegularExpression>

namespace hxidm::unpack {

Settings Settings::fromJson(const QJsonObject &o)
{
    Settings s;
    s.erabuPath = o.value(QLatin1String("erabuPath")).toString();
    static const QRegularExpression ws(QStringLiteral("\\s+"));
    s.passwords = o.value(QLatin1String("passwords")).toString().split(ws, Qt::SkipEmptyParts);
    s.deleteArchives = o.value(QLatin1String("deleteArchives")).toBool(false);
    return s;
}

QStringList taskFiles(const TaskSnapshot &t)
{
    const QDir dir(t.spec.saveDir);
    QStringList out;
    for (const FileEntry &f : t.files)
        if (f.wanted && !f.path.isEmpty())
            out << QFileInfo(dir.filePath(f.path)).absoluteFilePath();
    if (out.isEmpty()) {
        const QString name = t.spec.fileName.isEmpty() ? t.displayName : t.spec.fileName;
        if (!name.isEmpty())
            out << QFileInfo(dir.filePath(name)).absoluteFilePath();
    }
    return out;
}

QStringList taskPasswords(const TaskSpec &spec)
{
    const QVariant v = spec.options.value(QStringLiteral("unpack.password"));
    const QStringList raw = v.typeId() == QMetaType::QStringList ? v.toStringList() : v.toString().split(u'\n');
    QStringList out;
    for (const QString &p : raw)
        if (!p.trimmed().isEmpty() && !out.contains(p.trimmed()))
            out << p.trimmed();
    return out;
}

QString taskGroup(const TaskSpec &spec)
{
    return spec.options.value(QStringLiteral("group.name")).toString().trimmed();
}

void UnpackHook::setSettings(const Settings &s)
{
    QMutexLocker lock(&m_mutex);
    m_settings = s;
}

void UnpackHook::onEvent(const TaskEvent &event)
{
    const quint64 id = event.task.id.value;
    const QString group = taskGroup(event.task.spec);
    switch (event.kind) {
    case TaskEvent::Kind::Added:
        if (!group.isEmpty())
            m_groups[group].pending.insert(id);
        return;
    case TaskEvent::Kind::Started:
        // a page task learns its group only from its resolve, after Added: it joins the group when it starts
        if (!group.isEmpty()) {
            Group &g = m_groups[group];
            if (!g.ids.contains(id))
                g.pending.insert(id);
        }
        return;
    case TaskEvent::Kind::Removed:
        if (auto it = m_groups.find(group); it != m_groups.end()) {
            it->pending.remove(id);
            if (it->pending.isEmpty()) {
                if (!it->files.isEmpty())
                    enqueue({it->ids, it->files, group, it->passwords});
                m_groups.erase(it);
            }
        }
        return;
    case TaskEvent::Kind::Completed:
        break;
    default:
        return;
    }
    const QStringList files = taskFiles(event.task);
    retryWaiting(files);
    if (group.isEmpty())
        return enqueue({{id}, files, {}, taskPasswords(event.task.spec)});
    Group &g = m_groups[group];
    g.pending.remove(id);
    if (!g.ids.contains(id))
        g.ids << id;
    for (const QString &f : files)
        if (!g.files.contains(f))
            g.files << f;
    for (const QString &p : taskPasswords(event.task.spec))
        if (!g.passwords.contains(p))
            g.passwords << p;
    if (!g.pending.isEmpty()) {
        emit taskNote(id, QStringLiteral("等待同组 %1 个任务下载完再解压").arg(g.pending.size()));
        return;
    }
    Job job{g.ids, g.files, group, g.passwords};
    m_groups.remove(group);
    enqueue(job);
}

void UnpackHook::retryWaiting(const QStringList &files)
{
    QSet<QString> dirs;
    for (const QString &f : files)
        dirs.insert(QFileInfo(f).absolutePath());
    for (auto it = m_waiting.begin(); it != m_waiting.end();) {
        const bool near = std::any_of(it->files.cbegin(), it->files.cend(),
                                      [&](const QString &f) { return dirs.contains(QFileInfo(f).absolutePath()); });
        if (near) {
            m_jobs << *it;
            it = m_waiting.erase(it);
        } else {
            ++it;
        }
    }
    if (!m_running && !m_jobs.isEmpty())
        runNext();
}

void UnpackHook::enqueue(Job job)
{
    m_jobs << std::move(job);
    if (!m_running)
        runNext();
}

void UnpackHook::runNext()
{
    if (m_jobs.isEmpty()) {
        m_running = false;
        emit idle();
        return;
    }
    m_running = true;
    const Job job = m_jobs.takeFirst();
    Settings s;
    {
        QMutexLocker lock(&m_mutex);
        s = m_settings;
    }
    Unpacker::Request r;
    r.files = job.files;
    r.groupName = job.group;
    r.passwords = job.passwords;
    for (const QString &p : std::as_const(s.passwords))
        if (!r.passwords.contains(p))
            r.passwords << p;
    r.erabu = resolveErabu(s.erabuPath);
    r.deleteArchives = s.deleteArchives;
    auto *u = new Unpacker(r, this);
    connect(u, &Unpacker::note, this, [this, ids = job.ids](const QString &line) {
        for (quint64 id : ids)
            emit taskNote(id, line);
    });
    connect(u, &Unpacker::finished, this, [this, u, job] {
        QStringList waiting;
        for (const ArchiveResult &a : u->results())
            if (a.outcome == Outcome::MissingVolumes && a.depth == 0)
                waiting << a.archive;
        if (!waiting.isEmpty())
            m_waiting << Job{job.ids, waiting, job.group, job.passwords};
        QMetaObject::invokeMethod(this, &UnpackHook::runNext, Qt::QueuedConnection);
    });
    u->start();
}

} // namespace hxidm::unpack
