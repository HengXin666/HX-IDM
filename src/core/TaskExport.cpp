#include "TaskExport.h"

namespace hxidm::core {

namespace {
QString guardFormula(const QString &s)
{
    for (QChar c : s) {
        if (c.isSpace())
            continue;
        static const QString markers = QStringLiteral("=+-@'\"");
        return markers.contains(c) ? QStringLiteral("'") + s : s;
    }
    return s;
}
} // namespace

ExportHeader ExportHeader::forLocale(const QLocale &locale)
{
    if (locale.language() == QLocale::Chinese)
        return {QStringLiteral("名称"), QStringLiteral("URL"), QStringLiteral("大小（字节）")};
    return {QStringLiteral("Name"), QStringLiteral("URL"), QStringLiteral("Size (bytes)")};
}

QString TaskExport::escapeField(const QString &s)
{
    QString out;
    out.reserve(s.size());
    for (QChar c : s) {
        switch (c.unicode()) {
        case '\\': out += QLatin1String("\\\\"); break;
        case '\t': out += QLatin1String("\\t"); break;
        case '\r': out += QLatin1String("\\r"); break;
        case '\n': out += QLatin1String("\\n"); break;
        default: out += c;
        }
    }
    return out;
}

QString TaskExport::unescapeField(const QString &s)
{
    QString out;
    out.reserve(s.size());
    for (qsizetype i = 0; i < s.size(); ++i) {
        if (s[i] != u'\\' || i + 1 == s.size()) {
            out += s[i];
            continue;
        }
        const QChar n = s[i + 1];
        const QChar decoded = n == u'\\' ? u'\\' : n == u't' ? u'\t' : n == u'r' ? u'\r' : n == u'n' ? u'\n' : QChar();
        if (decoded.isNull()) {
            out += s[i];
            continue;
        }
        out += decoded;
        ++i;
    }
    return out;
}

QByteArray TaskExport::toTsv(const QList<ExportRow> &rows, const ExportHeader &header, ExportTarget target)
{
    auto field = [&](const QString &s) {
        return escapeField(target == ExportTarget::Clipboard ? guardFormula(s) : s);
    };
    QString out = field(header.name) + u'\t' + field(header.url) + u'\t' + field(header.size) + u'\n';
    for (const auto &r : rows) {
        out += field(r.name) + u'\t' + field(r.url) + u'\t' + (r.size >= 0 ? QString::number(r.size) : QString())
            + u'\n';
    }
    return out.toUtf8();
}

QList<ExportRow> TaskExport::rowsFrom(const QList<TaskSnapshot> &tasks)
{
    QList<ExportRow> rows;
    for (const auto &t : tasks) {
        const QString name = t.displayName.isEmpty() ? t.spec.fileName : t.displayName;
        rows.append({name, t.spec.source, t.progress.total >= 0 ? t.progress.total : -1});
    }
    return rows;
}

QList<QStringList> TaskExport::parseTsv(const QByteArray &utf8)
{
    QList<QStringList> rows;
    for (QString line : QString::fromUtf8(utf8).split(u'\n', Qt::SkipEmptyParts)) {
        if (line.endsWith(u'\r'))
            line.chop(1);
        QStringList fields;
        for (const QString &f : line.split(u'\t'))
            fields.append(unescapeField(f));
        rows.append(fields);
    }
    return rows;
}

} // namespace hxidm::core
