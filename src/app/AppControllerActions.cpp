// AppController's site-plugin side: share text, engine preview (Engine::inspect) and task actions
// (Engine::actions / runAction, e.g. the Quark plugin's 输入提取码 / 清理网盘残留 / 命名并解压).
#include "AppController.h"

#include "ShareText.h"

namespace hxidm::app {

namespace {
QVariantMap actionMap(const TaskAction &a)
{
    QVariantList fields;
    for (const auto &f : a.fields)
        fields.append(QVariantMap{{QStringLiteral("key"), f.key}, {QStringLiteral("title"), f.title},
                                  {QStringLiteral("value"), f.value},
                                  {QStringLiteral("secret"), f.key.endsWith(QLatin1String("assword"))}});
    return {{QStringLiteral("id"), a.id}, {QStringLiteral("label"), a.label}, {QStringLiteral("hint"), a.hint},
            {QStringLiteral("suggested"), a.suggested}, {QStringLiteral("fields"), fields}};
}
} // namespace

QString AppController::normalizeLinks(const QString &text) const
{
    return normalizeShareText(text);
}

QString AppController::withPasscode(const QString &batch, const QString &passcode, const QStringList &sources) const
{
    return app::withPasscode(batch, passcode, sources);
}

Engine *AppController::engineOf(const TaskSnapshot &t) const
{
    for (Engine *e : tm_->registry().engines())
        if (!t.engine.isEmpty() && e->id() == t.engine)
            return e;
    return tm_->registry().engineFor(t.spec);
}

QVariantList AppController::taskActions(qulonglong id) const
{
    QVariantList out;
    const auto t = tm_->task(TaskId{id});
    Engine *e = t ? engineOf(*t) : nullptr;
    if (!e)
        return out;
    for (const auto &a : e->actions(*t))
        out.append(actionMap(a));
    return out;
}

void AppController::runTaskAction(qulonglong id, const QString &actionId, const QVariantMap &args)
{
    const auto t = tm_->task(TaskId{id});
    Engine *e = t ? engineOf(*t) : nullptr;
    if (!e) {
        emit taskActionDone(id, actionId, false, tr("任务没有可用的操作"));
        return;
    }
    QString label = actionId;
    for (const auto &a : e->actions(*t))
        if (a.id == actionId)
            label = a.label;
    log(TaskId{id}, tr("%1 …").arg(label));
    e->runAction(*t, actionId, args).then(this, [this, id, actionId, label](const TaskActionResult &r) {
        log(TaskId{id}, tr("%1: %2").arg(label, r.message));
        if (r.ok && r.restart)
            tm_->start(TaskId{id});
        emit taskActionDone(id, actionId, r.ok, r.message);
        emit model_.taskUpdated(id);   // the action list may have changed
    });
}

void AppController::inspectLine(const QString &source, bool hasOutName, std::function<void(QVariantMap)> done)
{
    TaskSpec spec;
    spec.source = source;
    Engine *e = tm_->registry().engineFor(spec);
    if (!e) {
        done({});
        return;
    }
    e->inspect(spec).then(this, [hasOutName, done](const SourceInfo &s) {
        QVariantMap found;
        if (!s.title.isEmpty() && !hasOutName)
            found.insert(QStringLiteral("name"), s.title);
        if (s.size >= 0)
            found.insert(QStringLiteral("size"), double(s.size));
        if (!s.error.isEmpty())
            found.insert(QStringLiteral("error"), s.error);
        if (s.fileCount >= 0)
            found.insert(QStringLiteral("fileCount"), s.fileCount);
        found.insert(QStringLiteral("needsPasscode"), s.needsPasscode);
        done(found);
    });
}

void AppController::suggestAction(TaskId id)
{
    QMetaObject::invokeMethod(this, [this, id] {   // after core has finished publishing the failure
        for (const auto &a : taskActions(id.value)) {
            if (a.toMap().value(QStringLiteral("suggested")).toBool()) {
                emit actionSuggested(id.value, a.toMap());
                return;
            }
        }
    }, Qt::QueuedConnection);
}

} // namespace hxidm::app
