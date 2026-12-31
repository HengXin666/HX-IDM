#include "Aes128.h"
#include "HlsPlaylist.h"
#include "MediaJob.h"
#include "media.h"

namespace hxidm::media {

namespace {

QString pathSuffix(const QString &source)
{
    return QUrl(source).path().section(u'.', -1).toLower();
}

int pickVariant(const QList<hls::Variant> &variants, const QVariant &option)
{
    const QString v = option.toString().toLower();
    if (v.isEmpty())
        return -1;
    auto byRate = [](const hls::Variant &a, const hls::Variant &b) { return a.bandwidth < b.bandwidth; };
    if (v == u"best")
        return int(std::max_element(variants.cbegin(), variants.cend(), byRate) - variants.cbegin());
    if (v == u"worst")
        return int(std::min_element(variants.cbegin(), variants.cend(), byRate) - variants.cbegin());
    bool ok = false;
    const int index = v.toInt(&ok);
    return ok && index >= 0 && index < variants.size() ? index : -1;
}

Fragment toFragment(const hls::Segment &s, bool isMap)
{
    Fragment f{s.url, s.range, std::nullopt};
    if (s.key.method == hls::KeyMethod::Aes128) {
        if (!isMap || !s.key.iv.isEmpty())
            f.aes = Aes128Ref{s.key.uri, s.key.iv.isEmpty() ? ivFromSequence(s.sequence) : s.key.iv};
    }
    return f;
}

class HlsJob final : public MediaJob {
public:
    using MediaJob::MediaJob;

protected:
    void resolve() override
    {
        fetchText(QUrl(context().spec.source), [this](const QByteArray &body, const QUrl &url) { onPlaylist(body, url); });
    }

    void selectionMade(int index) override
    {
        if (index < 0 || index >= m_variants.size()) {
            fail(TaskError::Kind::Protocol, QStringLiteral("variant %1 does not exist").arg(index));
            return;
        }
        fetchMedia(m_variants.at(index).url);
    }

private:
    void onPlaylist(const QByteArray &body, const QUrl &url)
    {
        const hls::Playlist p = hls::parse(body, url);
        if (!p.error.isEmpty()) {
            fail(TaskError::Kind::Protocol, p.error);
            return;
        }
        if (!p.isMaster) {
            onMedia(p);
            return;
        }
        m_variants = p.variants;
        int index = choice();
        if (index < 0 || index >= m_variants.size())
            index = pickVariant(m_variants, context().spec.options.value(QStringLiteral("variant")));
        if (index >= 0) {
            setFileWanted(index, true);
            if (phase() == Phase::Resolving)
                fetchMedia(m_variants.at(index).url);
            return;
        }
        QList<FileEntry> options;
        for (int i = 0; i < m_variants.size(); ++i) {
            FileEntry e;
            e.index = i;
            e.path = m_variants.at(i).label();
            e.wanted = false;
            options.append(e);
        }
        askSelection(options);
    }

    void fetchMedia(const QUrl &url)
    {
        fetchText(url, [this](const QByteArray &body, const QUrl &finalUrl) {
            const hls::Playlist p = hls::parse(body, finalUrl);
            if (!p.error.isEmpty() || p.isMaster) {
                fail(TaskError::Kind::Protocol, p.isMaster ? QStringLiteral("variant points at another master playlist") : p.error);
                return;
            }
            onMedia(p);
        });
    }

    void onMedia(const hls::Playlist &p)
    {
        if (!p.media.endList) {
            fail(TaskError::Kind::Protocol, QStringLiteral("live HLS playlists (no #EXT-X-ENDLIST) are not supported yet"));
            return;
        }
        Track t;
        for (const hls::Segment &s : p.media.segments) {
            if (s.key.method == hls::KeyMethod::SampleAes || s.key.method == hls::KeyMethod::Unknown) {
                fail(TaskError::Kind::Protocol, QStringLiteral("encryption method other than AES-128 (e.g. SAMPLE-AES / DRM) is not supported"));
                return;
            }
            t.fragments.append(toFragment(s, false));
        }
        if (p.media.map)
            t.init = toFragment(*p.media.map, true);
        const QString ext = p.media.map ? QStringLiteral(".mp4") : QStringLiteral(".ts");
        const QString name = context().spec.fileName;
        t.outputName = name.isEmpty() ? defaultBaseName() + ext : name;
        Plan plan;
        plan.tracks.append(t);
        setPlan(plan);
    }

    QList<hls::Variant> m_variants;
};

class HlsEngine final : public Engine {
public:
    QString id() const override { return QStringLiteral("hls"); }
    QStringList schemes() const override { return {QStringLiteral("http"), QStringLiteral("https")}; }
    int score(const TaskSpec &spec) const override
    {
        const QString type = spec.options.value(QStringLiteral("mediaType")).toString().toLower();
        if (type == u"hls")
            return 100;
        if (!type.isEmpty())
            return 0;
        const QUrl url(spec.source);
        if (url.scheme() != u"http" && url.scheme() != u"https")
            return 0;
        return pathSuffix(spec.source) == u"m3u8" ? 90 : 0;
    }
    std::unique_ptr<Job> createJob(const JobContext &ctx) override { return std::make_unique<HlsJob>(ctx); }
};

} // namespace

std::unique_ptr<Engine> makeHlsEngine()
{
    return std::make_unique<HlsEngine>();
}

} // namespace hxidm::media
