#include "AppController.h"

#include "ShareText.h"
#include "TaskFormat.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTextStream>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>

namespace hxidm::app {

namespace {
TaskId idOf(const QVariant &v) { return TaskId{v.toULongLong()}; }

bool movesData(TaskState s)
{
    return s == TaskState::Resolving || s == TaskState::Downloading || s == TaskState::Verifying
        || s == TaskState::Seeding;
}

bool looksLikeLink(const QString &text)
{
    static const QRegularExpression re(QStringLiteral(R"(^\s*(https?|ftp|magnet|ed2k|thunder)\:\S+)"),
                                       QRegularExpression::CaseInsensitiveOption);
    return re.match(text).hasMatch();
}

struct BatchLine { QString source; QString outName; };

QList<BatchLine> parseBatch(const QString &batch)
{
    QList<BatchLine> out;
    for (QString line : batch.split(QLatin1Char('\n'))) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        BatchLine b;
        const qsizetype outAt = line.indexOf(QLatin1String(" out="));
        b.source = outAt > 0 ? line.left(outAt).trimmed() : line;
        b.outName = outAt > 0 ? line.mid(outAt + 5).trimmed() : QString();
        out.append(b);
    }
    return out;
}
} // namespace

AppController::AppController(TaskManager *tasks, AppSettings *settings, bool demo, QObject *parent)
    : QObject(parent), tm_(tasks), settings_(settings), demo_(demo), model_(tasks), plugins_(settings),
      browser_(tasks, settings)
{
    filter_.setSourceModel(&model_);
    filter_.setGroupBySeries(settings_->value(QStringLiteral("ui/groupBySeries")).toBool());
    filter_.setSortKey(settings_->value(QStringLiteral("ui/sortKey"), QStringLiteral("time")).toString());
    filter_.setSortDescending(settings_->value(QStringLiteral("ui/sortDescending"), false).toBool());
    connect(tm_, &TaskManager::event, this, &AppController::onEvent);
    connect(tm_, &TaskManager::taskChanged, this, [this](TaskId id) {
        const auto snap = tm_->task(id);
        if (!snap)
            return;
        const auto prev = lastState_.value(id.value, snap->state);
        if (prev != snap->state)
            log(id, tr("状态：%1 → %2").arg(stateText(prev), stateText(snap->state)));
        const bool known = lastState_.contains(id.value);
        lastState_.insert(id.value, snap->state);
        if (movesData(prev) != movesData(snap->state))
            updateSampler();
        if (!known || prev != snap->state)
            emit tasksChanged();
    });
    for (const auto &t : tm_->tasks()) {
        lastState_.insert(t.id.value, t.state);
        log(t.id, tr("已载入，%1").arg(stateText(t.state)));
        if (!t.error.message.isEmpty())
            log(t.id, tr("错误：%1").arg(t.error.message));
    }
    connect(settings_, &AppSettings::changed, this, &AppController::applySetting);
    for (const char *k : {"download/limitDown", "download/limitUp", "general/clipboardWatch"})
        applySetting(QString::fromLatin1(k), settings_->value(QString::fromLatin1(k)));
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, &AppController::onClipboard);
    connect(tm_, &TaskManager::taskAdded, this, [this](TaskId id) {
        if (const auto snap = tm_->task(id); snap && !lastState_.contains(id.value)) {
            lastState_.insert(id.value, snap->state);
            updateSampler();
        }
        emit tasksChanged();
    });
    connect(tm_, &TaskManager::taskRemoved, this, [this](TaskId id) {
        lastState_.remove(id.value);
        updateSampler();
        emit tasksChanged();
    });
    sampler_.setInterval(1000);
    connect(&sampler_, &QTimer::timeout, this, &AppController::sampleSpeed);
    sampleSpeed();
    updateSampler();
}

void AppController::updateSampler()
{
    const bool moving = std::any_of(lastState_.cbegin(), lastState_.cend(), movesData);
    const bool on = samplingAllowed_ && speedShown_ && moving;
    if (on == sampler_.isActive())
        return;
    if (on) {
        sampler_.start();
    } else {
        sampler_.stop();
        if (samplingAllowed_)
            sampleSpeed();   // the graph and the tray settle on what is moving now (usually nothing)
    }
}

void AppController::setSpeedShown(bool shown)
{
    speedShown_ = shown;
    updateSampler();
}

QVariantList AppController::queues() const
{
    QVariantList out;
    for (const auto &q : tm_->queues())
        out.append(QVariantMap{{QStringLiteral("name"), q.name}, {QStringLiteral("maxActive"), q.maxActive},
                               {QStringLiteral("speedLimit"), double(q.speedLimit)},
                               {QStringLiteral("startCron"), q.scheduleCron}, {QStringLiteral("stopCron"), q.stopCron}});
    return out;
}

