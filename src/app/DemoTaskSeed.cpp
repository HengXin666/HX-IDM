// The demo's opening state: the tasks a fresh `hxidm --demo` shows (DemoTaskManager::seed).
#include "DemoTaskManager.h"

#include <QDir>

namespace hxidm::app {

namespace {
constexpr qint64 MiB = 1024 * 1024;
constexpr qint64 GiB = 1024 * MiB;
} // namespace

void DemoTaskManager::seed()
{
    auto http = [this](const QString &url, const QString &name, qint64 total, double frac, double rate,
                       TaskState st, int segments) -> Sim & {
        Sim &s = make(url, name, QStringLiteral("http"), total, st);
        s.baseRate = rate;
        for (int i = 0; i < segments; ++i) {
            Segment seg;
            seg.begin = total * i / segments;
            seg.end = total * (i + 1) / segments;
            const double f = qBound(0.0, frac * (0.75 + 0.5 * ((i * 37) % 11) / 10.0), 1.0);
            seg.done = qint64((seg.end - seg.begin) * f);
            seg.state = seg.done >= seg.end - seg.begin ? SegmentState::Done : SegmentState::Pending;
            s.snap.progress.segments.append(seg);
        }
        s.snap.spec.options.insert(QStringLiteral("maxConnections"), segments);
        fillMap(s);
        return s;
    };

    http(QStringLiteral("https://releases.ubuntu.com/24.04.1/ubuntu-24.04.1-desktop-amd64.iso"),
         QStringLiteral("ubuntu-24.04.1-desktop-amd64.iso"), qint64(5.7 * GiB), 0.42, 11.8 * MiB,
         TaskState::Downloading, 8).snap.spec.mirrors = {QStringLiteral("https://mirrors.tuna.tsinghua.edu.cn/ubuntu-releases/24.04.1/ubuntu-24.04.1-desktop-amd64.iso")};

    Sim &bt = make(QStringLiteral("magnet:?xt=urn:btih:dd8255ecdc7ca55fb0bbf81323d87062db1f6d1c&dn=Big+Buck+Bunny+2008+1080p"
                                  "&tr=udp%3A%2F%2Ftracker.opentrackr.org%3A1337%2Fannounce"
                                  "&tr=udp%3A%2F%2Fexplodie.org%3A6969&tr=wss%3A%2F%2Ftracker.webtorrent.dev"),
                   QStringLiteral("Big Buck Bunny 2008 1080p"), QStringLiteral("bt"), 0, TaskState::Downloading);
    bt.snap.engine = QStringLiteral("bt");
    bt.baseRate = 4.2 * MiB;
    bt.upRate = 380 * 1024;
    const QList<std::pair<QString, qint64>> btFiles = {
        {QStringLiteral("Big Buck Bunny/bbb_sunflower_1080p_60fps.mp4"), qint64(2.1 * GiB)},
        {QStringLiteral("Big Buck Bunny/bbb_sunflower_1080p_60fps.srt"), 48 * 1024},
        {QStringLiteral("Big Buck Bunny/poster.jpg"), 512 * 1024},
    };
    for (int i = 0; i < btFiles.size(); ++i) {
        FileEntry f{i, btFiles[i].first, btFiles[i].second, 0, true, 4};
        bt.snap.files.append(f);
        bt.snap.progress.total += f.size;
    }
    bt.snap.progress.done = qint64(bt.snap.progress.total * 0.63);
    fillMap(bt);

    Sim &hls = make(QStringLiteral("https://live.example.cn/vod/ep05/index.m3u8"), QStringLiteral("直播回放 第05话.mp4"),
                    QStringLiteral("hls"), qint64(1.2 * GiB), TaskState::Downloading);
    hls.baseRate = 6.1 * MiB;
    hls.snap.progress.done = qint64(hls.snap.progress.total * 0.21);
    fillMap(hls);

    http(QStringLiteral("https://cdn.example.org/anime/Frieren.S01E26.1080p.WEB-DL.mkv"),
         QStringLiteral("Frieren.S01E26.1080p.WEB-DL.mkv"), qint64(1.38 * GiB), 1.0, 0, TaskState::Completed, 8);
    http(QStringLiteral("https://cdn.example.org/anime/Frieren.S01E27.1080p.WEB-DL.mkv"),
         QStringLiteral("Frieren.S01E27.1080p.WEB-DL.mkv"), qint64(1.41 * GiB), 1.0, 0, TaskState::Completed, 8);
    http(QStringLiteral("https://cdn.example.org/anime/Frieren.S01E28.1080p.WEB-DL.mkv"),
         QStringLiteral("Frieren.S01E28.1080p.WEB-DL.mkv"), qint64(1.39 * GiB), 0.37, 7.6 * MiB,
         TaskState::Downloading, 16);

    Sim &failed = http(QStringLiteral("https://data.example.com/s/dataset-2026.tar.zst?sig=e1f0&exp=1767225600"),
                       QStringLiteral("dataset-2026.tar.zst"), qint64(18.4 * GiB), 0.07, 0, TaskState::Failed, 8);
    failed.snap.error = TaskError{TaskError::Kind::Http, QStringLiteral("HTTP 403 Forbidden: 签名链接已过期"), true};

    Sim &sel = make(QStringLiteral("magnet:?xt=urn:btih:4b3c1f0e9a7d2c5b8e6f1a0d3c2b5e8f7a6d9c01&dn=debian-12.8.0-amd64-DVD"
                                   "&tr=udp%3A%2F%2Ftracker.debian.org%3A6969"),
                    QStringLiteral("debian-12.8.0-amd64-DVD"), QStringLiteral("bt"), -1, TaskState::Selecting);
    sel.snap.engine = QStringLiteral("bt");
    sel.needsSelection = true;
    const auto items = DemoResolver::torrentFiles(QStringLiteral("debian-12.8.0-amd64-DVD"));
    for (int i = 0; i < items.size(); ++i)
        sel.snap.files.append(FileEntry{i, items[i].title, items[i].size, 0, true, 4});

    Sim &paused = http(QStringLiteral("https://download.qt.io/archive/qt/6.8/6.8.2/single/qt-everywhere-src-6.8.2.tar.xz"),
                       QStringLiteral("qt-everywhere-src-6.8.2.tar.xz"), qint64(1.07 * GiB), 0.58, 5 * MiB,
                       TaskState::Paused, 8);
    Q_UNUSED(paused)
    http(QStringLiteral("https://files.example.com/年度报告-2026.pdf"), QStringLiteral("年度报告-2026.pdf"),
         qint64(8.4 * MiB), 1.0, 0, TaskState::Completed, 2);
    http(QStringLiteral("https://music.example.jp/yoasobi/夜に駆ける.flac"), QStringLiteral("夜に駆ける.flac"),
         41 * MiB, 1.0, 0, TaskState::Completed, 4);
    http(QStringLiteral("https://update.code.visualstudio.com/1.96.2/win32-x64-user/stable/VSCodeUserSetup-x64-1.96.2.exe"),
         QStringLiteral("VSCodeUserSetup-x64-1.96.2.exe"), 98 * MiB, 1.0, 0, TaskState::Completed, 4);
    Sim &queued = http(QStringLiteral("https://nodejs.org/dist/v22.12.0/node-v22.12.0-linux-x64.tar.xz"),
                       QStringLiteral("node-v22.12.0-linux-x64.tar.xz"), 29 * MiB, 0.0, 3 * MiB, TaskState::Queued, 4);
    queued.snap.spec.queue = QStringLiteral("夜间");

    for (auto &s : sims_) {
        if (s.snap.state == TaskState::Completed) {
            for (auto &seg : s.snap.progress.segments) {
                seg.done = seg.end - seg.begin;
                seg.state = SegmentState::Done;
            }
            s.snap.progress.done = s.snap.progress.total;
            s.snap.finishedAt = s.snap.createdAt.addSecs(300);
            fillMap(s);
        }
    }
}

} // namespace hxidm::app
