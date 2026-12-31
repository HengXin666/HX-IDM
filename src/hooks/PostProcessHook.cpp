#include "hooks.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

namespace hxidm::hooks {

namespace {

using Step = std::function<void(std::function<void()> next)>;

QStringList taskOutputs(const TaskSnapshot &t)
{
    const QDir dir(t.spec.saveDir);
    QStringList out;
    for (const FileEntry &f : t.files)
        if (f.wanted)
            out << dir.filePath(f.path);
    if (out.isEmpty()) {
        const QString name = t.spec.fileName.isEmpty() ? t.displayName : t.spec.fileName;
        if (!name.isEmpty())
            out << dir.filePath(name);
    }
    return out;
}

QString uniquePath(const QString &path)
{
    if (!QFileInfo::exists(path))
        return path;
    const QFileInfo fi(path);
    const QString suffix = fi.suffix().isEmpty() ? QString() : QStringLiteral(".") + fi.suffix();
    for (int n = 1;; ++n) {
        const QString candidate = fi.dir().filePath(QStringLiteral("%1 (%2)%3").arg(fi.completeBaseName()).arg(n).arg(suffix));
        if (!QFileInfo::exists(candidate))
            return candidate;
    }
}

// One completed task's post-processing, run as a chain of asynchronous steps; deletes itself at the end.
class Pipeline : public QObject {
public:
    Pipeline(const PostProcessConfig &cfg, const TaskSnapshot &task) : m_cfg(cfg), m_task(task)
    {
        m_result.task = task.id;
        m_result.outputs = taskOutputs(task);
    }

    void run()
    {
        if (m_cfg.remux && (m_task.engine == u"hls" || m_task.engine == u"dash"))
            m_steps.append([this](auto next) { remux(next); });
        if (m_cfg.moveByCategory)
            m_steps.append([this](auto next) { moveToCategory(); next(); });
        if (!m_cfg.command.trimmed().isEmpty())
            m_steps.append([this](auto next) { runCommand(0, next); });
        advance();
    }

private:
    void advance()
    {
        if (m_steps.isEmpty()) {
            if (m_cfg.onDone)
                m_cfg.onDone(m_result);
            deleteLater();
            return;
        }
        const Step step = m_steps.takeFirst();
        step([this] { advance(); });
    }

    void note(const QString &line, bool ok = true)
    {
        m_result.log << line;
        m_result.ok = m_result.ok && ok;
    }

    void exec(const QString &program, const QStringList &args, std::function<void(bool ok, const QString &err)> done)
    {
        auto *p = new QProcess(this);
        p->setProcessChannelMode(QProcess::MergedChannels);
        auto *timer = new QTimer(p);
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, p, &QProcess::kill);
        connect(p, &QProcess::finished, this, [p, done](int code, QProcess::ExitStatus status) {
            p->deleteLater();
            const bool ok = status == QProcess::NormalExit && code == 0;
            done(ok, ok ? QString() : QStringLiteral("exit %1: %2").arg(code).arg(QString::fromLocal8Bit(p->readAll()).trimmed().right(300)));
        });
        connect(p, &QProcess::errorOccurred, this, [p, done](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                p->deleteLater();
                done(false, p->errorString());
            }
        });
        timer->start(m_cfg.commandTimeoutMs);
        p->start(program, args);
    }

