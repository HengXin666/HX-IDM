#include "island.h"

#include "cards.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <algorithm>

#ifdef HXIDM_ISLAND_DBUS
#include "dbusadaptor.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif

Q_LOGGING_CATEGORY(lcIsland, "hxidm.island")

namespace hxidm::island {

namespace {

constexpr auto kIslandService = "org.hx.Island1";
constexpr auto kIslandPath = "/org/hx/Island1";
constexpr auto kIslandInterface = "org.hx.Island1";

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

} // namespace

IslandProvider::IslandProvider(TaskManager &tasks, QObject *parent)
    : QObject(parent), m_tasks(tasks), m_open([](const QUrl &u) { QDesktopServices::openUrl(u); })
{
    m_clock.start();
    for (const TaskSnapshot &t : m_tasks.tasks()) {
        m_states.insert(t.id, t.state);
        if (t.state == TaskState::Selecting)   // waiting since before we started: no grace left
            m_selectingSince.insert(t.id, -qint64(kPreselectedGraceMs));
    }
    m_lastCards = buildCards(m_tasks.tasks());
    m_updatedAt = nowMs();
    m_sinceChanged.start();
    m_speedTimer.setSingleShot(true);
    connect(&m_speedTimer, &QTimer::timeout, this, &IslandProvider::evaluate);
    m_selectTimer.setSingleShot(true);
    connect(&m_selectTimer, &QTimer::timeout, this, &IslandProvider::evaluate);
    connect(&m_tasks, &TaskManager::taskAdded, this, &IslandProvider::onTaskChanged);
    connect(&m_tasks, &TaskManager::taskChanged, this, &IslandProvider::onTaskChanged);
    connect(&m_tasks, &TaskManager::taskRemoved, this, &IslandProvider::onTaskRemoved);
    connect(&m_tasks, &TaskManager::event, this, &IslandProvider::onEvent);
#ifdef HXIDM_ISLAND_DBUS
    new ProviderAdaptor(this);
#endif
}

IslandProvider::~IslandProvider() { unregisterFromBus(); }

bool IslandProvider::registerOnBus()
{
#ifdef HXIDM_ISLAND_DBUS
    if (m_registered)
        return true;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    if (!bus.registerObject(QLatin1String(kObjectPath), this, QDBusConnection::ExportAdaptors))
        return false;
    if (!bus.registerService(QLatin1String(kServiceName))) {
        qCWarning(lcIsland) << "cannot claim" << kServiceName << bus.lastError().message();
        bus.unregisterObject(QLatin1String(kObjectPath));
        return false;
    }
    bus.connect(QLatin1String(kIslandService), QLatin1String(kIslandPath), QLatin1String(kIslandInterface),
                QStringLiteral("Activated"), this, SLOT(onIslandActivated(QString, QString)));
    m_registered = true;
    return true;
#else
    return false;
#endif
}

void IslandProvider::unregisterFromBus()
{
#ifdef HXIDM_ISLAND_DBUS
    if (!m_registered)
        return;
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.disconnect(QLatin1String(kIslandService), QLatin1String(kIslandPath), QLatin1String(kIslandInterface),
                   QStringLiteral("Activated"), this, SLOT(onIslandActivated(QString, QString)));
    bus.unregisterService(QLatin1String(kServiceName));
    bus.unregisterObject(QLatin1String(kObjectPath));
    m_registered = false;
#endif
}

void IslandProvider::setEnabled(bool on)
{
    m_enabled = on;
    if (on)
        registerOnBus();
    else
        unregisterFromBus();
}

QString IslandProvider::cardsJson() const
{
    if (!m_enabled)
        return QStringLiteral("[]");
    const QList<TaskSnapshot> tasks = m_tasks.tasks();
    QJsonArray cards = buildCards(tasks, quietSelecting(tasks, nullptr));
    for (auto it = cards.begin(); it != cards.end(); ++it) {
        QJsonObject c = it->toObject();
        c[QStringLiteral("updatedAt")] = m_updatedAt;
        *it = c;
    }
    return QString::fromUtf8(QJsonDocument(cards).toJson(QJsonDocument::Compact));
}

void IslandProvider::activate(const QString &cardId, const QString &actionId)
{
    if (actionId == QLatin1String("pause_all")) {
        m_tasks.pauseAll();
    } else if (actionId == QLatin1String("retry")) {
        for (const TaskSnapshot &t : m_tasks.tasks())
            if (t.state == TaskState::Failed)
                m_tasks.start(t.id);
    } else if (actionId == QLatin1String("open")) {
        emit showRequested();
    } else {
        qCDebug(lcIsland) << "unknown action" << cardId << actionId;
    }
}

void IslandProvider::onTaskChanged(TaskId id)
{
    const auto t = m_tasks.task(id);
    if (!t)
        return onTaskRemoved(id);
    const auto prev = m_states.constFind(id);
    if (prev == m_states.constEnd() || *prev != t->state) {
        m_states.insert(id, t->state);
        trackSelecting(*t);
        evaluate();
    } else if (isTransferring(t->state) || (t->state == TaskState::Seeding && anyTransferring())) {
        scheduleSpeedUpdate();   // seeding alone shows no card, so it never wakes us
    }
}

bool IslandProvider::anyTransferring() const
{
    return std::any_of(m_states.cbegin(), m_states.cend(), isTransferring);
}

void IslandProvider::onTaskRemoved(TaskId id)
{
    m_selectingSince.remove(id);
    if (m_states.remove(id))
        evaluate();
}

void IslandProvider::trackSelecting(const TaskSnapshot &t)
{
    if (t.state != TaskState::Selecting)
        m_selectingSince.remove(t.id);
    else if (!m_selectingSince.contains(t.id))
        m_selectingSince.insert(t.id, m_clock.elapsed());
}

QSet<TaskId> IslandProvider::quietSelecting(const QList<TaskSnapshot> &tasks, qint64 *nextDue) const
{
    const qint64 now = m_clock.elapsed();
    QSet<TaskId> quiet;
    for (const TaskSnapshot &t : tasks) {
        const auto since = m_selectingSince.constFind(t.id);
        if (t.state != TaskState::Selecting || since == m_selectingSince.constEnd())
            continue;
        const qint64 left = *since + (preselected(t) ? m_preselectedGraceMs : m_selectGraceMs) - now;
        if (left > 0) {
            quiet.insert(t.id);
            if (nextDue)
                *nextDue = *nextDue < 0 ? left : std::min(*nextDue, left);
        }
    }
    return quiet;
}

void IslandProvider::scheduleSpeedUpdate()
{
    if (m_speedTimer.isActive())
        return;
    m_speedTimer.start(int(std::max<qint64>(0, kChangedIntervalMs - m_sinceChanged.elapsed())));
}

void IslandProvider::evaluate()
{
    m_speedTimer.stop();
    const QList<TaskSnapshot> tasks = m_tasks.tasks();
    qint64 nextDue = -1;
    const QJsonArray cards = buildCards(tasks, quietSelecting(tasks, &nextDue));
    if (nextDue >= 0)
        m_selectTimer.start(int(nextDue));
    else
        m_selectTimer.stop();
    if (cards == m_lastCards)
        return;
    m_lastCards = cards;
    m_updatedAt = nowMs();
    m_sinceChanged.restart();
    if (m_enabled)
        emit changed();
}

void IslandProvider::onEvent(const TaskEvent &e)
{
    if (e.kind == TaskEvent::Kind::Completed && m_enabled && m_notifyOnComplete)
        pushCompletion(e.task);
}

void IslandProvider::pushCompletion(const TaskSnapshot &task)
{
#ifdef HXIDM_ISLAND_DBUS
    const qint64 now = nowMs();
    for (auto it = m_pushed.begin(); it != m_pushed.end();)   // the island dropped these after their ttl
        it = now - it->at > 4 * kCompletionTtlMs ? m_pushed.erase(it) : std::next(it);
    QDBusMessage call = QDBusMessage::createMethodCall(QLatin1String(kIslandService), QLatin1String(kIslandPath),
                                                       QLatin1String(kIslandInterface), QStringLiteral("Push"));
    call.setAutoStartService(false);
    call << QString::fromUtf8(QJsonDocument(completionCard(task, kCompletionTtlMs)).toJson(QJsonDocument::Compact));
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    const QString path = outputPath(task);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, path](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusPendingReply<QString> reply = *w;
        if (reply.isError())   // no island running: skip silently
            return;
        m_pushed.insert(reply.value(), {path, nowMs()});
    });
#else
    Q_UNUSED(task)
#endif
}

void IslandProvider::onIslandActivated(const QString &cardId, const QString &actionId)
{
    const auto it = m_pushed.constFind(cardId);
    if (it == m_pushed.constEnd())
        return;
    const QFileInfo out(it->path);
    m_pushed.erase(it);
    if (actionId == QLatin1String("open_folder"))
        m_open(QUrl::fromLocalFile(out.isDir() ? out.absoluteFilePath() : out.absolutePath()));
    else if (actionId == QLatin1String("open_file"))
        m_open(QUrl::fromLocalFile(out.absoluteFilePath()));
}

} // namespace hxidm::island
