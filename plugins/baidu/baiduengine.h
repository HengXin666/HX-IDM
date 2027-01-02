// Engine "plugin.baidu" (also a Hook: a removed task's temporary save folder is deleted when auto-clean is on):
// takes pan.baidu.com share links (score 100, above http's 10), runs each as a BaiduJob, previews a share (inspect:
// title, top-level count, needs 提取码? needs login?) and offers task actions:
//   passcode  输入提取码       a share that failed for its code; stores it in the ledger, task restarts
//   cleanup   清理网盘残留     deletes the ledger's temporary save folder if it is still in the drive
#pragma once

#include "baiducommon.h"

#include <ledger.h>

#include <hxidm/plugin.h>

#include <QObject>

namespace hxidm::baidu {

class BaiduEngine final : public QObject, public Engine, public Hook {
    Q_OBJECT
public:
    explicit BaiduEngine(QObject *parent = nullptr);

    void setSettings(const Settings &s) { m_settings = s; }
    const Settings &settings() const { return m_settings; }

    QString id() const override { return QStringLiteral("plugin.baidu"); }
    QStringList schemes() const override { return {QStringLiteral("https"), QStringLiteral("http")}; }
    int score(const TaskSpec &spec) const override;
    std::unique_ptr<Job> createJob(const JobContext &ctx) override;
    QFuture<SourceInfo> inspect(const TaskSpec &spec) override;
    QList<TaskAction> actions(const TaskSnapshot &task) const override;
    QFuture<TaskActionResult> runAction(const TaskSnapshot &task, const QString &actionId,
                                        const QVariantMap &args) override;
    void onEvent(const TaskEvent &event) override;

    static Upstream panUpstream();
    QFuture<UpstreamStatus> probePan();   // one account call with the current cookie; none = NeedsLogin, no request

private:
    bool mine(const QString &source) const { return parseShareLink(QUrl(source)).has_value(); }
    quark::Ledger ledgerOf(const TaskSnapshot &task) const;
    void cleanup(quark::Ledger ledger, std::function<void(TaskActionResult)> done);

    Settings m_settings;
};

} // namespace hxidm::baidu
