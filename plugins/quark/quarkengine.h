// Engine "plugin.quark" (also a Hook: a removed task's leftovers are deleted when auto-clean is on): takes https://pan.quark.cn/s/… links (score 100, above http's 10), runs each as a
// QuarkJob, previews a share (inspect: title, top-level count, needs 提取码?) and offers task actions:
//   passcode  输入提取码       a share that failed for its code; stores it in the ledger, task restarts
//   cleanup   清理网盘残留     deletes the ledger's saved roots that are still in the drive
//   unpack    命名并解压       renames the share folder and runs quark-unpack.py (unpack.h)
#pragma once

#include "ledger.h"

#include <hxidm/plugin.h>

#include <QObject>

namespace hxidm::quark {

class QuarkEngine final : public QObject, public Engine, public Hook {
    Q_OBJECT
public:
    explicit QuarkEngine(QObject *parent = nullptr);

    void setSettings(const Settings &s) { m_settings = s; }
    const Settings &settings() const { return m_settings; }

    QString id() const override { return QString::fromLatin1(kEngineId); }
    QStringList schemes() const override { return {QStringLiteral("https"), QStringLiteral("http")}; }
    int score(const TaskSpec &spec) const override;
    std::unique_ptr<Job> createJob(const JobContext &ctx) override;
    QFuture<SourceInfo> inspect(const TaskSpec &spec) override;
    QList<TaskAction> actions(const TaskSnapshot &task) const override;
    QFuture<TaskActionResult> runAction(const TaskSnapshot &task, const QString &actionId,
                                        const QVariantMap &args) override;
    void onEvent(const TaskEvent &event) override;

    // The upstream the plugin declares (ARCHITECTURE §4.1): drive.quark.cn/1/clouddrive with the user's login.
    static Upstream driveUpstream();
    // Its health: one root listing with the current cookie. No cookie found = NeedsLogin without a request.
    QFuture<UpstreamStatus> probeDrive();

private:
    Ledger ledgerOf(const TaskSnapshot &task) const;
    void cleanup(Ledger ledger, std::function<void(TaskActionResult)> done);

    Settings m_settings;
};

} // namespace hxidm::quark
