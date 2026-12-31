// HX-IDM on HX-Island (灵动岛): an org.hx.Island1.Provider on the session bus plus one-shot completion cards.
// Linux only; elsewhere registerOnBus() returns false and nothing else happens. Contract: docs/island.md.
//   auto island = std::make_unique<island::IslandProvider>(tasks);
//   island->setEnabled(settings.get<bool>("island/enabled", true));   // registers on the bus when on
//   connect(island.get(), &IslandProvider::showRequested, app, &App::showWindow);
#pragma once

#include <hxidm/services.h>

#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QTimer>
#include <QUrl>
#include <functional>

namespace hxidm::island {

inline constexpr auto kServiceName = "org.hx.Island1.Provider.hxidm";
inline constexpr auto kObjectPath = "/org/hx/Island1/Provider";
inline constexpr auto kSettingEnabled = "island/enabled";                 // default true
inline constexpr auto kSettingNotifyOnComplete = "island/notifyOnComplete"; // default true

class IslandProvider : public QObject {
    Q_OBJECT
public:
    explicit IslandProvider(TaskManager &tasks, QObject *parent = nullptr);
    ~IslandProvider() override;

    bool registerOnBus();          // claims kServiceName; false when off-Linux or the bus refuses
    void unregisterFromBus();
    bool isRegistered() const { return m_registered; }

    void setEnabled(bool on);      // on: registerOnBus(); off: leave the bus, so the island drops our cards
    bool isEnabled() const { return m_enabled; }
    void setNotifyOnComplete(bool on) { m_notifyOnComplete = on; }

    // What Cards() / Activate() on the bus do.
    QString cardsJson() const;
    void activate(const QString &cardId, const QString &actionId);

    // How completion cards open files; default QDesktopServices::openUrl.
    void setUrlOpener(std::function<void(const QUrl &)> opener) { m_open = std::move(opener); }

    static constexpr int kChangedIntervalMs = 1000;   // at most one Changed per second for speed-only updates
    static constexpr int kCompletionTtlMs = 8000;

signals:
    void changed();                // mirrored as the D-Bus signal Changed()
    void showRequested();          // "open": the app shows (or re-creates) its window

private slots:
    void onIslandActivated(const QString &cardId, const QString &actionId);

private:
    struct Pushed {
        QString path;
        qint64 at = 0;
    };

    void onTaskChanged(TaskId id);
    void onTaskRemoved(TaskId id);
    void onEvent(const TaskEvent &e);
    void evaluate();               // emit changed() iff the cards differ from the last emitted ones
    void scheduleSpeedUpdate();
    bool anyTransferring() const;
    void pushCompletion(const TaskSnapshot &task);

    TaskManager &m_tasks;
    QHash<TaskId, TaskState> m_states;
    QJsonArray m_lastCards;
    QElapsedTimer m_sinceChanged;
    QTimer m_speedTimer;           // single-shot, armed only while transfers report speed
    qint64 m_updatedAt = 0;
    QHash<QString, Pushed> m_pushed;   // island card id -> completed output
    std::function<void(const QUrl &)> m_open;
    bool m_enabled = true;
    bool m_registered = false;
    bool m_notifyOnComplete = true;
};

} // namespace hxidm::island
