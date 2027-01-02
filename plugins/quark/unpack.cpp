#include "unpack.h"

#include <archivesniff.h>

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

namespace hxidm::quark {

namespace {
// The bundled script also takes MP4 carriers whose payload the byte sniffer cannot see (a 7z in a stored zip entry)
bool looksLikeArchive(const QString &path)
{
    if (unpack::sniffArchive(path).isArchive())
        return true;
    QFile f(path);
    return f.open(QIODevice::ReadOnly) && f.read(8).mid(4, 4) == "ftyp";
}

bool laterVolume(const QString &path)
{
    const unpack::VolumeName v = unpack::volumeName(QFileInfo(path).fileName());
    return v.index >= 0 && !v.first;
}

QString outDirFor(const QString &path)
{
    return QFileInfo(path).dir().filePath(unpack::archiveStem(path) + QStringLiteral("_out"));
}

// One archive after another; each may add nested candidates found in its output.
class Unpacker : public QObject {
public:
    Unpacker(UnpackRequest req, std::function<void(UnpackOutcome)> done, QObject *parent)
        : QObject(parent), m_req(std::move(req)), m_done(std::move(done)) {}

    void begin()
    {
        m_out.folder = m_req.folder;
        const QString name = safePart(m_req.newName.trimmed());
        if (!m_req.newName.trimmed().isEmpty() && name != QFileInfo(m_req.folder).fileName()) {
            const QString target = QFileInfo(m_req.folder).dir().filePath(name);
            if (QFileInfo::exists(target))
                return finish(false, QStringLiteral("改名失败: %1 已存在").arg(target));
            if (!QDir().rename(m_req.folder, target))
                return finish(false, QStringLiteral("改名失败: 无法把 %1 改成 %2").arg(m_req.folder, target));
            m_out.folder = target;
        }
        if (m_req.script.isEmpty())
            return finish(false, QStringLiteral("找不到 quark-unpack.py (插件设置里的路径, 或插件自带的那份)"));
        for (const QString &rel : std::as_const(m_req.relFiles)) {
            const QString path = QDir(m_out.folder).filePath(rel);
            if (!laterVolume(rel) && looksLikeArchive(path))
                m_queue.append({path, m_req.password, 0});
        }
        if (m_queue.isEmpty())
            return finish(false, QStringLiteral("没有可解压的文件"));
        next();
    }

private:
    struct Item { QString path; QString password; int depth; };

    void next()
    {
        if (m_queue.isEmpty()) {
            if (!m_errors.isEmpty())
                return finish(false, QStringLiteral("解压失败: %1").arg(m_errors.join(QStringLiteral("; "))));
            if (m_out.outputs.isEmpty())
                return finish(false, QStringLiteral("没有可解压的文件"));
            return finish(true, QStringLiteral("解压完成: %1 个输出目录").arg(m_out.outputs.size()));
        }
        const Item item = m_queue.takeFirst();
        const QString out = outDirFor(item.path);
        auto *proc = new QProcess(this);
        proc->setProcessChannelMode(QProcess::MergedChannels);
        QStringList args{item.path, out};
        if (!item.password.isEmpty())
            args << QStringLiteral("--password") << item.password;
        QString program = m_req.script;
        if (m_req.script.endsWith(QLatin1String(".py"))) {
            program = QStandardPaths::findExecutable(QStringLiteral("python3"));
            args.prepend(m_req.script);
        }
        connect(proc, &QProcess::finished, this, [this, proc, item, out](int code, QProcess::ExitStatus status) {
            proc->deleteLater();
            const QString text = QString::fromUtf8(proc->readAll());
            const QString name = QFileInfo(item.path).fileName();
            if (status == QProcess::NormalExit && code == 0 && QFileInfo(out).isDir()) {
                m_out.outputs << QDir(m_out.folder).relativeFilePath(out);
                if (item.depth < 3)
                    queueNested(out, item.password, item.depth + 1);
            } else if (!text.contains(QStringLiteral("未找到内嵌")) && !text.contains(QStringLiteral("不支持的文件类型"))) {
                m_errors << QStringLiteral("%1: %2").arg(name, unpackErrorText(text));
            }   // a plain mp4 / zip without a 7z payload is just not an archive of this kind
            next();
        });
        connect(proc, &QProcess::errorOccurred, this, [this, proc, item](QProcess::ProcessError e) {
            if (e != QProcess::FailedToStart)
                return;
            proc->deleteLater();
            m_errors << QStringLiteral("%1: 无法运行 %2").arg(QFileInfo(item.path).fileName(), proc->program());
            next();
        });
        proc->start(program, args);
    }