void AppController::setClipboardWatch(bool on)
{
    settings_->setValue(QStringLiteral("general/clipboardWatch"), on);
}

void AppController::applySetting(const QString &key, const QVariant &value)
{
    if (key == QLatin1String("download/limitDown") || key == QLatin1String("download/limitUp")) {
        tm_->bandwidth().setGlobalLimit(settings_->value(QStringLiteral("download/limitDown")).toLongLong() * 1024,
                                        settings_->value(QStringLiteral("download/limitUp")).toLongLong() * 1024);
    } else if (key == QLatin1String("general/clipboardWatch")) {
        if (clipboardWatch_ != value.toBool()) {
            clipboardWatch_ = value.toBool();
            lastClip_ = QGuiApplication::clipboard()->text();
            emit clipboardWatchChanged();
        }
    } else if (key == QLatin1String("ui/groupBySeries")) {
        filter_.setGroupBySeries(value.toBool());
    } else if (key == QLatin1String("ui/sortKey")) {
        filter_.setSortKey(value.toString());
    } else if (key == QLatin1String("ui/sortDescending")) {
        filter_.setSortDescending(value.toBool());
    }
    emit settingChanged(key, value);
}

QString AppController::linkOnClipboard() const
{
    const QString text = QGuiApplication::clipboard()->text().trimmed();
    return looksLikeLink(text) ? text : QString();
}

void AppController::onClipboard()
{
    if (!clipboardWatch_)
        return;
    const QString clip = QGuiApplication::clipboard()->text().trimmed();
    if (clip == lastClip_)
        return;
    lastClip_ = clip;
    const QString text = normalizeShareText(clip);   // a netdisk share blob ("链接：… 提取码：…") counts as its link
    if (looksLikeLink(text))
        emit clipboardLink(text);
}

QVariantList AppController::add(const QString &batch, const QString &dir, const QString &queue,
                                const QVariantMap &options)
{
    // wantedByLine[i]: the files picked for line i in the preview (every file when left untouched), or null when
    // the line was not previewed as multi-file; that task then downloads every file. The pick goes to core as
    // options.wantedFiles, which core applies itself (no Selecting stop).
    const QVariantList byLine = options.value(QStringLiteral("wantedByLine")).toList();
    QVariantMap common = options;
    common.remove(QStringLiteral("wantedByLine"));
    QVariantList ids;
    const auto lines = parseBatch(normalizeShareText(batch));
    for (int i = 0; i < lines.size(); ++i) {
        const auto &line = lines.at(i);
        QList<qint32> wanted;
        if (i < byLine.size())
            for (const auto &w : byLine.at(i).toList())
                wanted.append(w.toInt());
        TaskSpec spec;
        spec.source = line.source;
        spec.fileName = line.outName;
        spec.saveDir = dir.isEmpty() ? settings_->value(QStringLiteral("download/dir")).toString() : dir;
        if (!queue.isEmpty())
            spec.queue = queue;
        spec.options = common;
        if (!wanted.isEmpty())
            spec.options.insert(QStringLiteral("wantedFiles"), byLine.at(i).toList());
        if (!spec.options.contains(QStringLiteral("maxConnections")))
            spec.options.insert(QStringLiteral("maxConnections"), settings_->value(QStringLiteral("download/connections")));
        const TaskId id = tm_->add(spec);
        if (!id.valid())
            continue;
        ids.append(qulonglong(id.value));
        // startPaused: core has no "add paused", so the task is paused right after add, before it can start
        // (options.startPaused also rides along for a core that learns it).
        if (common.value(QStringLiteral("startPaused")).toBool())
            tm_->pause(id);
    }
    return ids;
}

