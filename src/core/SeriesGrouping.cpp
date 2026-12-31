#include "SeriesGrouping.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace hxidm::core {

namespace {
using RE = QRegularExpression;

const QSet<QString> &videoExts()
{
    static const QSet<QString> s{"mkv", "mp4", "avi", "mov", "wmv", "flv", "webm", "m4v", "ts", "m2ts",
                                 "rmvb", "rm", "mpg", "mpeg", "3gp", "ogv", "vob", "f4v"};
    return s;
}
const QSet<QString> &subtitleExts()
{
    static const QSet<QString> s{"srt", "ass", "ssa", "vtt", "sub", "idx", "sup", "smi"};
    return s;
}
const QSet<QString> &subtitleFlags()
{
    static const QSet<QString> s{"forced", "sdh", "cc", "hi", "default", "full", "signs"};
    return s;
}

QString lastExt(const QString &n)
{
    const int dot = n.lastIndexOf(u'.');
    return dot > 0 ? n.mid(dot + 1).toLower() : QString();
}
void chopExt(QString &n) { n.truncate(n.lastIndexOf(u'.')); }

bool isLangTag(const QString &e)
{
    static const RE re(QStringLiteral("^[a-z]{2,3}([_-][a-z]{2,4})?$"));
    return re.match(e).hasMatch();
}
bool looksLikeExt(const QString &e)
{
    static const RE re(QStringLiteral("^(?=.*[a-z])[a-z0-9]{1,5}$"));
    return re.match(e).hasMatch();
}

// Strips known extensions; returns false when an unknown extension remains.
bool stripExtensions(QString &n)
{
    QString ext = lastExt(n);
    if (subtitleExts().contains(ext)) {
        chopExt(n);
        for (ext = lastExt(n); subtitleFlags().contains(ext) || isLangTag(ext); ext = lastExt(n))
            chopExt(n);
        if (videoExts().contains(ext))
            chopExt(n);
        return true;
    }
    if (videoExts().contains(ext) || ext == QLatin1String("nfo")) {
        chopExt(n);
        return true;
    }
    return !looksLikeExt(ext);
}

void stripDecorations(QString &n)
{
    static const RE leading(QStringLiteral("^\\s*[\\[【][^\\]】]*[\\]】]\\s*"));
    static const RE trailingBracket(QStringLiteral("\\s*[\\[【(（][^\\[\\]【】()（）]*[\\]】)）]\\s*$"));
    static const RE trailingEnd(QStringLiteral("(?<=[\\d\\s._\\-])END$"), RE::CaseInsensitiveOption);
    static const RE trailingSep(QStringLiteral("[\\s._\\-]+$"));
    while (true) {
        QString before = n;
        n.remove(leading);
        n.remove(trailingBracket);
        n.remove(trailingEnd);
        n.remove(trailingSep);
        if (n == before)
            return;
    }
}

int chineseNumber(const QString &s)
{
    static const QString digits = QStringLiteral("零一二三四五六七八九");
    int total = 0, current = 0;
    for (QChar c : s) {
        if (c == u'〇')
            c = u'零';
        if (c == u'两')
            c = u'二';
        if (const int d = digits.indexOf(c); d >= 0) {
            current = d;
        } else {
            const int unit = c == u'十' ? 10 : c == u'百' ? 100 : c == u'千' ? 1000 : 0;
            if (!unit)
                return -1;
            total += (current ? current : 1) * unit;
            current = 0;
        }
    }
    return total + current;
}

int parseEpisodeNumber(const QString &s)
{
    bool ok = false;
    QString ascii;
    for (QChar c : s)
        ascii.append(c.unicode() >= 0xFF10 && c.unicode() <= 0xFF19 ? QChar(u'0' + (c.unicode() - 0xFF10)) : c);
    const int n = ascii.toInt(&ok);
    return ok ? n : chineseNumber(s);
}

std::optional<SeriesInfo> make(QString title, int season, int episode)
{
    title.replace(u'_', u' ');
    if (!title.contains(u' '))
        title.replace(u'.', u' ');
    static const RE edges(QStringLiteral("^[\\s.\\-]+|[\\s.\\-]+$"));
    title.remove(edges);
    title = title.simplified();
    if (title.isEmpty() || episode < 0)
        return std::nullopt;
    return SeriesInfo{title, title.toCaseFolded(), season, episode};
}
} // namespace

std::optional<SeriesInfo> parseSeriesName(const QString &name)
{
    static const RE sxe(QStringLiteral("^(.*?)[\\s._\\-]*\\bS(\\d{1,2})[\\s._]?E(\\d{1,4})(?:v\\d+)?(?!\\d)"),
                        RE::CaseInsensitiveOption);
    static const RE chinese(QStringLiteral("^(.*?)\\s*第\\s*([0-9０-９]+|[零〇一二两三四五六七八九十百千]+)\\s*[话話集回期]"));
    static const RE dash(QStringLiteral("^(.*\\S)\\s+-\\s+(\\d{1,4})(?:\\s*v\\d+)?$"), RE::CaseInsensitiveOption);

    QString n = name.section(u'/', -1).section(u'\\', -1);
    const bool knownExtension = stripExtensions(n);
    stripDecorations(n);

    if (const auto m = sxe.match(n); m.hasMatch())
        return make(m.captured(1), m.captured(2).toInt(), m.captured(3).toInt());
    if (const auto m = chinese.match(n); m.hasMatch())
        return make(m.captured(1), -1, parseEpisodeNumber(m.captured(2)));
    if (const auto m = dash.match(n); knownExtension && m.hasMatch())
        return make(m.captured(1), -1, m.captured(2).toInt());
    return std::nullopt;
}

QList<SeriesGroup> groupSeries(const QStringList &names)
{
    QList<SeriesGroup> groups;
    QHash<QString, qsizetype> byKey;
    QList<std::optional<SeriesInfo>> infos;
    for (qsizetype i = 0; i < names.size(); ++i) {
        infos.append(parseSeriesName(names[i]));
        const auto &info = infos.last();
        if (!info)
            continue;
        auto it = byKey.find(info->key);
        if (it == byKey.end()) {
            it = byKey.insert(info->key, groups.size());
            groups.append(SeriesGroup{info->title, info->key, {}});
        }
        groups[*it].members.append(int(i));
    }
    for (auto &g : groups) {
        std::ranges::stable_sort(g.members, {}, [&](int i) {
            return std::pair(infos[i]->season, infos[i]->episode);
        });
    }
    return groups;
}

} // namespace hxidm::core
