#include "TrayIcon.h"

#include <QFile>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

namespace hxidm::app {

namespace {

const QColor kGreen(0x22, 0xc5, 0x5e);
const QColor kGreenDark(0x15, 0x80, 0x3d);
const QColor kTrack(0x9c, 0xa3, 0xaf, 170);
const QColor kGrey(0x9c, 0xa3, 0xaf);
const QColor kRed(0xef, 0x44, 0x44);

bool downloadingState(TaskState s)
{
    return s == TaskState::Resolving || s == TaskState::Downloading || s == TaskState::Verifying;
}

// Clears a ring around the badge so it reads on the icon and on any panel colour.
void cutOut(QPainter &p, const QRectF &badge, qreal gap)
{
    p.save();
    p.setCompositionMode(QPainter::CompositionMode_Clear);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::black);
    p.drawEllipse(badge.adjusted(-gap, -gap, gap, gap));
    p.restore();
}

void drawArrow(QPainter &p, const QRectF &disk)
{
    const qreal w = std::max<qreal>(1.0, disk.width() / 6.5);
    QPen pen(Qt::white, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    const QPointF c = disk.center();
    const qreal h = disk.height() * 0.27;
    p.drawLine(QPointF(c.x(), c.y() - h), QPointF(c.x(), c.y() + h));
    QPainterPath head;
    head.moveTo(c.x() - h * 0.85, c.y() + h * 0.1);
    head.lineTo(c.x(), c.y() + h);
    head.lineTo(c.x() + h * 0.85, c.y() + h * 0.1);
    p.drawPath(head);
}

void drawBusy(QPainter &p, int s, int eighths)
{
    const qreal d = std::round(s * 0.52);
    const QRectF badge(s - d, s - d, d, d);
    cutOut(p, badge, std::max<qreal>(1.0, s / 22.0));
    p.setPen(Qt::NoPen);
    if (eighths < 0) {
        p.setBrush(kGreen);
        p.drawEllipse(badge);
        drawArrow(p, badge);
        return;
    }
    const qreal w = std::max<qreal>(1.5, s * 0.09);
    const QRectF ring = badge.adjusted(w / 2, w / 2, -w / 2, -w / 2);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(kTrack, w));
    p.drawEllipse(ring);
    if (eighths > 0) {
        p.setPen(QPen(kGreen, w, Qt::SolidLine, Qt::FlatCap));
        p.drawArc(ring, 90 * 16, -eighths * 45 * 16);
    }
    const qreal inset = w + std::max<qreal>(0.5, s / 44.0);
    const QRectF disk = badge.adjusted(inset, inset, -inset, -inset);
    p.setPen(Qt::NoPen);
    p.setBrush(kGreenDark);
    p.drawEllipse(disk);
    drawArrow(p, disk);
}

void drawDot(QPainter &p, int s, const QColor &color)
{
    const qreal d = std::round(s * 0.36);
    const QRectF dot(s - d, s - d, d, d);
    cutOut(p, dot, std::max<qreal>(1.0, s / 22.0));
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(dot);
}

} // namespace

TrayStatus trayStatus(const QList<TaskSnapshot> &tasks)
{
    TrayStatus s;
    qint64 done = 0, total = 0;
    for (const auto &t : tasks) {
        s.down += t.progress.downSpeed;
        s.up += t.progress.upSpeed;
        if (downloadingState(t.state)) {
            ++s.downloading;
            if (t.progress.total > 0) {
                total += t.progress.total;
                done += std::clamp<qint64>(t.progress.done, 0, t.progress.total);
            }
        } else if (t.state == TaskState::Paused) {
            ++s.paused;
        } else if (t.state == TaskState::Failed) {
            ++s.failed;
        }
    }
    if (total > 0)
        s.progressEighths = int(done * 8 / total);
    s.kind = s.downloading ? TrayStatus::Kind::Busy
           : s.failed      ? TrayStatus::Kind::Error
           : s.paused      ? TrayStatus::Kind::Paused
                           : TrayStatus::Kind::Idle;
    return s;
}

QString trayIconKey(const TrayStatus &s)
{
    switch (s.kind) {
    case TrayStatus::Kind::Busy:
        return s.progressEighths < 0 ? QStringLiteral("busy") : QStringLiteral("busy-%1").arg(s.progressEighths);
    case TrayStatus::Kind::Paused: return QStringLiteral("paused");
    case TrayStatus::Kind::Error: return QStringLiteral("error");
    case TrayStatus::Kind::Idle: break;
    }
    return QStringLiteral("idle");
}

QString traySpeed(qint64 b)
{
    if (b < 1024)
        return QStringLiteral("%1 B/s").arg(b);
    if (b < 1024 * 1024)
        return QStringLiteral("%1 KB/s").arg(b / 1024.0, 0, 'f', b < 10 * 1024 ? 1 : 0);
    const double mb = b / (1024.0 * 1024.0);
    return QStringLiteral("%1 MB/s").arg(mb, 0, 'f', mb < 100 ? 1 : 0);
}

QString trayTooltip(const TrayStatus &s)
{
    const QString head = QStringLiteral("HX-IDM · ");
    switch (s.kind) {
    case TrayStatus::Kind::Busy:
        return head + QStringLiteral("下载中 %1 个 · ↓%2 ↑%3").arg(s.downloading).arg(traySpeed(s.down), traySpeed(s.up));
    case TrayStatus::Kind::Error:
        return head + QStringLiteral("失败 %1 个").arg(s.failed)
             + (s.paused ? QStringLiteral(" · 已暂停 %1 个").arg(s.paused) : QString());
    case TrayStatus::Kind::Paused: return head + QStringLiteral("已暂停 %1 个").arg(s.paused);
    case TrayStatus::Kind::Idle: break;
    }
    return head + QStringLiteral("空闲");
}

QImage renderTrayIcon(const QString &key, const QImage &base)
{
    QImage img = base.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int s = img.width();
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    if (key.startsWith(QLatin1String("busy")))
        drawBusy(p, s, key.size() > 5 ? key.mid(5).toInt() : -1);
    else if (key == QLatin1String("paused"))
        drawDot(p, s, kGrey);
    else if (key == QLatin1String("error"))
        drawDot(p, s, kRed);
    return img;
}

TrayIconCache::TrayIconCache(BaseLoader base) : base_(std::move(base)) {}

QImage TrayIconCache::resourceBase(int size)
{
    static constexpr int kFiles[] = {16, 22, 24, 32, 48, 64, 128, 256, 512};
    for (int f : kFiles) {
        if (f < size)
            continue;
        QImage img(QStringLiteral(":/icons/hx-idm-%1.png").arg(f));
        if (img.isNull())
            continue;
        return f == size ? img : img.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return {};
}

QIcon TrayIconCache::icon(const QString &key)
{
    if (auto it = icons_.constFind(key); it != icons_.constEnd())
        return *it;
    QIcon icon;
    for (int size : kSizes) {
        if (!bases_.contains(size))
            bases_.insert(size, base_(size));
        const QImage &base = bases_[size];
        if (!base.isNull())
            icon.addPixmap(QPixmap::fromImage(renderTrayIcon(key, base)));
    }
    ++renders_;
    icons_.insert(key, icon);
    return icon;
}

} // namespace hxidm::app