void AppController::preview(const QString &batch)
{
    const int gen = ++previewGen_;
    const auto lines = parseBatch(normalizeShareText(batch));
    auto results = std::make_shared<QVariantList>();
    results->resize(lines.size());
    auto pending = std::make_shared<int>(int(lines.size()));
    auto finishOne = [this, gen, results, pending](int index) {
        if (gen != previewGen_)
            return;
        emit previewItemReady(index, results->at(index).toMap());
        if (--*pending == 0)
            emit previewReady(*results);
    };
    if (lines.isEmpty()) {
        emit previewReady({});
        return;
    }
    for (int i = 0; i < lines.size(); ++i) {
        const auto &line = lines.at(i);
        QVariantMap item{{QStringLiteral("source"), line.source},
                         {QStringLiteral("name"), line.outName.isEmpty() ? nameFromSource(line.source) : line.outName},
                         {QStringLiteral("size"), -1.0}, {QStringLiteral("files"), QVariantList{}},
                         {QStringLiteral("error"), QString()}};
        (*results)[i] = item;
        const bool hasOutName = !line.outName.isEmpty();
        const auto resolvers = tm_->registry().resolversFor(QUrl(line.source));
        if (resolvers.isEmpty()) {
            inspectLine(line.source, hasOutName, [results, i, item, finishOne](const QVariantMap &found) mutable {
                for (auto it = found.begin(); it != found.end(); ++it)
                    item.insert(it.key(), it.value());
                (*results)[i] = item;
                finishOne(i);
            });
            continue;
        }
        // the page as the user's browser sees it: its login cookie (CookieSource), looked up off the UI thread
        const QUrl url(line.source);
        Resolver *resolver = resolvers.first();
        QtConcurrent::run([sources = tm_->registry().cookieSources(), url] {
            for (CookieSource *c : sources)
                if (QString v = c->cookieHeaderFor(url); !v.isEmpty())
                    return QHash<QString, QString>{{QStringLiteral("Cookie"), v}};
            return QHash<QString, QString>{};
        }).then(this, [resolver, url](const QHash<QString, QString> &headers) {
            return resolver->resolve(url, headers);
        }).unwrap().then(this, [results, i, item, hasOutName, finishOne](ResolveResult r) mutable {
            if (!r.error.isEmpty()) {
                item.insert(QStringLiteral("error"), r.error);
            } else if (r.items.size() == 1) {
                if (!hasOutName && !r.items.first().title.isEmpty())
                    item.insert(QStringLiteral("name"), r.items.first().title);
                item.insert(QStringLiteral("size"), double(r.items.first().size));
                const QVariant resumable = r.items.first().extra.value(QStringLiteral("resumable"));
                if (resumable.isValid())
                    item.insert(QStringLiteral("resumable"), resumable.toBool());
            } else {
                QVariantList files;
                double total = 0;
                for (int k = 0; k < r.items.size(); ++k) {
                    files.append(QVariantMap{{QStringLiteral("index"), k}, {QStringLiteral("path"), r.items[k].title},
                                             {QStringLiteral("size"), double(r.items[k].size)},
                                             {QStringLiteral("wanted"), true}});
                    total += qMax<qint64>(0, r.items[k].size);
                }
                item.insert(QStringLiteral("files"), files);
                item.insert(QStringLiteral("size"), total);
                if (!hasOutName) {   // a share named by its code shows the name the task will get
                    TaskSnapshot named;
                    named.spec.source = item.value(QStringLiteral("source")).toString();
                    named.displayName = item.value(QStringLiteral("name")).toString();
                    named.engine = QStringLiteral("multi");
                    for (int k = 0; k < r.items.size(); ++k)
                        named.files.append(FileEntry{k, r.items[k].title, r.items[k].size, 0, true, 4});
                    item.insert(QStringLiteral("name"), displayNameOf(named));
                }
            }
            (*results)[i] = item;
            finishOne(i);
        });
    }
}

void AppController::pause(const QVariantList &ids)
{
    for (const auto &v : ids)
        tm_->pause(idOf(v));
}

void AppController::resume(const QVariantList &ids)
{
    for (const auto &v : ids)
        tm_->start(idOf(v));
}

void AppController::remove(const QVariantList &ids, bool deleteFiles)
{
    for (const auto &v : ids)
        tm_->remove(idOf(v), deleteFiles);
}

void AppController::pauseAll() { tm_->pauseAll(); }
void AppController::startAll() { tm_->startAll(); }

void AppController::resolveSelection(qulonglong id, const QVariantList &wantedIndices)
{
    QList<qint32> wanted;
    for (const auto &v : wantedIndices)
        wanted.append(v.toInt());
    tm_->resolveSelection(TaskId{id}, wanted);
}

void AppController::setFileWanted(qulonglong id, int index, bool wanted)
{
    tm_->setFileWanted(TaskId{id}, index, wanted);
}

void AppController::moveToQueue(const QVariantList &ids, const QString &queue)
{
    for (const auto &v : ids)
        tm_->moveToQueue(idOf(v), queue);
}

void AppController::addMirror(const QVariantList &ids, const QString &url)
{
    for (const auto &v : ids) {
        tm_->addMirror(idOf(v), url.trimmed());
        log(idOf(v), tr("添加镜像：%1").arg(url.trimmed()));
    }
}

QString AppController::executablePath()
{
    return QCoreApplication::applicationFilePath();
}

bool AppController::canRelink() const
{
    return tm_->metaObject()->indexOfMethod("relink(qulonglong,QString)") >= 0;
}

