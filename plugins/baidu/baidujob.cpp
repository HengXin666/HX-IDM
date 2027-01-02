#include "baidujob.h"

#include <hxidm/services.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>

namespace hxidm::baidu {

using quark::safePart;

BaiduJob::BaiduJob(const JobContext &ctx, Settings settings) : m_ctx(ctx), m_settings(std::move(settings))
{
    m_maxConnections = m_ctx.spec.options.value(QStringLiteral("maxConnections")).toInt();
    m_ledger = Ledger::load(Ledger::pathFor(m_settings.ledgerDir(), m_ctx.id.value, m_ctx.spec.source));
    m_ledger.source = m_ctx.spec.source;
    const QJsonObject resume = QJsonDocument::fromJson(m_ctx.resumeState).object();
    m_current = resume.value(QLatin1String("current")).toInt(-1);
    m_childResume = QByteArray::fromBase64(resume.value(QLatin1String("child")).toString().toLatin1());
}

BaiduJob::~BaiduJob()
{
    dropChild();
}

void BaiduJob::start()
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

void BaiduJob::pause()
{
    m_paused = true;
    if (m_child)
        m_child->pause();
}

void BaiduJob::cancel(bool deleteFiles)
{
    m_cancelled = true;
    if (m_api)
        m_api->abortAll();
    if (m_child)
        m_child->cancel(deleteFiles);
    dropChild();
    if (deleteFiles && !m_ledger.folder.isEmpty())
        QDir(m_ledger.folder).removeRecursively();   // only the share's own folder
}

void BaiduJob::go(Step step)
{
    m_step = step;
    if (!m_paused && !m_cancelled)
        run();
}

void BaiduJob::run()
{
    switch (m_step) {
    case Step::Begin: begin(); break;
    case Step::Account: doAccount(); break;
    case Step::Verify: doVerify(); break;
    case Step::List: doList(); break;
    case Step::DirectList: doDirectList(); break;
    case Step::Folder: doFolder(); break;
    case Step::Save: doSave(); break;
    case Step::Expand: doExpand(); break;
    case Step::NextFile: doNextFile(); break;
    case Step::Link: doLink(); break;
    case Step::Cleanup: doCleanup(); break;
    case Step::Finished: break;
    }
}

void BaiduJob::begin()
{
    m_stage = QStringLiteral("解析");
    const auto link = parseShareLink(QUrl(m_ctx.spec.source));
    if (!link)
        return fail({ErrorKind::Api, QStringLiteral("不是百度网盘分享链接: %1").arg(m_ctx.spec.source)});
    m_link = *link;
    if (m_ledger.passcode.isEmpty())
        m_ledger.passcode = !m_link.passcode.isEmpty() ? m_link.passcode
                                                       : m_ctx.spec.options.value(QStringLiteral("share.code")).toString().trimmed();
    m_link.passcode = m_ledger.passcode;
    const Credentials creds = loadCredentials(m_settings, m_ctx.spec.headers);
    if (!creds.loggedIn())
        return fail(notLoggedIn(QStringLiteral("没找到 BDUSS Cookie")));
    m_api = std::make_unique<Api>(m_settings.apiBase, creds, m_settings.accessToken);
    for (auto &f : m_ledger.files)   // a retry tries the failed files again
        if (f.status == FileStatus::Failed)
            f.status = FileStatus::Pending;
    m_ledger.lastError = ErrorKind::None;
    m_ledger.lastMessage.clear();
    m_sign.reset();
    store();
    go(Step::Account);
}

bool BaiduJob::handled(const Error &error)
{
    m_busy = false;
    if (m_cancelled)
        return true;
    if (error)
        fail(error);
    return bool(error);
}

void BaiduJob::doAccount()
{
    m_busy = true;
    m_api->account([this](Result<Account> r) {
        if (handled(r.error))
            return;
        m_account = r.value;
        if (m_ledger.saved)   // everything needed is in the drive now; the share is not read again
            return go(Step::Expand);
        go(m_link.passcode.isEmpty() ? Step::List : Step::Verify);
    });
}

void BaiduJob::doVerify()
{
    m_busy = true;
    m_api->verify(m_link, [this](Result<bool> r) {
        if (handled(r.error))
            return;
        go(Step::List);
    });
}

void BaiduJob::doList()
{
    m_busy = true;
    m_api->list(m_link, {}, {}, {}, [this](Result<ShareListing> r) {
        if (handled(r.error))
            return;
        m_shareId = r.value.shareId;
        m_uk = r.value.uk;
        m_top = r.value.items;
        if (m_ledger.title.isEmpty()) {
            const QString group = m_ctx.spec.options.value(QStringLiteral("group.name")).toString().trimmed();
            m_ledger.title = !group.isEmpty() ? group
                : !r.value.title.isEmpty() ? r.value.title
                : m_top.size() == 1 ? m_top.first().name
                : QStringLiteral("百度网盘分享 %1").arg(m_link.surl);
        }
        if (m_ledger.mode == Mode::Unset)
            m_ledger.mode = m_settings.directLink && m_ledger.roots.isEmpty() ? Mode::Direct : Mode::Save;
        store();
        emit metadataReady(m_ledger.title, m_ledger.files.isEmpty() ? -1 : m_ledger.totalSize());
        if (m_ledger.mode == Mode::Save)
            return go(Step::Folder);
        go(m_ledger.files.isEmpty() ? Step::DirectList : Step::NextFile);
    });
}

void BaiduJob::doDirectList()
{
    m_listed.clear();
    m_walk.clear();
    for (const auto &it : std::as_const(m_top)) {
        if (it.dir)
            m_walk.append({it.path, it.fsId, {safePart(it.name)}, 1});
        else
            m_listed.append({it.fsId, it.fsId, safePart(it.name), it.size, FileStatus::Pending, {}, {}});
    }
    directWalk();
}

void BaiduJob::directWalk()
{
    if (m_walk.isEmpty()) {
        m_ledger.files = m_listed;
        m_listed.clear();
        store();
        chooseFolder();
        emit metadataReady(m_ledger.title, m_ledger.totalSize());
        return go(m_ledger.files.isEmpty() ? Step::Cleanup : Step::NextFile);
    }
    const Walk e = m_walk.takeFirst();
    if (e.depth > 16)
        return fail({ErrorKind::Api, QStringLiteral("分享目录层级过深")});
    m_busy = true;
    m_api->list(m_link, m_shareId, m_uk, e.path, [this, e](Result<ShareListing> r) {
        if (handled(r.error))
            return;
        for (const auto &it : std::as_const(r.value.items)) {
            const QStringList parts = e.parts + QStringList{safePart(it.name)};
            if (it.dir) {
                m_walk.append({it.path, e.topId, parts, e.depth + 1});
                continue;
            }
            if (m_listed.size() >= m_settings.maxFiles)
                return fail({ErrorKind::Api, QStringLiteral("分享里的文件超过 %1 个, 已停止 (插件设置可调)").arg(m_settings.maxFiles)});
            m_listed.append({it.fsId, e.topId, parts.join(u'/'), it.size, FileStatus::Pending, {}, {}});
        }
        if (m_paused) {   // resume lists again from the top
            m_step = Step::DirectList;
            return;
        }
        directWalk();
    });
}

// The share would not hand out a link: keep what arrived, save the top-level items still missing files.
void BaiduJob::fallBack()
{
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
    go(Step::Folder);
}

void BaiduJob::doFolder()
{
    m_stage = QStringLiteral("转存");
    if (!m_ledger.roots.isEmpty()) {
        // Made on an earlier run that stopped before the save was recorded: if the save did land, do not repeat it.
        m_busy = true;
        m_api->driveList(m_ledger.roots.first().fid, [this](Result<QList<Item>> r) {
            if (handled(r.error))
                return;
            if (!r.value.isEmpty()) {
                m_ledger.saved = true;
                store();
                return go(Step::Expand);
            }
            go(Step::Save);
        });
        return;
    }
    const QString name = QStringLiteral("%1-%2-%3")
                             .arg(safePart(m_ledger.title).left(60))
                             .arg(m_ctx.id.value)
                             .arg(QRandomGenerator::global()->generate() & 0xffffff, 6, 16, QLatin1Char('0'));
    const QString parent = m_settings.saveFolder == QLatin1String("/") ? QString() : m_settings.saveFolder;
    m_busy = true;
    m_api->mkdir(parent + u'/' + name, m_account.bdstoken, [this](Result<QString> r) {
        if (!r.error) {   // recorded first: this folder is ours to delete, nothing else ever is
            m_ledger.roots = {{r.value, r.value.section(u'/', -1), true, false, false}};
            store();
        }
        if (handled(r.error))
            return;
        go(Step::Save);
    });
}

void BaiduJob::doSave()
{
    QStringList ids;
    for (const auto &it : std::as_const(m_top))
        if (m_ledger.saveTops.isEmpty() || m_ledger.saveTops.contains(it.fsId))
            ids << it.fsId;
    if (ids.isEmpty())
        return fail({ErrorKind::Api, QStringLiteral("转存失败: 分享里没有要转存的条目")});
    m_busy = true;
    m_api->transfer(m_shareId, m_uk, ids, m_ledger.roots.first().fid, m_account.bdstoken, m_settings.pollMs,
                    [this](Result<bool> r) {
                        if (handled(r.error))
                            return;
                        m_ledger.saved = true;
                        store();
                        go(Step::Expand);
                    });
}

void BaiduJob::doExpand()
{
    m_stage = QStringLiteral("转存");
    if (m_ledger.roots.isEmpty())
        return fail({ErrorKind::Api, QStringLiteral("账本里没有临时转存目录")});
    const quark::LedgerRoot &root = m_ledger.roots.first();
    if (root.expanded || root.deleted) {
        chooseFolder();
        emit metadataReady(m_ledger.title, m_ledger.totalSize());
        return go(m_ledger.files.isEmpty() ? Step::Cleanup : Step::NextFile);
    }
    m_ledger.files.clear();
    m_walk = {Walk{root.fid, root.fid, {}, 0}};
    expandWalk();
}

void BaiduJob::expandWalk()
{
    if (m_walk.isEmpty()) {
        m_ledger.roots.first().expanded = true;
        store();
        return doExpand();
    }
    const Walk e = m_walk.takeFirst();
    if (e.depth > 17)
        return fail({ErrorKind::Api, QStringLiteral("分享目录层级过深")});
    m_busy = true;
    m_api->driveList(e.path, [this, e](Result<QList<Item>> r) {
        if (handled(r.error))
            return;
        for (const auto &it : std::as_const(r.value)) {
            const QStringList parts = e.parts + QStringList{safePart(it.name)};
            const QString path = it.path.isEmpty() ? e.path + u'/' + it.name : it.path;
            if (it.dir) {
                m_walk.append({path, e.topId, parts, e.depth + 1});
                continue;
            }
            if (m_ledger.files.size() >= m_settings.maxFiles)
                return fail({ErrorKind::Api, QStringLiteral("分享里的文件超过 %1 个, 已停止 (插件设置可调)").arg(m_settings.maxFiles)});
            const QString rel = parts.join(u'/');
            m_ledger.files.append({it.fsId, e.topId, rel, it.size,
                                   m_ledger.directDone.contains(rel) ? FileStatus::Done : FileStatus::Pending, {}, path});
        }
        expandWalk();
    });
}

void BaiduJob::chooseFolder()
{
    if (!m_ledger.folder.isEmpty())
        return;
    const QDir base(m_ctx.spec.saveDir);
    const QString name = safePart(m_ledger.title.isEmpty() ? m_link.surl : m_ledger.title);
    QString folder = base.filePath(name);
    for (int n = 1; QFileInfo::exists(folder); ++n)
        folder = base.filePath(QStringLiteral("%1 (%2)").arg(name).arg(n));
    m_ledger.folder = folder;
    store();
}

void BaiduJob::doNextFile()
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

void BaiduJob::doLink()
{
    m_stage = QStringLiteral("取直链 %1/%2").arg(m_current + 1).arg(m_ledger.files.size());
    m_busy = true;
    const LedgerFile &file = m_ledger.files[m_current];
    if (m_ledger.mode == Mode::Direct)
        return directLink(file);
    m_api->dlink(file.fid, file.token, [this](Result<QString> r) {
        if (handled(r.error))
            return;
        startChild(r.value);
    });
}

void BaiduJob::directLink(const LedgerFile &file)
{
    const QString fsId = file.fid;
    const auto refused = [this](const Error &e) {
        if (!m_cancelled && baidu::fallsBackToSave(e)) {
            m_busy = false;
            fallBack();
            return true;
        }
        return handled(e);
    };
    const auto request = [this, fsId, refused] {
        m_api->direct(*m_sign, m_account.bdstoken, m_jsToken, m_shareId, m_uk, fsId, [this, refused](Result<QString> r) {
            if (refused(r.error))
                return;
            m_busy = false;
            startChild(r.value);
        });
    };
    if (m_sign && m_attempt == 0)
        return request();
    m_api->jsToken(m_link, [this, request, refused](Result<QString> t) {
        m_jsToken = t.value;
        m_api->sign(m_link, [this, request, refused](Result<Sign> s) {
            if (refused(s.error))
                return;
            m_sign = s.value;
            request();
        });
    });
}

void BaiduJob::startChild(const QString &url)
{
    const LedgerFile &file = m_ledger.files[m_current];
    const QFileInfo target(QDir(m_ledger.folder).filePath(file.relPath));
    TaskSpec spec;
    spec.source = url;
    spec.saveDir = target.absolutePath();
    spec.fileName = target.fileName();
    spec.engine = QStringLiteral("http");
    spec.queue = m_ctx.spec.queue;
    spec.headers = {{QStringLiteral("User-Agent"), QLatin1String(kDownloadUa)}};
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
    connect(m_child.get(), &Job::finished, this, &BaiduJob::onChildFinished);
    connect(m_child.get(), &Job::failed, this, &BaiduJob::onChildFailed);
    m_stage = QStringLiteral("下载 %1/%2").arg(m_current + 1).arg(m_ledger.files.size());
    if (!m_account.svip)
        m_stage += QStringLiteral(" · 非超级会员限速");
    if (m_paused) {
        m_step = Step::NextFile;   // start() resumes the child
        return;
    }
    m_child->start();
}

void BaiduJob::dropChild()
{
    if (!m_child)
        return;
    m_child->disconnect(this);
    m_child.release()->deleteLater();   // may be inside its own signal
}

void BaiduJob::onChildFinished()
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

void BaiduJob::onChildFailed(const TaskError &error)
{
    if (m_cancelled || m_current < 0)
        return;
    m_childResume = m_child ? m_child->saveState() : QByteArray();
    dropChild();
    if (m_attempt == 0 && error.kind != TaskError::Kind::Disk) {
        m_attempt = 1;   // a dlink expires (~8 h) or was refused: one more try with a fresh one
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

void BaiduJob::doCleanup()
{
    QStringList paths;
    for (const auto &root : std::as_const(m_ledger.roots))
        if (!root.deleted && root.expanded && m_ledger.rootComplete(root.fid))
            paths << root.fid;
    if (!m_settings.autoClean || paths.isEmpty())
        return finish({});
    m_stage = QStringLiteral("清理");
    m_busy = true;
    m_api->remove(paths, m_account.bdstoken, [this, paths](Result<bool> r) {
        m_busy = false;
        if (m_cancelled)
            return;
        if (!r.error)
            for (auto &root : m_ledger.roots)
                if (paths.contains(root.fid))
                    root.deleted = true;
        store();
        finish(r.error.message);
    });
}

void BaiduJob::finish(const QString &cleanupError)
{
    const auto failed = std::count_if(m_ledger.files.begin(), m_ledger.files.end(),
                                      [](const LedgerFile &f) { return f.status == FileStatus::Failed; });
    if (failed > 0 && m_ledger.mode == Mode::Direct)
        return fail({ErrorKind::Download, QStringLiteral("%1 个文件下载失败 (没有转存, 网盘里没有残留; 重试只下失败的文件)").arg(failed)});
    if (failed > 0)
        return fail({ErrorKind::Download, QStringLiteral("%1 个文件下载失败; 临时转存目录保留在网盘 "
                                                         "(重试只下失败的文件, 或点「清理网盘残留」)").arg(failed)});
    if (!cleanupError.isEmpty())
        return fail({ErrorKind::Api, QStringLiteral("下载完成, 但网盘清理失败: %1").arg(cleanupError)});
    m_step = Step::Finished;
    m_stage = m_settings.autoClean || m_ledger.roots.isEmpty() ? QStringLiteral("完成") : QStringLiteral("完成 (转存保留在网盘)");
    store();
    emit finished();
}

void BaiduJob::fail(const Error &error)
{
    m_step = Step::Finished;
    m_ledger.lastError = error.kind;
    m_ledger.lastMessage = error.message;
    store();
    const bool network = error.kind == ErrorKind::Network;
    emit failed(TaskError{network ? TaskError::Kind::Network : TaskError::Kind::Plugin, error.message, network});
}

TaskProgress BaiduJob::progress() const
{
    TaskProgress p;
    p.stage = m_stage;
    const TaskProgress child = m_child ? m_child->progress() : TaskProgress{};
    p.total = m_ledger.files.isEmpty() ? -1 : m_ledger.totalSize();
    p.done = m_ledger.doneSize() + (m_child ? child.done : 0);   // bytes on disk, as the http engine reports them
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

QList<FileEntry> BaiduJob::files() const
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

void BaiduJob::setMaxConnections(int n)
{
    m_maxConnections = n;
    if (m_child)
        m_child->setMaxConnections(n);
}

QByteArray BaiduJob::saveState() const
{
    QJsonObject o{{QStringLiteral("current"), m_current}};
    const QByteArray child = m_child ? m_child->saveState() : m_childResume;
    if (!child.isEmpty())
        o.insert(QStringLiteral("child"), QString::fromLatin1(child.toBase64()));
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

} // namespace hxidm::baidu
