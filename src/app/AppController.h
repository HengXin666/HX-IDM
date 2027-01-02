// AppController: everything QML asks of the app, as Q_INVOKABLEs over the TaskManager contract, plus the models
// it reads (tasks, filtered, plugins, upstreams), the global speed history for the graph, the clipboard watch and settings.
//   AppController app(taskManager, settings);  engine.rootContext()->setContextProperty("app", &app);
//   QML: app.add(text, dir, queue, { maxConnections: 8 }); app.pause(ids); app.exportTxt(ids, path)
// Ids cross into QML as numbers (qulonglong); lists of ids as arrays.
#pragma once

#include "AppSettings.h"
#include "BrowserModel.h"
#include "PluginListModel.h"
#include "RssBridge.h"
#include "TaskFilterModel.h"
#include "TaskListModel.h"
#include "UpstreamListModel.h"

#include <QTimer>
#include <functional>

namespace hxidm::app {

class AppController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *tasks READ tasks CONSTANT)
    Q_PROPERTY(QObject *filtered READ filtered CONSTANT)
    Q_PROPERTY(QObject *plugins READ plugins CONSTANT)
    Q_PROPERTY(QObject *rss READ rss CONSTANT)
    Q_PROPERTY(QObject *upstreams READ upstreams CONSTANT)
    Q_PROPERTY(QObject *browser READ browser CONSTANT)
    Q_PROPERTY(QVariantList downHistory READ downHistory NOTIFY speedSampled)
    Q_PROPERTY(QVariantList upHistory READ upHistory NOTIFY speedSampled)
    Q_PROPERTY(double downSpeed READ downSpeed NOTIFY speedSampled)
    Q_PROPERTY(double upSpeed READ upSpeed NOTIFY speedSampled)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY speedSampled)
    Q_PROPERTY(QVariantList queues READ queues NOTIFY queuesChanged)
    Q_PROPERTY(bool clipboardWatch READ clipboardWatch WRITE setClipboardWatch NOTIFY clipboardWatchChanged)
    Q_PROPERTY(bool demo READ demo CONSTANT)
    Q_PROPERTY(bool canRelink READ canRelink CONSTANT)
    Q_PROPERTY(QString executablePath READ executablePath CONSTANT)   // absolute (native host manifests need it)
