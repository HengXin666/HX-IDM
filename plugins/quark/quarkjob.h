// One Quark share task: 解析 (token + detail) -> 转存 (save top-level items into the save folder, recording
// save_as_top_fids in the ledger) -> for each file 取直链 + 下载 through the http engine -> 清理 (delete only the
// saved roots whose files all arrived). A failed file keeps its root in the drive; the task fails and offers
// 清理网盘残留. Resume (pause, retry, app restart) continues from the ledger: nothing is saved twice.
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
    enum class Step : std::uint8_t { Begin, Token, Detail, Folder, Save, Expand, NextFile, Link, Cleanup, Finished };

    void go(Step step);
    void run();
    void begin();
    void doToken();
    void doDetail();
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
    QList<QList<ShareItem>> m_groups;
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
