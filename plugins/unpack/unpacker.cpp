#include "unpacker.h"

#include "archivesniff.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace hxidm::unpack {

namespace {
QString expandHome(const QString &p)
{
    return p.startsWith(QLatin1String("~/")) ? QDir::homePath() + p.mid(1) : p;
}

bool runnable(const QString &p)
{
    const QFileInfo fi(p);
    return fi.isFile() && fi.isExecutable();
}

QString uniquePath(const QString &path)
{
    if (!QFileInfo::exists(path))
        return path;
    for (int n = 2;; ++n) {
        const QString candidate = QStringLiteral("%1 (%2)").arg(path).arg(n);
        if (!QFileInfo::exists(candidate))
            return candidate;
    }
}

QString safeName(QString name)
{
    static const QRegularExpression bad(QStringLiteral(R"([/\\<>:"|?*\x00-\x1f])"));
    name = name.replace(bad, QStringLiteral("_")).trimmed();
    while (name.endsWith(u'.') || name.endsWith(u' '))
        name.chop(1);
    return name.left(120);
}

QString lastLine(const QString &text)
{
    const QStringList lines = text.split(u'\n', Qt::SkipEmptyParts);
    for (auto it = lines.crbegin(); it != lines.crend(); ++it) {
        const QString l = it->trimmed();
        if (l.contains(QLatin1String("ERROR")) || l.contains(QStringLiteral("失败")) || l.contains(QLatin1String("rror")))
            return l.left(200);
    }
    return lines.isEmpty() ? QString() : lines.last().trimmed().left(200);
}

// Other files of a folder, apart from .txt notes and the archive's own volumes
bool aloneInFolder(const QString &archive)
{
    const QStringList set = volumeSet(archive);
    const QFileInfo fi(archive);
    const QFileInfoList entries = fi.dir().entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo &e : entries) {
        if (set.contains(e.absoluteFilePath()) || set.contains(e.filePath()))
            continue;
        if (e.isFile() && e.suffix().compare(QLatin1String("txt"), Qt::CaseInsensitive) == 0)
            continue;
        return false;
    }
    return true;
}

void appendUnique(QStringList &to, const QStringList &from)
{
    for (const QString &s : from)
        if (!s.isEmpty() && !to.contains(s))
            to << s;
}
} // namespace

QString resolveErabu(const QString &configured)
{
    const QString path = expandHome(configured.trimmed());
    if (!path.isEmpty())
        return runnable(path) ? path : QString();
    const QString appImage = QDir::homePath() + QStringLiteral("/Apps/HX-Erabu.AppImage");
    return runnable(appImage) ? appImage : QStandardPaths::findExecutable(QStringLiteral("hx-erabu"));
}

QString outcomeWord(Outcome o)
{
    switch (o) {
    case Outcome::Extracted: return QStringLiteral("已解压");
    case Outcome::NeedPassword: return QStringLiteral("需要密码");
    case Outcome::WrongPassword: return QStringLiteral("密码错误");
    case Outcome::MissingVolumes: return QStringLiteral("等待分卷");
    case Outcome::NotArchive: return QStringLiteral("跳过");
    case Outcome::Failed: return QStringLiteral("解压失败");
    }
    return {};
}

Unpacker::Unpacker(Request request, QObject *parent) : QObject(parent), m_req(std::move(request)) {}

Unpacker::~Unpacker()
{
    if (m_proc) {
        m_proc->disconnect(this);
        m_proc->kill();
        m_proc->waitForFinished(3000);
    }
    if (!m_staging.isEmpty())
        QDir(m_staging).removeRecursively();
}

void Unpacker::start()
{
    queueTopLevel();
    next();
}

void Unpacker::queueTopLevel()
{
    QList<Item> items;
    for (const QString &file : std::as_const(m_req.files)) {
        const QFileInfo fi(file);
        if (!fi.isFile() || fi.fileName().endsWith(QLatin1String(".hxidm")))
            continue;
        const VolumeName v = volumeName(fi.fileName());
        if (v.index >= 0 && !v.first)
            continue;
        const QString path = fi.absoluteFilePath();
        if (m_seen.contains(path) || !sniffArchive(path).isArchive())
            continue;
        m_seen.insert(path);
        Item item;
        item.path = path;
        item.parent = fi.absolutePath();
        item.name = archiveStem(path);
        item.passwords = m_req.passwords;
        appendUnique(item.passwords, passwordHints(item.parent));
        items << item;
    }
    // One archive set for a titled group: its folder takes the title, unless it already sits in a folder of that name
    const QString title = safeName(m_req.groupName);
    if (items.size() == 1 && !title.isEmpty() && QFileInfo(items.first().parent).fileName() != title)
        items.first().name = title;
    m_queue = items;
}

