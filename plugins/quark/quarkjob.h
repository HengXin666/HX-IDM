// One Quark / UC share task. Direct path first (Settings::directLink): 解析 (token + detail, walk the share's folders)
// -> for each file 取直链 from the share itself (no save) + 下载 through the http engine. When the share refuses a
// direct link for a reason saving gets around (guest size limit 23018, login, other refusal), it falls back:
// the files already downloaded stay done, the top-level items that still have missing files are saved.
// Save path: 转存 (save top-level items into the save folder, recording save_as_top_fids in the ledger) -> for each
// file 取直链 + 下载 -> 清理 (delete only the saved roots whose files all arrived). A failed file keeps its root in
// the drive; the task fails and offers 清理网盘残留. Resume (pause, retry, app restart) continues from the ledger:
// nothing is saved twice, nothing downloaded is fetched again.
#pragma once

#include "ledger.h"
#include "quarkapi.h"

#include <hxidm/engine.h>

namespace hxidm::quark {

class QuarkJob final : public Job {
    Q_OBJECT
public:
    QuarkJob(const JobContext &ctx, Settings settings);
    ~QuarkJob() override;

    void start() override;
    void pause() override;
    void cancel(bool deleteFiles) override;
    TaskProgress progress() const override;
    QList<FileEntry> files() const override;
    void setMaxConnections(int n) override;
    QByteArray saveState() const override;

private:
    enum class Step : std::uint8_t { Begin, Token, Detail, DirectList, Folder, Save, Expand, NextFile, Link, Cleanup, Finished };

    void go(Step step);
    void run();
    void begin();
    void doToken();
    void doDetail();
    void doDirectList();
    void directWalk();
    void fallBack(const Error &why);
    void planSave();
    void doFolder();
    void doSave(int group);
    void doExpand();
    void walk();
    void doNextFile();
    void doLink();
    void startChild(const QString &url);
    void onChildFinished();
    void onChildFailed(const TaskError &error);
    void dropChild();
    void doCleanup();
    void finish(const QString &cleanupError);
    void fail(const Error &error);
    bool handled(const Error &error);   // true (and failed) when error is set
    void setStage(const QString &stage);
    void chooseFolder();
    void store();
    int pendingCount() const;

    JobContext m_ctx;
    Settings m_settings;
    Ledger m_ledger;
    std::unique_ptr<Api> m_api;
    QString m_pwdId;
    QString m_stoken;
    QString m_folderFid;
    QList<ShareItem> m_top;                 // the share's top-level items, this run
    QList<QList<ShareItem>> m_groups;
    struct ShareWalk { QString fid; QString topFid; QStringList parts; int depth; };
    QList<ShareWalk> m_shareWalk;
    QList<LedgerFile> m_listed;             // direct listing in progress; the ledger gets it whole
    struct WalkEntry { QString fid; QString rootFid; QStringList parts; int depth; };
    QList<WalkEntry> m_walk;
    Step m_step = Step::Begin;
    bool m_paused = false;
    bool m_busy = false;
    bool m_cancelled = false;
    QString m_stage;
    int m_current = -1;
    int m_attempt = 0;
    QByteArray m_childResume;
    std::unique_ptr<Job> m_child;
    int m_maxConnections = 0;
};

} // namespace hxidm::quark
