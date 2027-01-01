// The demo's opening state: the tasks a fresh `hxidm --demo` shows (DemoTaskManager::seed). Queues: 默认 runs 3
// (ubuntu, 操作系统课程, Big Buck Bunny; 毕业旅行 and debian wait for a slot), 视频 runs 2 (the HLS replay and
// Frieren E28), 夜间 waits for its 02:00–07:00 window. Files and sizes come from DemoResolver's catalogue, the same
// one the new-download preview reads.
#include "DemoTaskManager.h"

#include <QDir>

namespace hxidm::app {

void splitFileSegments(TaskSnapshot &t);   // DemoTaskManager.cpp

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
    auto known = [](const char *url) { return DemoResolver::httpSize(QString::fromLatin1(url)); };

    http(QStringLiteral("https://releases.ubuntu.com/24.04.1/ubuntu-24.04.1-desktop-amd64.iso"),
         QStringLiteral("ubuntu-24.04.1-desktop-amd64.iso"),
         known("https://releases.ubuntu.com/24.04.1/ubuntu-24.04.1-desktop-amd64.iso"), 0.42, 11.8 * MiB,
         TaskState::Downloading, 8).snap.spec.mirrors = {QStringLiteral("https://mirrors.tuna.tsinghua.edu.cn/ubuntu-releases/24.04.1/ubuntu-24.04.1-desktop-amd64.iso")};

    // QQ 闪传 shares (qfile.qq.com/q/<code>): core names them by the share code until it knows better. Every file
    // is wanted; each file has its own byte ranges, so the map and per-file bars are real.
    auto share = [this](const QString &code, TaskState st, double frac, double rate) -> Sim & {
        Sim &s = make(QStringLiteral("https://qfile.qq.com/q/") + code, code, QStringLiteral("multi"), 0, st);
        s.baseRate = rate;
        const auto items = DemoResolver::shareFiles(code);
        for (int i = 0; i < items.size(); ++i)
            s.snap.files.append(FileEntry{i, items[i].title, items[i].size, 0, true, 4});
        s.snap.spec.options.insert(QStringLiteral("maxConnections"), 8);
        splitFileSegments(s.snap);
        const qint64 have = qint64(s.snap.progress.total * frac);   // files arrive in order
        for (auto &seg : s.snap.progress.segments) {
            seg.done = qBound<qint64>(0, have - seg.begin, seg.end - seg.begin);
            seg.state = seg.done >= seg.end - seg.begin ? SegmentState::Done : SegmentState::Pending;
        }
        fillMap(s);
        return s;
    };
    share(QStringLiteral("cotciGglhO"), TaskState::Queued, 0.0, 3.2 * MiB);        // waits for a 默认 slot
    share(QStringLiteral("nhdH23PxdY"), TaskState::Downloading, 0.34, 9.4 * MiB);
    share(QStringLiteral("rqR8yetRLi"), TaskState::Completed, 1.0, 0);

    auto torrent = [this](const QString &magnet, const QString &name, TaskState st, double frac, double rate,
                          double up) -> Sim & {
        Sim &s = make(magnet, name, QStringLiteral("bt"), 0, st);
        s.baseRate = rate;
        s.upRate = up;
        const auto items = DemoResolver::torrentFiles(magnet);
        for (int i = 0; i < items.size(); ++i)
            s.snap.files.append(FileEntry{i, items[i].title, items[i].size, 0, true, 4});
        initPieces(s);
        prefillPieces(s, frac);
        return s;
    };
    torrent(QStringLiteral("magnet:?xt=urn:btih:dd8255ecdc7ca55fb0bbf81323d87062db1f6d1c&dn=Big+Buck+Bunny+2008+1080p"
                           "&tr=udp%3A%2F%2Ftracker.opentrackr.org%3A1337%2Fannounce"
                           "&tr=udp%3A%2F%2Fexplodie.org%3A6969&tr=wss%3A%2F%2Ftracker.webtorrent.dev"),
            QStringLiteral("Big Buck Bunny 2008 1080p"), TaskState::Downloading, 0.45, 1.1 * MiB, 380 * 1024);

    Sim &hls = make(QStringLiteral("https://live.example.cn/vod/ep05/index.m3u8"), QStringLiteral("直播回放 第05话.mp4"),
                    QStringLiteral("hls"), -1, TaskState::Downloading);
    hls.snap.spec.queue = QStringLiteral("视频");
    hls.baseRate = 6.1 * MiB;
    initFragments(hls, qint64(1.13 * GiB));
    prefillFragments(hls, 0.21);

