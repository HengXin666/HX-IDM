#include "plugin/proxies.h"

namespace hxidm::plugin {

bool ResolverProxy::matches(const QUrl &url) const
{
    return with(false, [&](Resolver *r) { return r->matches(url); });
}

QFuture<ResolveResult> ResolverProxy::resolve(const QUrl &url, const QHash<QString, QString> &headers)
{
    ResolveResult disabled;
    disabled.error = QStringLiteral("plugin disabled");
    return with(QtFuture::makeReadyValueFuture(disabled),
                [&](Resolver *r) { return r->resolve(url, headers); });
}

bool AcceleratorProxy::applies(const TaskSpec &spec) const
{
    return with(false, [&](Accelerator *a) { return a->applies(spec); });
}

QFuture<TaskSpec> AcceleratorProxy::accelerate(TaskSpec spec)
{
    return with(QtFuture::makeReadyValueFuture(spec), [&](Accelerator *a) { return a->accelerate(spec); });
}

void HookProxy::onEvent(const TaskEvent &event)
{
    with(0, [&](Hook *h) {
        h->onEvent(event);
        return 0;
    });
}

QString CookieSourceProxy::cookieHeaderFor(const QUrl &url) const
{
    return with(QString(), [&](CookieSource *c) { return c->cookieHeaderFor(url); });
}

QList<BrowserPage> CookieSourceProxy::openPages() const
{
    return with(QList<BrowserPage>(), [](CookieSource *c) { return c->openPages(); });
}

int EngineProxy::score(const TaskSpec &spec) const
{
    return with(0, [&](Engine *e) { return e->score(spec); });
}

std::unique_ptr<Job> EngineProxy::createJob(const JobContext &ctx)
{
    return with(std::unique_ptr<Job>{}, [&](Engine *e) { return e->createJob(ctx); });
}

QFuture<SourceInfo> EngineProxy::inspect(const TaskSpec &spec)
{
    return with(QtFuture::makeReadyValueFuture(SourceInfo{}), [&](Engine *e) { return e->inspect(spec); });
}

QList<TaskAction> EngineProxy::actions(const TaskSnapshot &task) const
{
    return with(QList<TaskAction>{}, [&](Engine *e) { return e->actions(task); });
}

QFuture<TaskActionResult> EngineProxy::runAction(const TaskSnapshot &task, const QString &actionId,
                                                 const QVariantMap &args)
{
    const TaskActionResult disabled{false, QStringLiteral("plugin disabled"), false};
    return with(QtFuture::makeReadyValueFuture(disabled), [&](Engine *e) { return e->runAction(task, actionId, args); });
}

} // namespace hxidm::plugin