void Unpacker::next()
{
    if (m_queue.isEmpty()) {
        emit finished();
        deleteLater();
        return;
    }
    m_item = m_queue.takeFirst();
    if (m_item.depth == 0 && volumeSetIncomplete(m_item.path))
        return done(Outcome::MissingVolumes);
    m_attempt = 0;
    if (m_req.erabu.isEmpty())
        return done(Outcome::Failed, QStringLiteral("没找到 HX-Erabu (插件设置里填路径, 默认 ~/Apps/HX-Erabu.AppImage 或 PATH 上的 hx-erabu)"));
    emit note(QStringLiteral("解压中：%1").arg(QFileInfo(m_item.path).fileName()));
    m_staging = QDir(m_item.parent).filePath(QStringLiteral(".hxidm-unpack-") + QUuid::createUuid().toString(QUuid::Id128).left(12));
    attempt();
}

void Unpacker::attempt()
{
    QDir(m_staging).removeRecursively();
    if (!QDir().mkpath(m_staging))
        return done(Outcome::Failed, QStringLiteral("建不了临时目录 %1").arg(m_staging));
    const QString password = m_item.passwords.value(m_attempt);
    QStringList args{QStringLiteral("extract"), m_item.path, QStringLiteral("-o"), m_staging};
    if (!password.isEmpty())
        args << QStringLiteral("--password-file") << QStringLiteral("-");   // the password goes to stdin, not argv
    m_proc = new QProcess(this);
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_UNIX
    // No controlling terminal: Erabu asks for a password only on a tty, so it answers 4 (需要密码) instead of waiting
    m_proc->setChildProcessModifier([] { ::setsid(); });
#endif
    connect(m_proc, &QProcess::started, m_proc, [p = m_proc, password] {
        if (!password.isEmpty())
            p->write(password.toUtf8() + '\n');
        p->closeWriteChannel();
    });
    connect(m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        QProcess *p = std::exchange(m_proc, nullptr);
        p->deleteLater();
        finishAttempt(code, status != QProcess::NormalExit, QString::fromUtf8(p->readAll()));
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || !m_proc)
            return;
        QProcess *p = std::exchange(m_proc, nullptr);
        p->deleteLater();
        finishAttempt(-1, true, p->errorString());
    });
    m_proc->start(m_req.erabu, args);
}

void Unpacker::finishAttempt(int code, bool crashed, const QString &output)
{
    // hx-erabu extract exits with archive::Status (ExtractCli.cpp); 1 = usage; anything else = it did not run
    switch (crashed ? -1 : code) {
    case 0: return succeeded();
    case 2: return done(Outcome::NotArchive);
    case 3: return done(Outcome::MissingVolumes);
    case 4:
    case 5:
        if (m_attempt + 1 < m_item.passwords.size()) {
            ++m_attempt;
            return attempt();
        }
        return done(m_item.passwords.isEmpty() ? Outcome::NeedPassword : Outcome::WrongPassword);
    case 6: return done(Outcome::Failed, QStringLiteral("压缩包损坏 (校验错误)"));
    case 7: return done(Outcome::Failed, QStringLiteral("不支持的格式"));
    case 8: return done(Outcome::Failed, QStringLiteral("包里有会写到目录外的路径, 已拒绝"));
    case 9: return done(Outcome::Failed, QStringLiteral("磁盘空间不足"));
    case 10: return done(Outcome::Failed, QStringLiteral("超过解压安全上限 (压缩炸弹保护), 用 HX-Erabu 手动解压"));
    case 11: return done(Outcome::Failed, QStringLiteral("已取消"));
    case 12: return done(Outcome::Failed, QStringLiteral("读写出错: %1").arg(lastLine(output)));
    default:
        return done(Outcome::Failed, QStringLiteral("HX-Erabu 无法运行 (%1): %2").arg(m_req.erabu, lastLine(output)));
    }
}