    void queueNested(const QString &dir, QString password, int depth)
    {
        QDirIterator txt(dir, {QStringLiteral("*.txt"), QStringLiteral("*.TXT")}, QDir::Files, QDirIterator::Subdirectories);
        while (txt.hasNext()) {
            QFile f(txt.next());
            if (f.open(QIODevice::ReadOnly))
                if (const QStringList hints = unpack::passwordHintsIn(QString::fromUtf8(f.read(200000))); !hints.isEmpty())
                    password = hints.first();
        }
        QDirIterator it(dir, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = unpack::stripScannerSuffix(it.next());
            if (!path.endsWith(QLatin1String(".txt"), Qt::CaseInsensitive) && !laterVolume(path) && looksLikeArchive(path))
                m_queue.append({path, password, depth});
        }
    }

    void finish(bool ok, const QString &message)
    {
        m_out.result = TaskActionResult{ok, message, false};
        m_done(m_out);
        deleteLater();
    }

    UnpackRequest m_req;
    std::function<void(UnpackOutcome)> m_done;
    UnpackOutcome m_out;
    QList<Item> m_queue;
    QStringList m_errors;
};
} // namespace

void runUnpack(UnpackRequest request, QObject *context, std::function<void(UnpackOutcome)> done)
{
    auto *u = new Unpacker(std::move(request), std::move(done), context);
    u->begin();
}

QString resolveUnpackScript(const QString &configured)
{
    if (!configured.isEmpty() && QFileInfo::exists(expandHome(configured)))
        return expandHome(configured);
    QStringList dirs{QCoreApplication::applicationDirPath() + QStringLiteral("/plugins/quark"),
                     QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/plugins/quark")};
#ifdef HXIDM_QUARK_BUNDLED_DIR
    dirs << QStringLiteral(HXIDM_QUARK_BUNDLED_DIR);
#endif
    for (const QString &d : std::as_const(dirs))
        if (QFileInfo::exists(d + QStringLiteral("/quark-unpack.py")))
            return d + QStringLiteral("/quark-unpack.py");
    return {};
}

QString unpackErrorText(const QString &output)
{
    if (output.contains(QLatin1String("Corrupt input data")) || output.contains(QLatin1String("LZMAError"))
        || output.contains(QLatin1String("Bad7zFile")) || output.contains(QLatin1String("Wrong password")))
        return QStringLiteral("密码不对或压缩包损坏");
    if (output.contains(QLatin1String("Password is required")) || output.contains(QLatin1String("PasswordRequired")))
        return QStringLiteral("这个压缩包需要解压密码");
    if (output.contains(QLatin1String("py7zr")))
        return QStringLiteral("缺少 py7zr (pip install py7zr) 且没有 7z 命令");
    const QStringList lines = output.split(u'\n', Qt::SkipEmptyParts);
    for (const QString &l : lines)
        if (l.contains(QStringLiteral("❌")) || l.contains(QStringLiteral("失败")) || l.contains(QLatin1String("rror")))
            return l.trimmed().left(200);
    return lines.isEmpty() ? QStringLiteral("解压失败") : lines.last().trimmed().left(200);
}

} // namespace hxidm::quark
