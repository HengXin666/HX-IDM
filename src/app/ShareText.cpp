#include "ShareText.h"

#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

namespace hxidm::app {

namespace {
const QRegularExpression kLinkLine(QStringLiteral(R"(^\s*(#|$|(https?|ftp|ftps|magnet|ed2k|thunder|file)\:\S*|/\S+\.torrent))"),
                                   QRegularExpression::CaseInsensitiveOption);
const QRegularExpression kUrl(QStringLiteral(R"(https?://[^\s，。；;、<>"'（）()【】\[\]]+)"),
                              QRegularExpression::CaseInsensitiveOption);
const QRegularExpression kCode(QStringLiteral(R"((?:提取码|访问码|密码|pwd|passcode)\s*[:：=]?\s*([A-Za-z0-9]{4,8})(?![A-Za-z0-9]))"),
                               QRegularExpression::CaseInsensitiveOption);

bool hasCode(const QUrl &url)
{
    const QUrlQuery q(url);
    return q.hasQueryItem(QStringLiteral("pwd")) || q.hasQueryItem(QStringLiteral("passcode"));
}

QString addCode(const QString &link, const QString &code)
{
    QUrl url(link);
    if (code.isEmpty() || !url.isValid() || hasCode(url))
        return link;
    QUrlQuery q(url);
    q.addQueryItem(QStringLiteral("pwd"), code);
    url.setQuery(q);
    return url.toString(QUrl::FullyEncoded);
}
} // namespace

QString normalizeShareText(const QString &text)
{
    const QStringList lines = text.split(u'\n');
    const bool plain = std::all_of(lines.begin(), lines.end(), [](const QString &l) { return kLinkLine.match(l).hasMatch(); });
    if (plain)
        return text;
    QStringList links, codes;
    for (auto it = kUrl.globalMatch(text); it.hasNext();)
        links << it.next().captured(0);
    for (auto it = kCode.globalMatch(text); it.hasNext();)
        codes << it.next().captured(1);
    if (links.isEmpty())
        return text;
    if (links.size() == 1 && !codes.isEmpty())
        links[0] = addCode(links[0], codes[0]);
    else if (codes.size() == links.size())   // one code per link, in order
        for (qsizetype i = 0; i < links.size(); ++i)
            links[i] = addCode(links[i], codes[i]);
    return links.join(u'\n');
}

QString withPasscode(const QString &batch, const QString &passcode, const QStringList &sources)
{
    if (passcode.trimmed().isEmpty())
        return batch;
    QStringList out;
    for (const QString &line : batch.split(u'\n')) {
        const QString trimmed = line.trimmed();
        const qsizetype outAt = trimmed.indexOf(QLatin1String(" out="));
        const QString source = outAt > 0 ? trimmed.left(outAt).trimmed() : trimmed;
        if (!sources.contains(source)) {
            out << line;
            continue;
        }
        out << addCode(source, passcode.trimmed()) + (outAt > 0 ? trimmed.mid(outAt) : QString());
    }
    return out.join(u'\n');
}

} // namespace hxidm::app
