#include "quarkjob.h"

#include <hxidm/services.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <map>

namespace hxidm::quark {

QuarkJob::QuarkJob(const JobContext &ctx, Settings settings)
    : m_ctx(ctx), m_settings(std::move(settings))
{
    m_maxConnections = m_ctx.spec.options.value(QStringLiteral("maxConnections")).toInt();
    m_ledger = Ledger::load(Ledger::pathFor(m_settings.ledgerDir(), m_ctx.id.value, m_ctx.spec.source));
    m_ledger.source = m_ctx.spec.source;
    const QJsonObject resume = QJsonDocument::fromJson(m_ctx.resumeState).object();
    m_current = resume.value(QLatin1String("current")).toInt(-1);
    m_childResume = QByteArray::fromBase64(resume.value(QLatin1String("child")).toString().toLatin1());
}

QuarkJob::~QuarkJob()
{
    dropChild();
}

void QuarkJob::start()
{
    if (m_cancelled || m_step == Step::Finished)
        return;
    const bool resumed = m_paused;
    m_paused = false;
    if (m_child) {
        m_child->start();
        return;
    }
    if (m_busy || (!resumed && m_step != Step::Begin))
        return;
    run();
}

void QuarkJob::pause()
{
    m_paused = true;
    if (m_child)
        m_child->pause();
}

void QuarkJob::cancel(bool deleteFiles)
{
    m_cancelled = true;
    if (m_api)
        m_api->abortAll();
    if (m_child)
        m_child->cancel(deleteFiles);
    dropChild();
    if (deleteFiles && !m_ledger.folder.isEmpty()) {
        for (const auto &f : std::as_const(m_ledger.files))
            if (f.status == FileStatus::Done)
                QFile::remove(QDir(m_ledger.folder).filePath(f.relPath));
        QDir(m_ledger.folder).removeRecursively();   // only our folder; it held this share's files
    }
}

void QuarkJob::go(Step step)
{
    m_step = step;
    if (!m_paused && !m_cancelled)
        run();
}

void QuarkJob::run()
{
    switch (m_step) {
    case Step::Begin: begin(); break;
    case Step::Token: doToken(); break;
    case Step::Detail: doDetail(); break;
    case Step::DirectList: doDirectList(); break;
    case Step::Folder: doFolder(); break;
    case Step::Save: doSave(0); break;
    case Step::Expand: doExpand(); break;
    case Step::NextFile: doNextFile(); break;
    case Step::Link: doLink(); break;
    case Step::Cleanup: doCleanup(); break;
    case Step::Finished: break;
    }
}

void QuarkJob::begin()
{
    setStage(QStringLiteral("解析"));
    const Profile &profile = m_settings.profile;
    const auto link = parseShareLink(QUrl(m_ctx.spec.source), profile);
    if (!link)
        return fail({ErrorKind::Api, QStringLiteral("不是%1分享链接: %2").arg(profile.name, m_ctx.spec.source)});
    m_pwdId = link->pwdId;
    if (m_ledger.passcode.isEmpty())
        m_ledger.passcode = link->passcode;
    const Credentials creds = loadCredentials(m_settings, m_ctx.spec.headers);
    // Without a login only the direct path can work (as a guest, small files); saving always needs one.
    const bool guestOk = m_settings.directLink && m_ledger.mode != Mode::Save;
    if (!creds.valid() && !guestOk)
        return fail({ErrorKind::Login, QStringLiteral("未登录%1: 没找到 Cookie (在 Firefox 登录 %2, 或在插件设置填 Cookie)")
                                           .arg(profile.name, profile.loginHost)});
    m_api = std::make_unique<Api>(m_settings.apiBase, creds, profile);
    for (auto &f : m_ledger.files)   // a retry tries the failed files again
        if (f.status == FileStatus::Failed)
            f.status = FileStatus::Pending;
    m_ledger.lastError = ErrorKind::None;
    m_ledger.lastMessage.clear();
    store();
    go(m_ledger.saved ? Step::Expand : Step::Token);
}

bool QuarkJob::handled(const Error &error)
{
    m_busy = false;
    if (m_cancelled)
        return true;
    if (error)
        fail(error);
    return bool(error);
}

void QuarkJob::doToken()
{
    m_busy = true;
    m_api->token(m_pwdId, m_ledger.passcode, [this](Result<std::pair<QString, QString>> r) {
        if (handled(r.error))
            return;
        m_stoken = r.value.first;
        if (!r.value.second.isEmpty())
            m_ledger.title = r.value.second;
        go(Step::Detail);
    });
}

void QuarkJob::doDetail()
{
    m_busy = true;
    m_api->detail(m_pwdId, m_stoken, [this](Result<std::pair<QList<ShareItem>, QString>> r) {
        if (handled(r.error))
            return;
        if (m_ledger.title.isEmpty())
            m_ledger.title = r.value.second.isEmpty() ? m_pwdId : r.value.second;
        m_top = r.value.first;
        if (m_ledger.mode == Mode::Unset)   // a ledger from before the direct path with saved roots stays on saving
            m_ledger.mode = m_settings.directLink && m_ledger.roots.isEmpty() ? Mode::Direct : Mode::Save;
        store();
        emit metadataReady(m_ledger.title, m_ledger.files.isEmpty() ? -1 : m_ledger.totalSize());
        if (m_ledger.mode == Mode::Save) {
            planSave();
            return go(Step::Folder);
        }
        if (!m_ledger.files.isEmpty())   // listed on an earlier run
            return go(Step::NextFile);
        go(Step::DirectList);
    });
}

void QuarkJob::planSave()
{
    std::map<QString, QList<ShareItem>> byParent;
    for (const auto &it : std::as_const(m_top))
        if (m_ledger.saveTops.isEmpty() || m_ledger.saveTops.contains(it.fid))
            byParent[it.pdirFid].append(it);
    m_groups.clear();
    for (auto &[pdir, items] : byParent)
        m_groups.append(items);
}

void QuarkJob::doDirectList()
{
    m_listed.clear();
    m_shareWalk.clear();
    for (const auto &it : std::as_const(m_top)) {
        if (it.dir)
            m_shareWalk.append({it.fid, it.fid, {safePart(it.name)}, 1});
        else
            m_listed.append({it.fid, it.fid, safePart(it.name), it.size, FileStatus::Pending, {}, it.token});
    }
    directWalk();
}

void QuarkJob::directWalk()
{
    if (m_shareWalk.isEmpty()) {
        m_ledger.files = m_listed;
        m_listed.clear();
        store();
        chooseFolder();
        emit metadataReady(m_ledger.title, m_ledger.totalSize());
        return go(m_ledger.files.isEmpty() ? Step::Cleanup : Step::NextFile);
    }
    const ShareWalk e = m_shareWalk.takeFirst();
    if (e.depth > 16)
        return fail({ErrorKind::Api, QStringLiteral("分享目录层级过深")});
    m_busy = true;
    m_api->detail(m_pwdId, m_stoken, [this, e](Result<std::pair<QList<ShareItem>, QString>> r) {
        if (handled(r.error))
            return;
        for (const auto &it : std::as_const(r.value.first)) {
            const QStringList parts = e.parts + QStringList{safePart(it.name)};
            if (it.dir) {
                m_shareWalk.append({it.fid, e.topFid, parts, e.depth + 1});
                continue;
            }
            if (m_listed.size() >= m_settings.maxFiles)
                return fail({ErrorKind::Api, QStringLiteral("分享里的文件超过 %1 个, 已停止 (插件设置可调)").arg(m_settings.maxFiles)});
            m_listed.append({it.fid, e.topFid, parts.join(u'/'), it.size, FileStatus::Pending, {}, it.token});
        }
        if (m_paused) {   // resume lists again from the top
            m_step = Step::DirectList;
            return;
        }
        directWalk();
    }, e.fid);
}

// The share would not hand out a direct link: keep what arrived, save the top-level items still missing files.
void QuarkJob::fallBack(const Error &why)
{
    if (m_api->credentials().cookie.isEmpty())
        return fail(why);   // a guest cannot save: the error already says to log in
    QStringList done, tops;
    for (const auto &f : std::as_const(m_ledger.files)) {
        if (f.status == FileStatus::Done)
            done << f.relPath;
        else if (!tops.contains(f.rootFid))
            tops << f.rootFid;
    }
    m_ledger.directDone += done;
    m_ledger.saveTops = tops;
    m_ledger.files.clear();
    m_ledger.mode = Mode::Save;
    m_current = -1;
    m_childResume.clear();
    store();
    planSave();
    go(Step::Folder);
}

void QuarkJob::doFolder()
{
    setStage(QStringLiteral("转存"));
    m_busy = true;
    m_api->list(QStringLiteral("0"), [this](Result<QList<DriveItem>> r) {
        if (handled(r.error))
            return;
        for (const auto &it : r.value)
            if (it.dir && it.name == m_settings.saveFolder) {
                m_folderFid = it.fid;
                return go(Step::Save);
            }
        m_busy = true;
        m_api->mkdir(m_settings.saveFolder, [this](Result<QString> made) {
            if (handled(made.error))
                return;
            m_folderFid = made.value;
            go(Step::Save);
        });
    });
}

void QuarkJob::doSave(int group)
{
    if (group >= m_groups.size()) {
        m_ledger.saved = true;
        store();
        return go(Step::Expand);
    }
    m_busy = true;
    const QList<ShareItem> &items = m_groups[group];
    m_api->save(m_pwdId, m_stoken, m_folderFid, items.first().pdirFid, items, m_settings.pollMs,
                [this, group](Result<QStringList> r) {
                    // Record first: even a cancelled job must not lose a fid it created.
                    for (const QString &fid : std::as_const(r.value))
                        m_ledger.roots.append({fid, {}, false, false, false});
                    store();
                    if (handled(r.error))
                        return;
                    if (m_paused) {   // resume continues with the next group
                        m_groups = m_groups.mid(group + 1);
                        m_step = Step::Save;
                        return;
                    }
                    doSave(group + 1);
                });
}

void QuarkJob::doExpand()
{
    setStage(QStringLiteral("转存"));
    for (auto &root : m_ledger.roots) {
        if (root.expanded || root.deleted)
            continue;
        m_busy = true;
        m_api->info(root.fid, m_settings.pollMs, [this, fid = root.fid](Result<DriveItem> r) {
            if (handled(r.error))
                return;
            for (auto &root : m_ledger.roots) {
                if (root.fid != fid)
                    continue;
                root.name = r.value.name;
                root.dir = r.value.dir;
                if (!root.dir) {
                    const QString rel = safePart(r.value.name);
                    m_ledger.files.append({fid, fid, rel, r.value.size,
                                           m_ledger.directDone.contains(rel) ? FileStatus::Done : FileStatus::Pending, {}, {}});
                    root.expanded = true;
                    store();
                    return go(Step::Expand);
                }
            }
            m_walk = {WalkEntry{fid, fid, {safePart(r.value.name)}, 1}};
            walk();
        });
        return;
    }
    chooseFolder();
    emit metadataReady(m_ledger.title, m_ledger.totalSize());
    go(m_ledger.files.isEmpty() ? Step::Cleanup : Step::NextFile);
}

void QuarkJob::walk()
{
    if (m_walk.isEmpty()) {
        for (auto &root : m_ledger.roots)
            if (!root.expanded && root.dir && !root.deleted) {
                root.expanded = true;
                break;
            }
        store();
        return go(Step::Expand);
    }
    const WalkEntry e = m_walk.takeFirst();
    if (e.depth > 16)
        return fail({ErrorKind::Api, QStringLiteral("分享目录层级过深")});
    m_busy = true;
    m_api->list(e.fid, [this, e](Result<QList<DriveItem>> r) {
        if (handled(r.error))
            return;
        for (const auto &it : r.value) {
            if (it.dir) {
                m_walk.append({it.fid, e.rootFid, e.parts + QStringList{safePart(it.name)}, e.depth + 1});
                continue;
            }
            if (m_ledger.files.size() >= m_settings.maxFiles)
                return fail({ErrorKind::Api, QStringLiteral("分享里的文件超过 %1 个, 已停止 (插件设置可调)").arg(m_settings.maxFiles)});
            const QString rel = (e.parts + QStringList{safePart(it.name)}).join(u'/');
            m_ledger.files.append({it.fid, e.rootFid, rel, it.size,
                                   m_ledger.directDone.contains(rel) ? FileStatus::Done : FileStatus::Pending, {}, {}});
        }
        walk();
    });
}

void QuarkJob::chooseFolder()
{
    if (!m_ledger.folder.isEmpty())
        return;
    const QDir base(m_ctx.spec.saveDir);
    const QString name = safePart(m_ledger.title.isEmpty() ? m_pwdId : m_ledger.title);
    QString folder = base.filePath(name);
    for (int n = 1; QFileInfo::exists(folder); ++n)
        folder = base.filePath(QStringLiteral("%1 (%2)").arg(name).arg(n));
    m_ledger.folder = folder;
    store();
}

int QuarkJob::pendingCount() const
{
    return int(std::count_if(m_ledger.files.begin(), m_ledger.files.end(),
                             [](const LedgerFile &f) { return f.status == FileStatus::Pending; }));
}

void QuarkJob::doNextFile()
{
    for (int i = 0; i < m_ledger.files.size(); ++i) {
        if (m_ledger.files[i].status != FileStatus::Pending)
            continue;
        if (i != m_current)
            m_childResume.clear();   // a saved child state belongs to the file it was for
        m_current = i;
        m_attempt = 0;
        return go(Step::Link);
    }
    m_current = -1;
    go(Step::Cleanup);
}

void QuarkJob::doLink()
{
    const int n = int(m_ledger.files.size());
    setStage(QStringLiteral("取直链 %1/%2").arg(m_current + 1).arg(n));
    m_busy = true;
    const LedgerFile &file = m_ledger.files[m_current];
    if (m_ledger.mode == Mode::Direct) {
        const ShareItem item{file.fid, file.relPath.section(u'/', -1), file.token, {}, file.size, false};
        m_api->direct(m_pwdId, m_stoken, item, [this](Result<QString> r) {
            if (r.error && !m_cancelled && fallsBackToSave(r.error)) {
                m_busy = false;
                return fallBack(r.error);
            }
            if (handled(r.error))
                return;
            startChild(r.value);
        });
        return;
    }
    m_api->link(file.fid, [this](Result<QString> r) {
        if (handled(r.error))
            return;
        startChild(r.value);
    });
}

void QuarkJob::startChild(const QString &url)
{
    const LedgerFile &file = m_ledger.files[m_current];
    const QFileInfo target(QDir(m_ledger.folder).filePath(file.relPath));
    TaskSpec spec;
    spec.source = url;
    spec.saveDir = target.absolutePath();
    spec.fileName = target.fileName();
    spec.engine = QStringLiteral("http");
    spec.queue = m_ctx.spec.queue;
    // The links are OSS urls whose callback checks the cookie and Referer that fetched them.
    spec.headers = {{QStringLiteral("User-Agent"), m_api->credentials().userAgent},
                    {QStringLiteral("Referer"), m_settings.profile.referer()}};
    if (const QString cookie = m_api->cookieHeader(); !cookie.isEmpty())
        spec.headers.insert(QStringLiteral("Cookie"), cookie);
    spec.options = m_ctx.spec.options;   // connections, retries, proxy, ... as set on the task
    if (m_maxConnections > 0)
        spec.options.insert(QStringLiteral("maxConnections"), m_maxConnections);
    Engine *engine = m_ctx.registry ? m_ctx.registry->engineFor(spec) : nullptr;
    if (!engine)
        return fail({ErrorKind::Download, QStringLiteral("没有可用的 http 引擎")});
    QDir().mkpath(spec.saveDir);
    JobContext child{m_ctx.id, spec, m_childResume, m_ctx.bandwidth,
                     QDir(m_ctx.tempDir).filePath(QStringLiteral("file-%1").arg(m_current)), m_ctx.registry};
    m_child = engine->createJob(child);
    if (!m_child)
        return fail({ErrorKind::Download, QStringLiteral("http 引擎拒绝了 %1").arg(file.relPath)});
    connect(m_child.get(), &Job::finished, this, &QuarkJob::onChildFinished);
    connect(m_child.get(), &Job::failed, this, &QuarkJob::onChildFailed);
    setStage(QStringLiteral("下载 %1/%2").arg(m_current + 1).arg(m_ledger.files.size()));
    if (m_paused) {
        m_step = Step::NextFile;   // start() resumes the child
        return;
    }
    m_child->start();
}

void QuarkJob::dropChild()
{
    if (!m_child)
        return;
    m_child->disconnect(this);
    m_child.release()->deleteLater();   // may be inside its own signal
}

void QuarkJob::onChildFinished()
{
    if (m_cancelled || m_current < 0)
        return;
    LedgerFile &file = m_ledger.files[m_current];
    file.status = FileStatus::Done;
    file.error.clear();
    m_childResume.clear();
    dropChild();
    store();
    go(Step::NextFile);
}

void QuarkJob::onChildFailed(const TaskError &error)
{
    if (m_cancelled || m_current < 0)
        return;
    m_childResume = m_child ? m_child->saveState() : QByteArray();
    dropChild();
    if (m_attempt == 0 && error.kind != TaskError::Kind::Disk) {
        m_attempt = 1;   // a direct link can expire: one more try with a fresh one
        return go(Step::Link);
    }
    LedgerFile &file = m_ledger.files[m_current];
    file.status = FileStatus::Failed;
    file.error = error.message;
    m_childResume.clear();
    store();
    if (error.kind == TaskError::Kind::Disk)
        return fail({ErrorKind::Disk, QStringLiteral("写入失败 %1: %2").arg(file.relPath, error.message)});
    go(Step::NextFile);
}

void QuarkJob::doCleanup()
{
    QStringList fids;
    for (const auto &root : std::as_const(m_ledger.roots))
        if (!root.deleted && m_ledger.rootComplete(root.fid))
            fids << root.fid;
    if (!m_settings.autoClean || fids.isEmpty())
        return finish({});
    setStage(QStringLiteral("清理"));
    m_busy = true;
    m_api->remove(fids, [this, fids](Result<bool> r) {
        m_busy = false;
        if (m_cancelled)
            return;
        if (!r.error)
            for (auto &root : m_ledger.roots)
                if (fids.contains(root.fid))
                    root.deleted = true;
        store();
        finish(r.error.message);
    });
}

void QuarkJob::finish(const QString &cleanupError)
{
    const auto failed = std::count_if(m_ledger.files.begin(), m_ledger.files.end(),
                                      [](const LedgerFile &f) { return f.status == FileStatus::Failed; });
    if (failed > 0 && m_ledger.mode == Mode::Direct)
        return fail({ErrorKind::Download, QStringLiteral("%1 个文件下载失败 (没有转存, 网盘里没有残留; 重试只下失败的文件)").arg(failed)});
    if (failed > 0)
        return fail({ErrorKind::Download, QStringLiteral("%1 个文件下载失败; 已下载完的转存已删除, 失败的部分保留在网盘 "
                                                         "(重试只下失败的文件, 或点「清理网盘残留」)").arg(failed)});
    if (!cleanupError.isEmpty())
        return fail({ErrorKind::Api, QStringLiteral("下载完成, 但网盘清理失败: %1").arg(cleanupError)});
    m_step = Step::Finished;
    setStage(m_settings.autoClean ? QStringLiteral("完成") : QStringLiteral("完成 (转存保留在网盘)"));
    store();
    emit finished();
}

void QuarkJob::fail(const Error &error)
{
    m_step = Step::Finished;
    m_ledger.lastError = error.kind;
    m_ledger.lastMessage = error.message;
    store();
    const bool network = error.kind == ErrorKind::Network;
    emit failed(TaskError{network ? TaskError::Kind::Network : TaskError::Kind::Plugin, error.message, network});
}

void QuarkJob::setStage(const QString &stage)
{
    m_stage = stage;
}

void QuarkJob::store()
{
    m_ledger.store();
}

TaskProgress QuarkJob::progress() const
{
    TaskProgress p;
    p.stage = m_stage;
    const TaskProgress child = m_child ? m_child->progress() : TaskProgress{};
    const bool listed = !m_ledger.files.isEmpty();
    p.total = listed ? m_ledger.totalSize() : -1;
    p.done = m_ledger.doneSize() + (m_child ? child.done : 0);
    p.downSpeed = child.downSpeed;
    p.connections = child.connections;
    if (m_ledger.files.size() == 1) {
        p.segments = child.segments;
        p.map = child.map;
        return p;
    }
    p.map.cells = qMin<qint32>(qint32(m_ledger.files.size()), 400);
    p.map.levels = QByteArray(p.map.cells, char(0));
    for (int i = 0; i < m_ledger.files.size(); ++i) {
        const auto &f = m_ledger.files[i];
        double level = f.status == FileStatus::Done ? 1.0 : 0.0;
        if (i == m_current && m_child && f.size > 0)
            level = qBound(0.0, double(child.done) / double(f.size), 1.0);
        const int cell = int(qint64(i) * p.map.cells / m_ledger.files.size());
        p.map.levels[cell] = char(qMax<int>(uchar(p.map.levels[cell]), int(level * 255)));
    }
    return p;
}

QList<FileEntry> QuarkJob::files() const
{
    QList<FileEntry> out;
    const qint64 childDone = m_child ? m_child->progress().done : 0;
    for (int i = 0; i < m_ledger.files.size(); ++i) {
        const auto &f = m_ledger.files[i];
        const qint64 done = f.status == FileStatus::Done ? f.size : i == m_current ? childDone : 0;
        out.append(FileEntry{qint32(i), f.relPath, f.size, done, true, 4});
    }
    return out;
}

void QuarkJob::setMaxConnections(int n)
{
    m_maxConnections = n;
    if (m_child)
        m_child->setMaxConnections(n);
}

QByteArray QuarkJob::saveState() const
{
    QJsonObject o{{QStringLiteral("current"), m_current}};
    const QByteArray child = m_child ? m_child->saveState() : m_childResume;
    if (!child.isEmpty())
        o.insert(QStringLiteral("child"), QString::fromLatin1(child.toBase64()));
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

} // namespace hxidm::quark
