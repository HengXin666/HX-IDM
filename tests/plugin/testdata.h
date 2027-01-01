// Helpers and fixtures for tst_pluginhost (kept out of the .cpp so moc never parses the raw strings).
#pragma once

#include "plugin/pluginhost.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFuture>
#include <QTest>

namespace testdata {

template<class T>
T await(QFuture<T> f, int ms = 10000)
{
    QElapsedTimer t;
    t.start();
    while (!f.isFinished() && t.elapsed() < ms)
        QTest::qWait(10);
    if (!f.isFinished())
        qFatal("future did not finish in %d ms", ms);
    return f.result();
}

inline void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

inline void writeJsPlugin(const QString &root, const QString &id, const QByteArray &kind, const QByteArray &js)
{
    QDir(root).mkpath(id);
    writeFile(root + '/' + id + "/manifest.json",
              R"({"id":")" + id.toUtf8() + R"(","kind":")" + kind + R"(","matches":["^http"]})");
    writeFile(root + '/' + id + "/main.js", js);
}

inline const hxidm::plugin::PluginRecord *record(const QList<hxidm::plugin::PluginRecord> &list, const QString &id)
{
    for (const hxidm::plugin::PluginRecord &r : list) {
        if (r.info.id == id)
            return &r;
    }
    return nullptr;
}

inline constexpr auto kPage = R"(<!doctype html><html><head><title>Demo &amp; Page</title>
<meta property="og:video" content="https://cdn.example.com/og.mp4"></head><body>
<video src="/media/clip.mp4" controls></video>
<video><source src="hls/master.m3u8" type="application/x-mpegURL"></video>
<a href="/file.zip">zip</a>
<script>var cfg = {"url":"https:\/\/cdn.example.com\/live\/stream.m3u8?token=1"};</script>
</body></html>)";

inline constexpr auto kShareList = R"({"files":[{"fid":7,"name":"movie.mkv","size":1234}]})";
inline constexpr auto kShareDownload =
    R"({"url":"https://dl.example.com/movie.mkv?sig=x","backups":["https://dl2.example.com/movie.mkv"],"expires":99})";
inline constexpr auto kGithubRule = R"(^https://github\.com/(.*)$)";

} // namespace testdata
