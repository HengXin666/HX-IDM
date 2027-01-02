#include "ledger.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

namespace hxidm::quark {

namespace {
QString statusKey(FileStatus s)
{
    switch (s) {
    case FileStatus::Pending: return QStringLiteral("pending");
    case FileStatus::Done: return QStringLiteral("done");
    case FileStatus::Failed: return QStringLiteral("failed");
    }
    return {};
}

FileStatus statusFrom(const QString &s)
{
    if (s == QLatin1String("done"))
        return FileStatus::Done;
    return s == QLatin1String("failed") ? FileStatus::Failed : FileStatus::Pending;
}

QString str(const QJsonObject &o, const char *key) { return o.value(QLatin1String(key)).toString(); }
} // namespace

QString Ledger::pathFor(const QString &dir, quint64 taskId, const QString &source)
{
    const QByteArray hash = QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha1).toHex().left(12);
    return QDir(dir).filePath(QStringLiteral("%1-%2.json").arg(taskId).arg(QString::fromLatin1(hash)));
}

Ledger Ledger::load(const QString &path)
{
    Ledger l;
    l.path = path;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return l;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    l.source = str(o, "source");
    l.passcode = str(o, "passcode");
    l.title = str(o, "title");
    l.folder = str(o, "folder");
    l.saved = o.value(QLatin1String("saved")).toBool();
    const QString mode = str(o, "mode");
    l.mode = mode == QLatin1String("direct") ? Mode::Direct : mode == QLatin1String("save") ? Mode::Save : Mode::Unset;
    for (const auto &v : o.value(QLatin1String("directDone")).toArray())
        l.directDone << v.toString();
    for (const auto &v : o.value(QLatin1String("saveTops")).toArray())
        l.saveTops << v.toString();
    l.lastError = kindFromKey(str(o, "lastError"));
    l.lastMessage = str(o, "lastMessage");
    for (const auto &v : o.value(QLatin1String("roots")).toArray()) {
        const QJsonObject r = v.toObject();
        l.roots.append({str(r, "fid"), str(r, "name"), r.value(QLatin1String("dir")).toBool(),
                        r.value(QLatin1String("expanded")).toBool(), r.value(QLatin1String("deleted")).toBool()});
    }
    for (const auto &v : o.value(QLatin1String("files")).toArray()) {
        const QJsonObject r = v.toObject();
        l.files.append({str(r, "fid"), str(r, "root"), str(r, "path"), r.value(QLatin1String("size")).toVariant().toLongLong(),
                        statusFrom(str(r, "status")), str(r, "error"), str(r, "token")});
    }
    return l;
}

bool Ledger::store() const
{
    if (path.isEmpty())
        return false;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonArray roots, files;
    for (const auto &r : this->roots)
        roots.append(QJsonObject{{QStringLiteral("fid"), r.fid}, {QStringLiteral("name"), r.name}, {QStringLiteral("dir"), r.dir},
                                 {QStringLiteral("expanded"), r.expanded}, {QStringLiteral("deleted"), r.deleted}});
    for (const auto &f : this->files) {
        QJsonObject o{{QStringLiteral("fid"), f.fid}, {QStringLiteral("root"), f.rootFid},
                      {QStringLiteral("path"), f.relPath}, {QStringLiteral("size"), double(f.size)},
                      {QStringLiteral("status"), statusKey(f.status)}, {QStringLiteral("error"), f.error}};
        if (!f.token.isEmpty())
            o.insert(QStringLiteral("token"), f.token);
        files.append(o);
    }
    const char *modeKey = mode == Mode::Direct ? "direct" : mode == Mode::Save ? "save" : "";
    const QJsonObject o{{QStringLiteral("source"), source}, {QStringLiteral("passcode"), passcode},
                        {QStringLiteral("title"), title}, {QStringLiteral("folder"), folder}, {QStringLiteral("saved"), saved},
                        {QStringLiteral("lastError"), kindKey(lastError)}, {QStringLiteral("lastMessage"), lastMessage},
                        {QStringLiteral("mode"), QLatin1String(modeKey)},
                        {QStringLiteral("directDone"), QJsonArray::fromStringList(directDone)},
                        {QStringLiteral("saveTops"), QJsonArray::fromStringList(saveTops)},
                        {QStringLiteral("roots"), roots}, {QStringLiteral("files"), files}};
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly))
        return false;
    out.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    if (!out.commit())
        return false;
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

QStringList Ledger::leftoverFids() const
{
    QStringList out;
    for (const auto &r : roots)
        if (!r.deleted)
            out << r.fid;
    return out;
}

bool Ledger::rootComplete(const QString &rootFid) const
{
    for (const auto &r : roots)
        if (r.fid == rootFid && !r.expanded)
            return false;
    for (const auto &f : files)
        if (f.rootFid == rootFid && f.status != FileStatus::Done)
            return false;
    return true;
}

qint64 Ledger::totalSize() const
{
    qint64 n = 0;
    for (const auto &f : files)
        n += f.size;
    return n;
}

qint64 Ledger::doneSize() const
{
    qint64 n = 0;
    for (const auto &f : files)
        if (f.status == FileStatus::Done)
            n += f.size;
    return n;
}

} // namespace hxidm::quark