void Unpacker::succeeded()
{
    // a nested archive goes first, so content named like it can take its place
    const QStringList set = volumeSet(m_item.path);
    if (m_item.depth > 0)
        for (const QString &v : set)
            QFile::remove(v);
    const QStringList produced = place();
    const QString output = m_item.mergeIntoParent ? m_item.parent : produced.value(0, m_item.parent);
    if (m_item.depth == 0 && m_req.deleteArchives)
        for (const QString &v : set)
            QFile::remove(v);
    const QString usedPassword = m_item.passwords.value(m_attempt);
    if (m_item.depth < m_req.maxDepth)
        queueNested(produced, usedPassword);
    m_results << ArchiveResult{m_item.path, Outcome::Extracted, output, {}, m_item.depth};
    emit note(QStringLiteral("已解压：%1 → %2").arg(QFileInfo(m_item.path).fileName(), output));
    m_staging.clear();
    next();
}

QStringList Unpacker::place()
{
    QStringList produced;
    const QFileInfoList entries = QDir(m_staging).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    if (m_item.mergeIntoParent) {
        for (const QFileInfo &e : entries) {
            const QString target = uniquePath(QDir(m_item.parent).filePath(e.fileName()));
            if (QFile::rename(e.absoluteFilePath(), target))
                produced << target;
        }
        QDir(m_staging).removeRecursively();
        return produced;
    }
    const QString target = uniquePath(QDir(m_item.parent).filePath(m_item.name));
    if (entries.size() == 1 && entries.first().isDir()) {   // one folder inside: it becomes the output, no name/name/
        if (QFile::rename(entries.first().absoluteFilePath(), target)) {
            QDir(m_staging).removeRecursively();
            return {target};
        }
    }
    if (QFile::rename(m_staging, target))
        return {target};
    return {m_staging};   // rename refused (should not happen on one filesystem): leave it where it is
}

void Unpacker::queueNested(const QStringList &produced, const QString &usedPassword)
{
    QStringList files;
    for (const QString &p : produced) {
        if (QFileInfo(p).isFile()) {
            files << p;
            continue;
        }
        QDirIterator it(p, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext())
            files << it.next();
    }
    QList<Item> nested;
    for (QString f : std::as_const(files)) {
        f = stripScannerSuffix(f);
        const QFileInfo fi(f);
        const VolumeName v = volumeName(fi.fileName());
        if ((v.index >= 0 && !v.first) || m_seen.contains(fi.absoluteFilePath()) || !sniffArchive(f).isArchive())
            continue;
        m_seen.insert(fi.absoluteFilePath());
        Item item;
        item.path = fi.absoluteFilePath();
        item.depth = m_item.depth + 1;
        item.parent = fi.absolutePath();
        item.name = archiveStem(f);
        item.mergeIntoParent = aloneInFolder(f);
        item.passwords = passwordHints(item.parent);
        appendUnique(item.passwords, {usedPassword});
        appendUnique(item.passwords, m_item.passwords);
        nested << item;
    }
    m_queue = nested + m_queue;   // depth first: an output is whole before the next download's archive starts
}

void Unpacker::done(Outcome outcome, const QString &message)
{
    if (!m_staging.isEmpty())
        QDir(m_staging).removeRecursively();
    m_staging.clear();
    m_results << ArchiveResult{m_item.path, outcome, {}, message, m_item.depth};
    const QString name = QFileInfo(m_item.path).fileName();
    switch (outcome) {
    case Outcome::NeedPassword:
        emit note(QStringLiteral("需要密码：%1 (任务的解压密码或插件设置里的默认密码)").arg(name));
        break;
    case Outcome::WrongPassword:
        emit note(QStringLiteral("密码错误：%1 (试过 %2 个密码)").arg(name).arg(m_item.passwords.size()));
        break;
    case Outcome::MissingVolumes:
        emit note(QStringLiteral("等待分卷：%1").arg(name));
        break;
    case Outcome::NotArchive:
        if (m_item.depth == 0)
            emit note(QStringLiteral("跳过：%1 (不是能解开的压缩包)").arg(name));
        break;
    case Outcome::Failed:
        emit note(QStringLiteral("解压失败：%1：%2").arg(name, message));
        break;
    case Outcome::Extracted:
        break;
    }
    next();
}

} // namespace hxidm::unpack
