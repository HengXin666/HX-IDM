// One 百度网盘 share task. 解析: account (bdstoken, login check) -> verify the 提取码 -> list the share (subfolders too).
// No-save path first (Settings::directLink): for each file sign + /api/sharedownload -> dlink -> 下载 through the
// http engine. When the share refuses (captcha / too large / any other non-login, non-share refusal) it falls back:
// files already downloaded stay done, the top-level items still missing files are saved.
// Save path: 转存 into a fresh temporary folder under Settings::saveFolder (recorded in the ledger as soon as it
// exists) -> list it -> for each file dlink (UA pan.baidu.com, valid ~8 h, fetched right before its download) ->
// 下载 -> 清理 (delete that folder once every file arrived). A failed file keeps the folder; the task fails and
// offers 清理网盘残留. Resume (pause, retry, restart) continues from the ledger: nothing is saved twice.
#pragma once

#include "baiduapi.h"

#include <ledger.h>

#include <hxidm/engine.h>

namespace hxidm::baidu {

using quark::FileStatus;
using quark::Ledger;
using quark::LedgerFile;
using quark::Mode;

class BaiduJob final : public Job {
    Q_OBJECT
public:
    BaiduJob(const JobContext &ctx, Settings settings);
    ~BaiduJob() override;

    void start() override;
    void pause() override;
    void cancel(bool deleteFiles) override;
    TaskProgress progress() const override;
    QList<FileEntry> files() const override;
    void setMaxConnections(int n) override;
    QByteArray saveState() const override;

private:
    enum class Step : std::uint8_t { Begin, Account, Verify, List, DirectList, Folder, Save, Expand, NextFile, Link, Cleanup, Finished };

    void go(Step step);
    void run();
    void begin();
    void doAccount();
    void doVerify();
    void doList();
    void doDirectList();
    void directWalk();
    void fallBack();
    void doFolder();
    void doSave();
    void doExpand();
    void expandWalk();
    void doNextFile();
    void doLink();
    void directLink(const LedgerFile &file);
    void startChild(const QString &url);
    void onChildFinished();
    void onChildFailed(const TaskError &error);
    void dropChild();
    void doCleanup();
    void finish(const QString &cleanupError);
    void fail(const Error &error);
    bool handled(const Error &error);
    void chooseFolder();
    void store() { m_ledger.store(); }

    JobContext m_ctx;
    Settings m_settings;
    Ledger m_ledger;
    std::unique_ptr<Api> m_api;
    ShareLink m_link;
    Account m_account;
    QString m_shareId;
    QString m_uk;
    QList<Item> m_top;
    std::optional<Sign> m_sign;             // fetched once per run for the no-save path
    QString m_jsToken;
    struct Walk { QString path; QString topId; QStringList parts; int depth; };
    QList<Walk> m_walk;
    QList<LedgerFile> m_listed;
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

} // namespace hxidm::baidu