    void remux(std::function<void()> next)
    {
        const QString ffmpeg = m_cfg.ffmpegPath.isEmpty() ? QStandardPaths::findExecutable(QStringLiteral("ffmpeg")) : m_cfg.ffmpegPath;
        if (ffmpeg.isEmpty()) {
            note(QStringLiteral("remux skipped: ffmpeg not found on PATH"));
            next();
            return;
        }
        QStringList inputs;
        QString target;
        const QStringList &outs = m_result.outputs;
        const auto video = std::find_if(outs.cbegin(), outs.cend(), [](const QString &p) { return p.endsWith(u".video.mp4"); });
        const auto audio = std::find_if(outs.cbegin(), outs.cend(), [](const QString &p) { return p.endsWith(u".audio.m4a"); });
        if (video != outs.cend() && audio != outs.cend()) {
            inputs = {*video, *audio};
            target = video->chopped(int(qstrlen(".video.mp4"))) + QStringLiteral(".mp4");
        } else if (outs.size() == 1 && outs.first().endsWith(u".ts", Qt::CaseInsensitive)) {
            inputs = {outs.first()};
            target = outs.first().chopped(3) + QStringLiteral(".mp4");
        } else {
            next();
            return;
        }
        target = uniquePath(target);
        QStringList args{QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"), QStringLiteral("-y")};
        for (const QString &in : inputs)
            args << QStringLiteral("-i") << in;
        for (int i = 0; i < inputs.size(); ++i)
            args << QStringLiteral("-map") << QString::number(i);
        args << QStringLiteral("-c") << QStringLiteral("copy") << target;
        exec(ffmpeg, args, [this, inputs, target, next](bool ok, const QString &err) {
            if (ok) {
                for (const QString &in : inputs) {
                    QFile::remove(in);
                    m_result.outputs.removeAll(in);
                }
                m_result.outputs.prepend(target);
                note(QStringLiteral("remuxed to %1").arg(target));
            } else {
                QFile::remove(target);
                note(QStringLiteral("remux failed, kept original files: %1").arg(err), false);
            }
            next();
        });
    }

    void moveToCategory()
    {
        if (m_result.outputs.size() != 1 || !QFileInfo(m_result.outputs.first()).isFile()) {
            note(QStringLiteral("move skipped: only single-file tasks are moved"));
            return;
        }
        const QString path = m_result.outputs.first();
        const QFileInfo fi(path);
        const auto categories = m_cfg.categories.isEmpty() ? defaultCategories() : m_cfg.categories;
        const QString ext = fi.suffix().toLower();
        QString folder;
        for (auto it = categories.cbegin(); it != categories.cend(); ++it)
            if (it.value().contains(ext, Qt::CaseInsensitive))
                folder = it.key();
        if (folder.isEmpty()) {
            note(QStringLiteral("move skipped: no category for .%1").arg(ext));
            return;
        }
        const QDir root(m_cfg.categoryRoot.isEmpty() ? m_task.spec.saveDir : m_cfg.categoryRoot);
        root.mkpath(folder);
        const QString dest = uniquePath(QDir(root.filePath(folder)).filePath(fi.fileName()));
        if (QFile::rename(path, dest)) {
            m_result.outputs.first() = dest;
            note(QStringLiteral("moved to %1").arg(dest));
        } else {
            note(QStringLiteral("move to %1 failed").arg(dest), false);
        }
    }

    void runCommand(int index, std::function<void()> next)
    {
        if (index >= m_result.outputs.size()) {
            next();
            return;
        }
        const QFileInfo fi(m_result.outputs.at(index));
        QStringList args = QProcess::splitCommand(m_cfg.command);
        for (QString &a : args)
            a.replace(QStringLiteral("{path}"), fi.absoluteFilePath())
                .replace(QStringLiteral("{name}"), fi.fileName())
                .replace(QStringLiteral("{dir}"), fi.absolutePath());
        const QString program = args.takeFirst();
        exec(program, args, [this, program, index, next](bool ok, const QString &err) {
            note(ok ? QStringLiteral("ran %1").arg(program) : QStringLiteral("command %1 failed: %2").arg(program, err), ok);
            runCommand(index + 1, next);
        });
    }

    PostProcessConfig m_cfg;
    TaskSnapshot m_task;
    PostProcessResult m_result;
    QList<Step> m_steps;
};

class PostProcessHook final : public Hook {
public:
    explicit PostProcessHook(PostProcessConfig cfg) : m_cfg(std::move(cfg)) {}
    ~PostProcessHook() override { delete m_owner; }
    QString id() const override { return QStringLiteral("builtin.postprocess"); }

    void onEvent(const TaskEvent &event) override
    {
        if (event.kind != TaskEvent::Kind::Completed)
            return;
        if (!m_owner)
            m_owner = new QObject;
        auto *p = new Pipeline(m_cfg, event.task);
        p->setParent(m_owner);
        p->run();
    }

private:
    PostProcessConfig m_cfg;
    QPointer<QObject> m_owner;   // parents running pipelines so they die with the hook
};

} // namespace

QHash<QString, QStringList> defaultCategories()
{
    return {
        {QStringLiteral("Video"), {"mp4", "mkv", "avi", "mov", "wmv", "flv", "webm", "ts", "m4v"}},
        {QStringLiteral("Music"), {"mp3", "flac", "wav", "aac", "m4a", "ogg", "opus", "wma"}},
        {QStringLiteral("Archives"), {"zip", "rar", "7z", "tar", "gz", "xz", "bz2", "zst"}},
        {QStringLiteral("Documents"), {"pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "txt", "epub", "md"}},
        {QStringLiteral("Programs"), {"exe", "msi", "dmg", "pkg", "deb", "rpm", "appimage", "apk"}},
        {QStringLiteral("Images"), {"jpg", "jpeg", "png", "gif", "webp", "bmp", "svg", "heic"}},
        {QStringLiteral("Torrents"), {"torrent"}},
    };
}

std::unique_ptr<Hook> makePostProcessHook(PostProcessConfig config)
{
    return std::make_unique<PostProcessHook>(std::move(config));
}

} // namespace hxidm::hooks