    http(QStringLiteral("https://cdn.example.org/anime/Frieren.S01E26.1080p.WEB-DL.mkv"),
         QStringLiteral("Frieren.S01E26.1080p.WEB-DL.mkv"), qint64(1.38 * GiB), 1.0, 0, TaskState::Completed, 8);
    http(QStringLiteral("https://cdn.example.org/anime/Frieren.S01E27.1080p.WEB-DL.mkv"),
         QStringLiteral("Frieren.S01E27.1080p.WEB-DL.mkv"), qint64(1.41 * GiB), 1.0, 0, TaskState::Completed, 8);
    http(QStringLiteral("https://cdn.example.org/anime/Frieren.S01E28.1080p.WEB-DL.mkv"),
         QStringLiteral("Frieren.S01E28.1080p.WEB-DL.mkv"), qint64(1.39 * GiB), 0.37, 7.6 * MiB,
         TaskState::Downloading, 16).snap.spec.queue = QStringLiteral("视频");

    Sim &failed = http(QStringLiteral("https://data.example.com/s/dataset-2026.tar.zst?sig=e1f0&exp=1767225600"),
                       QStringLiteral("dataset-2026.tar.zst"), qint64(18.4 * GiB), 0.067, 0, TaskState::Failed, 8);
    failed.snap.error = TaskError{TaskError::Kind::Http, QStringLiteral("HTTP 403 Forbidden：签名链接已过期"), true};

    // A DVD image, started earlier, waiting for a 默认 slot with what it already has.
    torrent(QStringLiteral("magnet:?xt=urn:btih:4b3c1f0e9a7d2c5b8e6f1a0d3c2b5e8f7a6d9c01&dn=debian-12.8.0-amd64-DVD"
                           "&tr=udp%3A%2F%2Ftracker.debian.org%3A6969"),
            QStringLiteral("debian-12.8.0-amd64-DVD"), TaskState::Queued, 0.08, 2.6 * MiB, 120 * 1024);

    http(QStringLiteral("https://download.qt.io/archive/qt/6.8/6.8.2/single/qt-everywhere-src-6.8.2.tar.xz"),
         QStringLiteral("qt-everywhere-src-6.8.2.tar.xz"),
         known("https://download.qt.io/archive/qt/6.8/6.8.2/single/qt-everywhere-src-6.8.2.tar.xz"), 0.58, 5 * MiB,
         TaskState::Paused, 8);
    http(QStringLiteral("https://files.example.com/年度报告-2026.pdf"), QStringLiteral("年度报告-2026.pdf"),
         qint64(8.4 * MiB), 1.0, 0, TaskState::Completed, 2);
    http(QStringLiteral("https://music.example.jp/yoasobi/夜に駆ける.flac"), QStringLiteral("夜に駆ける.flac"),
         41 * MiB, 1.0, 0, TaskState::Completed, 4);
    http(QStringLiteral("https://update.code.visualstudio.com/1.96.2/win32-x64-user/stable/VSCodeUserSetup-x64-1.96.2.exe"),
         QStringLiteral("VSCodeUserSetup-x64-1.96.2.exe"),
         known("https://update.code.visualstudio.com/1.96.2/win32-x64-user/stable/VSCodeUserSetup-x64-1.96.2.exe"), 1.0, 0,
         TaskState::Completed, 4);
    Sim &queued = http(QStringLiteral("https://nodejs.org/dist/v22.12.0/node-v22.12.0-linux-x64.tar.xz"),
                       QStringLiteral("node-v22.12.0-linux-x64.tar.xz"),
                       known("https://nodejs.org/dist/v22.12.0/node-v22.12.0-linux-x64.tar.xz"), 0.0, 3 * MiB,
                       TaskState::Queued, 4);
    queued.snap.spec.queue = QStringLiteral("夜间");

    for (auto &s : sims_) {
        if (s.snap.state == TaskState::Completed) {
            for (auto &seg : s.snap.progress.segments) {
                seg.done = seg.end - seg.begin;
                seg.state = SegmentState::Done;
            }
            s.snap.progress.done = s.snap.progress.total;
            s.snap.finishedAt = s.snap.createdAt.addSecs(300 + qint64(s.snap.progress.total / (6 * MiB)));
            fillMap(s);
        }
    }
}

} // namespace hxidm::app
