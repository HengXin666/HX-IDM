#include "baiduengine.h"

#include "baiduapi.h"
#include "baidujob.h"

#include <QFile>
#include <QPromise>

namespace hxidm::baidu {

namespace {
template<class T>
QFuture<T> ready(T value) { return QtFuture::makeReadyValueFuture(std::move(value)); }

bool running(TaskState s)
{
    return s == TaskState::Resolving || s == TaskState::Downloading || s == TaskState::Verifying;
}
} // namespace

BaiduEngine::BaiduEngine(QObject *parent) : QObject(parent), m_settings(Settings::fromJson({})) {}

int BaiduEngine::score(const TaskSpec &spec) const
{
    return mine(spec.source) ? 100 : 0;
}

std::unique_ptr<Job> BaiduEngine::createJob(const JobContext &ctx)
{
    if (!mine(ctx.spec.source))
        return {};
    return std::make_unique<BaiduJob>(ctx, m_settings);
}

void BaiduEngine::onEvent(const TaskEvent &event)
{
    if (event.kind != TaskEvent::Kind::Removed || !mine(event.task.spec.source))
        return;
    const quark::Ledger ledger = ledgerOf(event.task);
    if (ledger.leftoverFids().isEmpty() || !m_settings.autoClean) {
        if (ledger.leftoverFids().isEmpty())
            QFile::remove(ledger.path);
        return;   // auto-clean off: the ledger stays, so the saved folder is never forgotten
    }
    cleanup(ledger, [path = ledger.path](const TaskActionResult &r) {
        if (r.ok)
            QFile::remove(path);
    });
}

QFuture<SourceInfo> BaiduEngine::inspect(const TaskSpec &spec)
{
    auto link = parseShareLink(QUrl(spec.source));
    if (!link)
        return ready(SourceInfo{});
    if (link->passcode.isEmpty())
        link->passcode = spec.options.value(QStringLiteral("share.code")).toString().trimmed();
    const Credentials creds = loadCredentials(m_settings);
    if (!creds.loggedIn()) {
        SourceInfo info;
        info.needsLogin = true;
        info.error = notLoggedIn(QStringLiteral("没找到 BDUSS Cookie")).message;
        return ready(info);
    }
    auto promise = std::make_shared<QPromise<SourceInfo>>();
    promise->start();
    auto *api = new Api(m_settings.apiBase, creds, m_settings.accessToken, this);
    const auto answer = [promise, api](const SourceInfo &info) {
        promise->addResult(info);
        promise->finish();
        api->deleteLater();
    };
    const auto fromError = [answer](const Error &e) {
        SourceInfo info;
        info.error = e.message;
        info.needsPasscode = e.kind == ErrorKind::Passcode;
        info.needsLogin = e.kind == ErrorKind::Login;
        answer(info);
    };
    const auto listTop = [=, l = *link] {
        api->list(l, {}, {}, {}, [=](Result<ShareListing> r) {
            if (r.error)
                return fromError(r.error);
            SourceInfo info;
            info.title = !r.value.title.isEmpty() ? r.value.title
                : r.value.items.size() == 1 ? r.value.items.first().name : QString();
            info.fileCount = qint32(r.value.items.size());
            qint64 size = 0;
            bool known = true;
            for (const auto &it : r.value.items) {
                size += it.size;
                known = known && !it.dir;
            }
            info.size = known ? size : -1;
            answer(info);
        });
    };
    if (link->passcode.isEmpty()) {
        listTop();
    } else {
        api->verify(*link, [=](Result<bool> v) {
            if (v.error)
                return fromError(v.error);
            listTop();
        });
    }
    return promise->future();
}

quark::Ledger BaiduEngine::ledgerOf(const TaskSnapshot &task) const
{
    return quark::Ledger::load(quark::Ledger::pathFor(m_settings.ledgerDir(), task.id.value, task.spec.source));
}

QList<TaskAction> BaiduEngine::actions(const TaskSnapshot &task) const
{
    if (!mine(task.spec.source))
        return {};
    const quark::Ledger ledger = ledgerOf(task);
    QList<TaskAction> out;
    if (task.state == TaskState::Failed && ledger.lastError == ErrorKind::Passcode) {
        out.append({QStringLiteral("passcode"), QStringLiteral("输入提取码"), ledger.lastMessage,
                    {{QStringLiteral("passcode"), QStringLiteral("提取码"), ledger.passcode}}, true});
    }
    if (!running(task.state) && !ledger.leftoverFids().isEmpty()) {
        out.append({QStringLiteral("cleanup"), QStringLiteral("清理网盘残留"),
                    QStringLiteral("删除本任务的临时转存目录 %1").arg(ledger.leftoverFids().join(QStringLiteral(", "))), {}, false});
    }
    return out;
}

void BaiduEngine::cleanup(quark::Ledger ledger, std::function<void(TaskActionResult)> done)
{
    const QStringList paths = ledger.leftoverFids();
    if (paths.isEmpty())
        return done({true, QStringLiteral("网盘里没有本任务的残留"), false});
    const Credentials creds = loadCredentials(m_settings);
    if (!creds.loggedIn())
        return done({false, notLoggedIn(QStringLiteral("没找到 BDUSS Cookie")).message, false});
    auto *api = new Api(m_settings.apiBase, creds, m_settings.accessToken, this);
    api->account([api, ledger, paths, done](Result<Account> a) mutable {
        if (a.error) {
            api->deleteLater();
            return done({false, QStringLiteral("清理失败: %1").arg(a.error.message), false});
        }
        api->remove(paths, a.value.bdstoken, [api, ledger, paths, done](Result<bool> r) mutable {
            api->deleteLater();
            if (r.error)
                return done({false, QStringLiteral("清理失败: %1").arg(r.error.message), false});
            for (auto &root : ledger.roots)
                if (paths.contains(root.fid))
                    root.deleted = true;
            ledger.store();
            done({true, QStringLiteral("已删除本任务的临时转存目录"), false});
        });
    });
}

QFuture<TaskActionResult> BaiduEngine::runAction(const TaskSnapshot &task, const QString &actionId,
                                                 const QVariantMap &args)
{
    if (!mine(task.spec.source))
        return ready(TaskActionResult{false, QStringLiteral("不是百度网盘任务"), false});
    quark::Ledger ledger = ledgerOf(task);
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
    if (actionId == QLatin1String("cleanup")) {
        if (running(task.state))
            return ready(TaskActionResult{false, QStringLiteral("任务还在运行, 先暂停"), false});
        auto promise = std::make_shared<QPromise<TaskActionResult>>();
        promise->start();
        cleanup(ledger, [promise](const TaskActionResult &r) {
            promise->addResult(r);
            promise->finish();
        });
        return promise->future();
    }
    return ready(TaskActionResult{false, QStringLiteral("未知操作 %1").arg(actionId), false});
}

Upstream BaiduEngine::panUpstream()
{
    Upstream u;
    u.id = QStringLiteral("pan");
    u.name = QStringLiteral("百度网盘官方接口");
    u.url = QUrl(QLatin1String(kApiBase));
    u.kind = UpstreamKind::NeedsLogin;
    u.note = QStringLiteral("验证提取码、列文件、转存和取直链都用火狐里的百度登录 (BDUSS); ") + rateLimitNote();
    return u;
}

QFuture<UpstreamStatus> BaiduEngine::probePan()
{
    const Credentials creds = loadCredentials(m_settings);
    if (!creds.loggedIn()) {
        UpstreamStatus s;
        s.health = UpstreamHealth::NeedsLogin;
        s.error = notLoggedIn(QStringLiteral("没找到 BDUSS Cookie")).message;
        return ready(s);
    }
    auto promise = std::make_shared<QPromise<UpstreamStatus>>();
    promise->start();
    auto *api = new Api(m_settings.apiBase, creds, m_settings.accessToken, this);
    api->account([promise, api](Result<Account> r) {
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

} // namespace hxidm::baidu
