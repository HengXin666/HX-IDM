#include "quarkengine.h"

#include "quarkapi.h"
#include "quarkjob.h"
#include "unpack.h"

#include <QFile>
#include <QFileInfo>
#include <QPromise>

namespace hxidm::quark {

namespace {
template<class T>
QFuture<T> ready(T value) { return QtFuture::makeReadyValueFuture(std::move(value)); }

bool running(TaskState s)
{
    return s == TaskState::Resolving || s == TaskState::Downloading || s == TaskState::Verifying;
}
} // namespace

QuarkEngine::QuarkEngine(const Profile &profile, QObject *parent) : QObject(parent)
{
    m_settings = Settings::fromJson({}, profile);
}

void QuarkEngine::setSettings(const Settings &s)
{
    const Profile profile = m_settings.profile;
    m_settings = s;
    m_settings.profile = profile;
}

bool QuarkEngine::mine(const QString &source) const
{
    return parseShareLink(QUrl(source), m_settings.profile).has_value();
}

int QuarkEngine::score(const TaskSpec &spec) const
{
    return mine(spec.source) ? 100 : 0;
}

std::unique_ptr<Job> QuarkEngine::createJob(const JobContext &ctx)
{
    if (!mine(ctx.spec.source))
        return {};
    return std::make_unique<QuarkJob>(ctx, m_settings);
}

void QuarkEngine::onEvent(const TaskEvent &event)
{
    if (event.kind != TaskEvent::Kind::Removed || !mine(event.task.spec.source))
        return;
    const Ledger ledger = ledgerOf(event.task);
    if (ledger.leftoverFids().isEmpty() || !m_settings.autoClean) {
        if (ledger.leftoverFids().isEmpty())
            QFile::remove(ledger.path);
        return;   // auto-clean off: the ledger stays, so nothing saved is forgotten
    }
    cleanup(ledger, [path = ledger.path](const TaskActionResult &r) {   // a removed task leaves nothing behind
        if (r.ok)
            QFile::remove(path);
    });
}

QFuture<SourceInfo> QuarkEngine::inspect(const TaskSpec &spec)
{
    const auto link = parseShareLink(QUrl(spec.source), m_settings.profile);
    if (!link)
        return ready(SourceInfo{});
    const Credentials creds = loadCredentials(m_settings);
    if (!creds.valid() && !m_settings.directLink) {   // with the direct path a guest can still read the share
        SourceInfo info;
        info.needsLogin = true;
        info.error = QStringLiteral("未登录%1").arg(m_settings.profile.name);
        return ready(info);
    }
    auto promise = std::make_shared<QPromise<SourceInfo>>();
    promise->start();
    auto *api = new Api(m_settings.apiBase, creds, m_settings.profile, this);
    const auto answer = [promise, api](SourceInfo info) {
        promise->addResult(info);
        promise->finish();
        api->deleteLater();
    };
    api->token(link->pwdId, link->passcode, [=](Result<std::pair<QString, QString>> t) {
        SourceInfo info;
        if (t.error) {
            info.error = t.error.message;
            info.needsPasscode = t.error.kind == ErrorKind::Passcode;
            info.needsLogin = t.error.kind == ErrorKind::Login;
            return answer(info);
        }
        info.title = t.value.second;
        api->detail(link->pwdId, t.value.first, [=](Result<std::pair<QList<ShareItem>, QString>> d) mutable {
            if (d.error) {
                info.error = d.error.message;
                return answer(info);
            }
            if (info.title.isEmpty())
                info.title = d.value.second;
            info.fileCount = qint32(d.value.first.size());
            qint64 size = 0;
            bool known = true;
            for (const auto &it : d.value.first) {
                size += it.size;
                known = known && !it.dir;
            }
            info.size = known ? size : -1;
            answer(info);
        });
    });
    return promise->future();
}

Ledger QuarkEngine::ledgerOf(const TaskSnapshot &task) const
{
    return Ledger::load(Ledger::pathFor(m_settings.ledgerDir(), task.id.value, task.spec.source));
}

QList<TaskAction> QuarkEngine::actions(const TaskSnapshot &task) const
{
    if (!mine(task.spec.source))
        return {};
    const Ledger ledger = ledgerOf(task);
    QList<TaskAction> out;
    if (task.state == TaskState::Failed && ledger.lastError == ErrorKind::Passcode) {
        out.append({QStringLiteral("passcode"), QStringLiteral("输入提取码"), ledger.lastMessage,
                    {{QStringLiteral("passcode"), QStringLiteral("提取码"), ledger.passcode}}, true});
    }
    if (!running(task.state) && !ledger.leftoverFids().isEmpty()) {
        out.append({QStringLiteral("cleanup"), QStringLiteral("清理网盘残留"),
                    QStringLiteral("删除本任务转存到「%1」的 %2 项").arg(m_settings.saveFolder).arg(ledger.leftoverFids().size()),
                    {}, false});
    }
    if (task.state == TaskState::Completed && !ledger.folder.isEmpty()) {
        out.append({QStringLiteral("unpack"), QStringLiteral("命名并解压"),
                    QStringLiteral("把下载目录改成项目名, 再用 quark-unpack 解压"),
                    {{QStringLiteral("name"), QStringLiteral("项目名称"), QFileInfo(ledger.folder).fileName()},
                     {QStringLiteral("password"), QStringLiteral("解压密码 (留空用默认)"), QString()}},
                    false});
    }
    return out;
}

void QuarkEngine::cleanup(Ledger ledger, std::function<void(TaskActionResult)> done)
{
    const QStringList fids = ledger.leftoverFids();
    if (fids.isEmpty())
        return done({true, QStringLiteral("网盘里没有本任务的残留"), false});
    const Credentials creds = loadCredentials(m_settings);
    if (!creds.valid())
        return done({false, QStringLiteral("未登录%1: 没找到 Cookie").arg(m_settings.profile.name), false});
    auto *api = new Api(m_settings.apiBase, creds, m_settings.profile, this);
    api->remove(fids, [api, ledger, fids, done](Result<bool> r) mutable {
        api->deleteLater();
        if (r.error)
            return done({false, QStringLiteral("清理失败: %1").arg(r.error.message), false});
        for (auto &root : ledger.roots)
            if (fids.contains(root.fid))
                root.deleted = true;
        ledger.store();
        done({true, QStringLiteral("已删除本任务转存的 %1 项").arg(fids.size()), false});
    });
}

QFuture<TaskActionResult> QuarkEngine::runAction(const TaskSnapshot &task, const QString &actionId,
                                                 const QVariantMap &args)
{
    if (!mine(task.spec.source))
        return ready(TaskActionResult{false, QStringLiteral("不是%1任务").arg(m_settings.profile.name), false});
    Ledger ledger = ledgerOf(task);
    if (actionId == QLatin1String("passcode")) {
        const QString code = args.value(QStringLiteral("passcode")).toString().trimmed();
        if (code.isEmpty())
            return ready(TaskActionResult{false, QStringLiteral("提取码是空的"), false});
        ledger.source = task.spec.source;
        ledger.passcode = code;
        ledger.lastError = ErrorKind::None;
        if (!ledger.store())
            return ready(TaskActionResult{false, QStringLiteral("写不进 %1").arg(ledger.path), false});
        return ready(TaskActionResult{true, QStringLiteral("已记下提取码, 重新开始"), true});
    }
    auto promise = std::make_shared<QPromise<TaskActionResult>>();
    promise->start();
    const auto answer = [promise](const TaskActionResult &r) {
        promise->addResult(r);
        promise->finish();
    };
    if (actionId == QLatin1String("cleanup")) {
        if (running(task.state))
            return ready(TaskActionResult{false, QStringLiteral("任务还在运行, 先暂停"), false});
        cleanup(ledger, answer);
        return promise->future();
    }
    if (actionId == QLatin1String("unpack")) {
        if (task.state != TaskState::Completed || ledger.folder.isEmpty())
            return ready(TaskActionResult{false, QStringLiteral("只有下载完成的任务能解压"), false});
        UnpackRequest req;
        req.folder = ledger.folder;
        req.newName = args.value(QStringLiteral("name")).toString();
        req.password = args.value(QStringLiteral("password")).toString();
        if (req.password.isEmpty())
            req.password = m_settings.unpackPassword;
        for (const auto &f : std::as_const(ledger.files))
            if (f.status == FileStatus::Done)
                req.relFiles << f.relPath;
        req.script = resolveUnpackScript(m_settings.unpackScript);
        runUnpack(req, this, [ledger, answer](UnpackOutcome out) mutable {
            if (out.folder != ledger.folder) {
                ledger.folder = out.folder;
                ledger.store();
            }
            answer(out.result);
        });
        return promise->future();
    }
    return ready(TaskActionResult{false, QStringLiteral("未知操作 %1").arg(actionId), false});
}

Upstream QuarkEngine::driveUpstream(const Profile &p)
{
    Upstream u;
    u.id = QStringLiteral("drive");
    u.name = QStringLiteral("%1官方 API").arg(p.id == QLatin1String("quark") ? QStringLiteral("夸克网盘") : p.name);
    u.url = QUrl(p.apiBase);
    u.kind = UpstreamKind::NeedsLogin;
    u.note = QStringLiteral("转存和取直链都用 Firefox (或 config.env / 手动) 里的%1登录; 不转存直接取链时游客可下小文件").arg(p.name);
    return u;
}

QFuture<UpstreamStatus> QuarkEngine::probeDrive()
{
    const Credentials creds = loadCredentials(m_settings);
    if (!creds.valid()) {
        UpstreamStatus s;
        s.health = UpstreamHealth::NeedsLogin;
        s.error = QStringLiteral("没找到%1登录 cookie").arg(m_settings.profile.name);
        return QtFuture::makeReadyValueFuture(s);
    }
    auto promise = std::make_shared<QPromise<UpstreamStatus>>();
    promise->start();
    auto *api = new Api(m_settings.apiBase, creds, m_settings.profile, this);
    api->probe([promise, api](Result<bool> r) {
        UpstreamStatus s;
        switch (r.error.kind) {
        case ErrorKind::None: s.health = UpstreamHealth::Ok; break;
        case ErrorKind::Login: s.health = UpstreamHealth::NeedsLogin; break;
        default: s.health = UpstreamHealth::Down; break;
        }
        s.error = r.error.message;
        promise->addResult(s);
        promise->finish();
        api->deleteLater();
    });
    return promise->future();
}

} // namespace hxidm::quark
