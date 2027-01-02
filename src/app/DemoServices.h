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
    void addCookieSource(CookieSource *c) override { cookies_.append(c); }
    QList<CookieSource *> cookieSources() const override { return cookies_; }
private:
    QList<CookieSource *> cookies_;
    QList<Engine *> engines_;
    QList<Resolver *> resolvers_;
    QList<Accelerator *> accelerators_;
    QList<Hook *> hooks_;
};

// Answers every http(s) / magnet / .torrent source with a name and size (stable per url). The demo's tasks take their
// files and sizes from the same catalogue, so the new-download preview and the task it becomes always agree.
// Answers arrive after a short delay (metadata / probe time), so the dialog shows its 获取中 state.
class DemoResolver final : public Resolver {
public:
    QString id() const override { return QStringLiteral("demo.preview"); }
    QString name() const override { return QStringLiteral("演示解析"); }
    bool matches(const QUrl &url) const override;
    QFuture<ResolveResult> resolve(const QUrl &url, const QHash<QString, QString> &headers) override;
    // Torrent files for a magnet / .torrent source (by info-hash, then by name) or a bare title; titled
    // "<torrent name>/<file>". Known demo torrents have their real file lists; any other gets its own sizes.
    static QList<ResolvedItem> torrentFiles(const QString &sourceOrTitle);
    // QQ 闪传 share (qfile.qq.com/q/<code>): items titled "<share name>/<file>", like the qq-flash-transfer plugin
    static QList<ResolvedItem> shareFiles(const QString &code);
    // Size of a plain http(s) / ftp file: the real size for known demo links, else one fitting its type.
    static qint64 httpSize(const QString &source);
    static int delayMs;   // answer delay (tests set 0)
};

} // namespace hxidm::app