bool AppController::relink(qulonglong id, const QString &url)
{
    const QString link = url.trimmed();
    if (link.isEmpty() || !canRelink())
        return false;
    bool ok = false;
    QMetaObject::invokeMethod(tm_, "relink", Qt::DirectConnection, qReturnArg(ok), id, link);
    log(TaskId{id}, ok ? tr("更换链接：%1").arg(link) : tr("更换链接失败：%1").arg(link));
    return ok;
}

void AppController::openFolder(qulonglong id)
{
    if (const auto t = tm_->task(TaskId{id}))
        QDesktopServices::openUrl(QUrl::fromLocalFile(t->spec.saveDir));
}

QString AppController::openFile(qulonglong id)
{
    const auto t = tm_->task(TaskId{id});
    if (!t)
        return {};
    const QString target = openTargetOf(*t);
    if (!demo_)
        QDesktopServices::openUrl(QUrl::fromLocalFile(target));
    return target;
}

void AppController::copyLinks(const QVariantList &ids)
{
    QStringList links;
    for (const auto &v : ids)
        if (const auto t = tm_->task(idOf(v)))
            links.append(t->spec.source);
    lastClip_ = links.join(QLatin1Char('\n'));
    QGuiApplication::clipboard()->setText(lastClip_);
}

int AppController::exportTxt(const QVariantList &ids, const QString &path)
{
    const QString file = path.startsWith(QLatin1String("file:")) ? QUrl(path).toLocalFile() : path;
    QSaveFile out(file);
    out.setDirectWriteFallback(true);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text))
        return -1;
    QTextStream ts(&out);
    int n = 0;
    for (const auto &v : ids)
        if (const auto t = tm_->task(idOf(v))) {
            ts << exportLine(*t) << '\n';
            ++n;
        }
    ts.flush();
    return out.commit() ? n : -1;
}

QString AppController::defaultExportPath() const
{
    return settings_->value(QStringLiteral("download/dir")).toString() + QStringLiteral("/hxidm-tasks.txt");
}

void AppController::setQueue(const QString &name, int maxActive, const QString &startCron, const QString &stopCron)
{
    QueueConfig q;
    for (const auto &existing : tm_->queues())
        if (existing.name == name)
            q = existing;
    q.name = name;
    q.maxActive = qMax(1, maxActive);
    q.scheduleCron = startCron;
    q.stopCron = stopCron;
    tm_->setQueue(q);
    model_.refreshWaitReasons();
    emit queuesChanged();
}

QStringList AppController::taskLog(qulonglong id) const
{
    return logs_.value(id);
}

QVariant AppController::setting(const QString &key, const QVariant &fallback) const
{
    return settings_->value(key, fallback);
}

void AppController::setSetting(const QString &key, const QVariant &value)
{
    settings_->setValue(key, value);
}

void AppController::sampleSpeed()
{
    qint64 down = 0, up = 0;
    int active = 0;
    for (const auto &t : tm_->tasks()) {
        down += t.progress.downSpeed;
        up += t.progress.upSpeed;
        active += t.state == TaskState::Downloading || t.state == TaskState::Seeding;
    }
    down_ = double(down);
    up_ = double(up);
    active_ = active;
    downHistory_.append(down_);
    upHistory_.append(up_);
    while (downHistory_.size() > kHistory) {
        downHistory_.removeFirst();
        upHistory_.removeFirst();
    }
    emit speedSampled();
}

void AppController::setSampling(bool on)
{
    samplingAllowed_ = on;
    updateSampler();
}

void AppController::log(TaskId id, const QString &line)
{
    auto &l = logs_[id.value];
    l.append(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")) + QStringLiteral("  ") + line);
    if (l.size() > 200)
        l.removeFirst();
    emit logChanged(id.value);
}

void AppController::onEvent(const TaskEvent &e)
{
    const QString name = displayNameOf(e.task);
    switch (e.kind) {
    case TaskEvent::Kind::Added: log(e.task.id, tr("已添加：%1").arg(e.task.spec.source)); break;
    case TaskEvent::Kind::Started: log(e.task.id, tr("开始下载")); break;
    case TaskEvent::Kind::Paused: log(e.task.id, tr("已暂停")); break;
    case TaskEvent::Kind::Completed:
        log(e.task.id, tr("下载完成"));
        emit taskFinished(name, true, {});
        break;
    case TaskEvent::Kind::Failed:
        log(e.task.id, tr("失败：%1").arg(e.task.error.message));
        emit taskFinished(name, false, e.task.error.message);
        suggestAction(e.task.id);
        break;
    case TaskEvent::Kind::Removed: logs_.remove(e.task.id.value); break;
    }
}

} // namespace hxidm::app
