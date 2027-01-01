// TrayIcon: what the tray shows, as pure functions plus a pixmap cache. The icon is HX-IDM's own 看板娘 icon
// (packaging/icons) with at most one small bottom-right badge, so it never looks like HSPXY's live speed glyph:
//   idle     plain icon
//   busy-N   green down-arrow dot with a thin ring of overall progress in eighths (N = 0..8; "busy" = size unknown)
//   paused   small grey dot        error   small red dot
//   const TrayStatus s = trayStatus(tasks.tasks());
//   if (trayIconKey(s) != shownKey) tray->setIcon(cache.icon(trayIconKey(s)));   // a few renders per download
#pragma once

#include <hxidm/types.h>

#include <QHash>
#include <QIcon>
#include <QImage>
#include <functional>

namespace hxidm::app {

struct TrayStatus {
    enum class Kind : std::uint8_t { Idle, Busy, Paused, Error };
    Kind kind = Kind::Idle;
    int downloading = 0;   // resolving, downloading or verifying
    int paused = 0;
    int failed = 0;
    int progressEighths = -1;   // overall progress of the downloading tasks, 0..8; -1 when no size is known
    qint64 down = 0;
    qint64 up = 0;
};

// Priority: busy > error > paused > idle (a seeding-only or all-completed list is idle).
TrayStatus trayStatus(const QList<TaskSnapshot> &tasks);
QString trayIconKey(const TrayStatus &s);   // idle | busy | busy-0..busy-8 | paused | error
QString trayTooltip(const TrayStatus &s);   // HX-IDM · 下载中 2 个 · ↓3.1 MB/s ↑0 B/s
QString traySpeed(qint64 bytesPerSec);

// One size of the icon for `key` on `base` (the plain icon at that size).
QImage renderTrayIcon(const QString &key, const QImage &base);

class TrayIconCache {
public:
    using BaseLoader = std::function<QImage(int size)>;
    static constexpr int kSizes[] = {16, 22, 24, 32, 44, 48, 64};

    explicit TrayIconCache(BaseLoader base);
    // The packaged icons in :/icons/hx-idm-<size>.png, scaled down from the next larger one where a size is missing.
    static QImage resourceBase(int size);

    QIcon icon(const QString &key);   // rendered once per key
    int renders() const { return renders_; }

private:
    BaseLoader base_;
    QHash<int, QImage> bases_;
    QHash<QString, QIcon> icons_;
    int renders_ = 0;
};

} // namespace hxidm::app
