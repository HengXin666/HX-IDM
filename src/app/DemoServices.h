// In-process stand-ins for the core's Registry and Bandwidth, used by DemoTaskManager (--demo), plus a demo
// resolver that previews sizes and torrent file lists so the new-download dialog has something to show.
#pragma once

#include <hxidm/services.h>

namespace hxidm::app {

class DemoBandwidth final : public Bandwidth {
public:
    void setGlobalLimit(qint64 down, qint64 up) override { down_ = down; up_ = up; }
    void setTaskLimit(TaskId, qint64) override {}
    qint64 acquire(TaskId, qint64 want) override { return want; }
    std::chrono::milliseconds retryAfter(TaskId) const override { return std::chrono::milliseconds(0); }
    std::pair<qint64, qint64> globalLimit() const override { return {down_, up_}; }
    qint64 taskLimit(TaskId) const override { return 0; }
    qint64 downLimit() const { return down_; }
private:
    qint64 down_ = 0, up_ = 0;
};

class DemoRegistry final : public Registry {
public:
    void addEngine(Engine *e) override { engines_.append(e); }
    void addResolver(Resolver *r) override { resolvers_.append(r); }
    void addAccelerator(Accelerator *a) override { accelerators_.append(a); }
    void addHook(Hook *h) override { hooks_.append(h); }
    Engine *engineFor(const TaskSpec &) const override { return nullptr; }
    QList<Resolver *> resolversFor(const QUrl &url) const override;
    QList<Accelerator *> acceleratorsFor(const TaskSpec &) const override { return {}; }
    QList<Hook *> hooks() const override { return hooks_; }
    QList<Engine *> engines() const override { return engines_; }
private:
    QList<Engine *> engines_;
    QList<Resolver *> resolvers_;
    QList<Accelerator *> accelerators_;
    QList<Hook *> hooks_;
};

// Answers every http(s) / magnet / .torrent source with a plausible name and size (stable per url).
class DemoResolver final : public Resolver {
public:
    QString id() const override { return QStringLiteral("demo.preview"); }
    QString name() const override { return QStringLiteral("演示解析"); }
    bool matches(const QUrl &url) const override;
    QFuture<ResolveResult> resolve(const QUrl &url, const QHash<QString, QString> &headers) override;
    static QList<ResolvedItem> torrentFiles(const QString &title);
};

} // namespace hxidm::app
