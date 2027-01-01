#include "DashMpd.h"

#include <QRegularExpression>
#include <QXmlStreamReader>
#include <cmath>
#include <memory>

namespace hxidm::media::dash {

namespace {

struct Node {
    QString name;
    QHash<QString, QString> attrs;
    QString text;
    QList<std::shared_ptr<Node>> children;

    const Node *child(QStringView n) const
    {
        for (const auto &c : children)
            if (c->name == n)
                return c.get();
        return nullptr;
    }
    QList<const Node *> all(QStringView n) const
    {
        QList<const Node *> out;
        for (const auto &c : children)
            if (c->name == n)
                out.append(c.get());
        return out;
    }
    QString attr(const QString &n) const { return attrs.value(n); }
};

std::shared_ptr<Node> readTree(const QByteArray &xml, QString *error)
{
    QXmlStreamReader r(xml);
    std::shared_ptr<Node> root;
    QList<Node *> stack;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            auto n = std::make_shared<Node>();
            n->name = r.name().toString();
            for (const auto &a : r.attributes())
                n->attrs.insert(a.name().toString(), a.value().toString());
            if (stack.isEmpty())
                root = n;
            else
                stack.last()->children.append(n);
            stack.append(n.get());
        } else if (r.isEndElement()) {
            stack.removeLast();
        } else if (r.isCharacters() && !stack.isEmpty()) {
            stack.last()->text += r.text();
        }
    }
    if (r.hasError())
        *error = QStringLiteral("invalid MPD XML: %1").arg(r.errorString());
    return root;
}

// SegmentTemplate / SegmentList may sit on AdaptationSet and be refined on Representation.
QHash<QString, QString> mergedAttrs(const Node *outer, const Node *inner)
{
    QHash<QString, QString> a = outer ? outer->attrs : QHash<QString, QString>();
    if (inner)
        a.insert(inner->attrs);
    return a;
}

QUrl withBase(const QUrl &base, const Node *n)
{
    const Node *b = n ? n->child(u"BaseURL") : nullptr;
    return b ? base.resolved(QUrl(b->text.trimmed())) : base;
}

std::optional<ByteRange> rangeAttr(const QString &v)
{
    if (v.isEmpty())
        return std::nullopt;
    const auto parts = v.split(u'-');
    if (parts.size() != 2)
        return std::nullopt;
    const qint64 a = parts[0].toLongLong();
    return ByteRange{a, parts[1].toLongLong() - a + 1};
}

struct Pick {
    const Node *set = nullptr;
    const Node *rep = nullptr;
};

bool isKind(const Node *set, const Node *rep, QStringView kind)
{
    for (const QString &v : {set->attr(QStringLiteral("contentType")), set->attr(QStringLiteral("mimeType")),
                             rep->attr(QStringLiteral("mimeType"))})
        if (v.startsWith(kind))
            return true;
    return false;
}

QString buildTrack(const Pick &p, const QUrl &periodBase, double periodSeconds, Track *t)
{
    const QUrl base = withBase(withBase(periodBase, p.set), p.rep);
    const QString repId = p.rep->attr(QStringLiteral("id"));
    const qint64 bandwidth = p.rep->attr(QStringLiteral("bandwidth")).toLongLong();
    const Node *outerT = p.set->child(u"SegmentTemplate");
    const Node *innerT = p.rep->child(u"SegmentTemplate");
    const Node *list = p.rep->child(u"SegmentList") ? p.rep->child(u"SegmentList") : p.set->child(u"SegmentList");

    if (outerT || innerT) {
        const auto a = mergedAttrs(outerT, innerT);
        const qint64 timescale = std::max<qint64>(1, a.value(QStringLiteral("timescale"), QStringLiteral("1")).toLongLong());
        const qint64 startNumber = a.value(QStringLiteral("startNumber"), QStringLiteral("1")).toLongLong();
        const QString media = a.value(QStringLiteral("media"));
        const QString init = a.value(QStringLiteral("initialization"));
        if (!init.isEmpty())
            t->init = Fragment{base.resolved(QUrl(expandTemplate(init, repId, bandwidth, 0, 0))), {}, {}};
        const Node *timeline = (innerT && innerT->child(u"SegmentTimeline")) ? innerT->child(u"SegmentTimeline")
                             : outerT ? outerT->child(u"SegmentTimeline") : nullptr;
        if (timeline) {
            qint64 time = 0;
            qint64 number = startNumber;
            for (const Node *s : timeline->all(u"S")) {
                if (s->attrs.contains(QStringLiteral("t")))
                    time = s->attr(QStringLiteral("t")).toLongLong();
                const qint64 d = s->attr(QStringLiteral("d")).toLongLong();
                const qint64 repeat = s->attr(QStringLiteral("r")).toLongLong();
                if (repeat < 0)
                    return QStringLiteral("SegmentTimeline with open-ended r=-1 is not supported");
                for (qint64 k = 0; k <= repeat; ++k, time += d, ++number)
                    t->fragments.append({base.resolved(QUrl(expandTemplate(media, repId, bandwidth, number, time))), {}, {}});
            }
        } else {
            const qint64 duration = a.value(QStringLiteral("duration")).toLongLong();
            if (duration <= 0 || periodSeconds <= 0)
                return QStringLiteral("SegmentTemplate needs @duration and a known presentation duration");
            const qint64 count = qint64(std::ceil(periodSeconds * timescale / double(duration) - 1e-9));
            for (qint64 k = 0; k < count; ++k)
                t->fragments.append({base.resolved(QUrl(expandTemplate(media, repId, bandwidth, startNumber + k, k * duration))), {}, {}});
        }
    } else if (list) {
        if (const Node *init = list->child(u"Initialization"))
            t->init = Fragment{base.resolved(QUrl(init->attr(QStringLiteral("sourceURL")))), rangeAttr(init->attr(QStringLiteral("range"))), {}};
        for (const Node *s : list->all(u"SegmentURL")) {
            const QString media = s->attr(QStringLiteral("media"));
            t->fragments.append({media.isEmpty() ? base : base.resolved(QUrl(media)), rangeAttr(s->attr(QStringLiteral("mediaRange"))), {}});
        }
    } else {
        t->fragments.append({base, {}, {}});   // SegmentBase or bare BaseURL: one self-contained file
    }
    return {};
}

} // namespace