public:
    static constexpr int kHistory = 60;   // one sample a second

    AppController(TaskManager *tasks, AppSettings *settings, bool demo, QObject *parent = nullptr);

    QObject *tasks() { return &model_; }
    QObject *filtered() { return &filter_; }
    QObject *plugins() { return &plugins_; }
    PluginListModel &pluginList() { return plugins_; }
    QObject *rss() { return &rss_; }
    QObject *upstreams() { return &upstreams_; }
    QObject *browser() { return &browser_; }
    BrowserModel &browserModel() { return browser_; }
    UpstreamListModel &upstreamList() { return upstreams_; }
    void setRss(rss::RssService *service) { rss_.setService(service); }
    QVariantList downHistory() const { return downHistory_; }
    QVariantList upHistory() const { return upHistory_; }
    double downSpeed() const { return down_; }
    double upSpeed() const { return up_; }
    int activeCount() const { return active_; }
    QVariantList queues() const;
    bool clipboardWatch() const { return clipboardWatch_; }
    void setClipboardWatch(bool on);
    bool demo() const { return demo_; }
    QList<TaskSnapshot> snapshots() const { return tm_->tasks(); }
    QString linkOnClipboard() const;   // the clipboard text when it is a link, else empty
    bool canRelink() const;
    static QString executablePath();

    // One task per non-empty line ("url" or "url out=name"); returns the new ids. options.wantedByLine is a list in
    // line order (non-empty, non-comment lines, as preview orders them): for a line the preview showed as multi-file,
    // the file indices to download (all of them when the user changed nothing); it reaches core as
    // spec.options.wantedFiles, which core applies itself. A null / missing entry adds the line as is: every file
    // downloads. options.startPaused: each task is paused right after add (QML need not pause it again).
    Q_INVOKABLE QVariantList add(const QString &batch, const QString &dir, const QString &queue,
                                 const QVariantMap &options);
    // Resolves names / sizes / torrent files of each line without adding anything: previewItemReady(index, item) as
    // each line resolves, previewReady(items) once all have. item: { source, name, size, files[], error, resumable
    // (only when the resolver says: true / false) }.
    Q_INVOKABLE void preview(const QString &batch);
    Q_INVOKABLE void pause(const QVariantList &ids);
    Q_INVOKABLE void resume(const QVariantList &ids);
    Q_INVOKABLE void remove(const QVariantList &ids, bool deleteFiles);
    Q_INVOKABLE void pauseAll();
    Q_INVOKABLE void startAll();
    Q_INVOKABLE void resolveSelection(qulonglong id, const QVariantList &wantedIndices);
    Q_INVOKABLE void setFileWanted(qulonglong id, int index, bool wanted);
    Q_INVOKABLE void moveToQueue(const QVariantList &ids, const QString &queue);
    Q_INVOKABLE void addMirror(const QVariantList &ids, const QString &url);
    // 更换链接: the task's source becomes url and it resumes, keeping the bytes it has when the new link serves the
    // same file (core / engine check size and ETag). Needs the task manager's Q_INVOKABLE
    // bool relink(qulonglong id, QString url) (demo has it); false when it is missing or refuses (canRelink says).
    Q_INVOKABLE bool relink(qulonglong id, const QString &url);
    Q_INVOKABLE void openFolder(qulonglong id);
    // A finished single file opens with its app; a multi-file task (or an unfinished one) opens its folder.
    // Returns the path it opened (nothing is launched in demo mode).
    Q_INVOKABLE QString openFile(qulonglong id);
    Q_INVOKABLE void copyLinks(const QVariantList &ids);
    Q_INVOKABLE int exportTxt(const QVariantList &ids, const QString &path);
    Q_INVOKABLE QString defaultExportPath() const;
    Q_INVOKABLE void setQueue(const QString &name, int maxActive, const QString &startCron, const QString &stopCron);
    Q_INVOKABLE QStringList taskLog(qulonglong id) const;
    void addTaskNote(qulonglong id, const QString &line) { log(TaskId{id}, line); }   // a plugin's line (解压中 ...)

    // Site plugins (AppControllerActions.cpp). A share blob pasted or copied becomes its links; a preview line that
    // needs an extraction code says needsPasscode, and withPasscode puts the code on those lines before add().
    Q_INVOKABLE QString normalizeLinks(const QString &text) const;
    Q_INVOKABLE QString withPasscode(const QString &batch, const QString &passcode, const QStringList &sources) const;
    // [{ id, label, hint, suggested, fields: [{ key, title, value, secret }] }] the task's engine offers now.
    Q_INVOKABLE QVariantList taskActions(qulonglong id) const;
    // Runs one; answers with taskActionDone and restarts the task when the action asks for it.
    Q_INVOKABLE void runTaskAction(qulonglong id, const QString &actionId, const QVariantMap &args);

    Q_INVOKABLE QVariant setting(const QString &key, const QVariant &fallback = {}) const;
    Q_INVOKABLE void setSetting(const QString &key, const QVariant &value);

    void sampleSpeed();
    void setSampling(bool on);   // off for screenshot runs: the graph keeps the history it has
    // Someone shows the speed (a visible window, the tray tooltip). The 1 Hz sampler runs only while someone does
    // and a task moves data; otherwise it is stopped and the last sample reads zero.
    void setSpeedShown(bool shown);
    bool isSampling() const { return sampler_.isActive(); }

signals:
    void speedSampled();
    void queuesChanged();
    void clipboardWatchChanged();
    void clipboardLink(const QString &text);
    void previewReady(const QVariantList &items);
    void tasksChanged();   // a task was added, removed or changed state (not on progress)
    void previewItemReady(int index, const QVariantMap &item);
    void taskFinished(const QString &name, bool ok, const QString &message);
    void logChanged(qulonglong id);
    void settingChanged(const QString &key, const QVariant &value);
    void taskActionDone(qulonglong id, const QString &actionId, bool ok, const QString &message);
    void actionSuggested(qulonglong id, const QVariantMap &action);   // a failed task that only needs an answer

private:
    void applySetting(const QString &key, const QVariant &value);
    void onEvent(const TaskEvent &e);
    void log(TaskId id, const QString &line);
    void onClipboard();
    void updateSampler();
    Engine *engineOf(const TaskSnapshot &t) const;
    void inspectLine(const QString &source, bool hasOutName, std::function<void(QVariantMap)> done);
    void suggestAction(TaskId id);

    TaskManager *tm_;
    AppSettings *settings_;
    bool demo_;
    TaskListModel model_;
    TaskFilterModel filter_;
    PluginListModel plugins_;
    UpstreamListModel upstreams_;
    RssBridge rss_;
    BrowserModel browser_;
    QTimer sampler_;
    bool samplingAllowed_ = true;
    bool speedShown_ = true;
    QVariantList downHistory_, upHistory_;
    double down_ = 0, up_ = 0;
    int active_ = 0;
    bool clipboardWatch_ = false;
    QString lastClip_;
    int previewGen_ = 0;
    QHash<quint64, QStringList> logs_;
    QHash<quint64, TaskState> lastState_;
};

} // namespace hxidm::app