double parseIsoDuration(const QString &text)
{
    static const QRegularExpression re(QStringLiteral(
        R"(^P(?:(\d+(?:\.\d+)?)D)?(?:T(?:(\d+(?:\.\d+)?)H)?(?:(\d+(?:\.\d+)?)M)?(?:(\d+(?:\.\d+)?)S)?)?$)"));
    const auto m = re.match(text.trimmed());
    if (!m.hasMatch())
        return -1;
    return m.captured(1).toDouble() * 86400 + m.captured(2).toDouble() * 3600 + m.captured(3).toDouble() * 60
         + m.captured(4).toDouble();
}

QString expandTemplate(QString tmpl, const QString &repId, qint64 bandwidth, qint64 number, qint64 time)
{
    static const QRegularExpression re(QStringLiteral(R"(\$(RepresentationID|Number|Bandwidth|Time)(?:%0(\d+)d)?\$)"));
    QString out;
    qsizetype last = 0;
    for (auto it = re.globalMatch(tmpl); it.hasNext();) {
        const auto m = it.next();
        out += tmpl.mid(last, m.capturedStart() - last);
        const QString key = m.captured(1);
        const int width = m.captured(2).toInt();
        if (key == u"RepresentationID")
            out += repId;
        else {
            const qint64 v = key == u"Number" ? number : key == u"Time" ? time : bandwidth;
            out += QStringLiteral("%1").arg(v, width, 10, QLatin1Char('0'));
        }
        last = m.capturedEnd();
    }
    out += tmpl.mid(last);
    return out.replace(QStringLiteral("$$"), QStringLiteral("$"));
}

Parsed parse(const QByteArray &xml, const QUrl &mpdUrl, const QString &baseName)
{
    Parsed out;
    const auto root = readTree(xml, &out.error);
    if (!out.error.isEmpty())
        return out;
    if (!root || root->name != u"MPD") {
        out.error = QStringLiteral("not a DASH manifest (root element is not MPD)");
        return out;
    }
    if (root->attr(QStringLiteral("type")) == u"dynamic") {
        out.error = QStringLiteral("live (dynamic) DASH manifests are not supported yet");
        return out;
    }
    const auto periods = root->all(u"Period");
    if (periods.isEmpty()) {
        out.error = QStringLiteral("MPD has no Period");
        return out;
    }
    if (periods.size() > 1) {
        out.error = QStringLiteral("multi-period DASH manifests are not supported yet");
        return out;
    }
    const Node *period = periods.first();
    double seconds = parseIsoDuration(period->attr(QStringLiteral("duration")));
    if (seconds <= 0)
        seconds = parseIsoDuration(root->attr(QStringLiteral("mediaPresentationDuration")));
    const QUrl periodBase = withBase(withBase(mpdUrl, root.get()), period);

    Pick video, audio;
    for (const Node *set : period->all(u"AdaptationSet")) {
        if (set->child(u"ContentProtection")) {
            out.error = QStringLiteral("DRM-protected DASH (ContentProtection) is not supported");
            return out;
        }
        for (const Node *rep : set->all(u"Representation")) {
            Pick *slot = isKind(set, rep, u"video") ? &video : isKind(set, rep, u"audio") ? &audio : nullptr;
            const qint64 bw = rep->attr(QStringLiteral("bandwidth")).toLongLong();
            if (slot && (!slot->rep || bw > slot->rep->attr(QStringLiteral("bandwidth")).toLongLong()))
                *slot = {set, rep};
        }
    }
    if (!video.rep && !audio.rep) {
        out.error = QStringLiteral("MPD has no audio or video Representation");
        return out;
    }
    for (const auto &[pick, suffix] : {std::pair{video, QStringLiteral(".video.mp4")}, std::pair{audio, QStringLiteral(".audio.m4a")}}) {
        if (!pick.rep)
            continue;
        Track t;
        t.outputName = baseName + ((video.rep && audio.rep) ? suffix : QStringLiteral(".mp4"));
        if (QString err = buildTrack(pick, periodBase, seconds, &t); !err.isEmpty()) {
            out.error = err;
            return out;
        }
        out.plan.tracks.append(t);
    }
    return out;
}

} // namespace hxidm::media::dash
