// Task information export (FluxDown "Batch TXT Export"): UTF-8, three tab-separated columns
// name, URL, size in bytes; header in the UI language; \\ \t \r \n escaped; unknown values blank.
#pragma once

#include <hxidm/types.h>

#include <QLocale>

namespace hxidm::core {

struct ExportRow {
    QString name;
    QString url;
    qint64 size = -1;   // -1 = unknown -> blank
};

struct ExportHeader {
    QString name;
    QString url;
    QString size;
    static ExportHeader forLocale(const QLocale &locale);   // English and Chinese; English otherwise
};

// Clipboard adds the spreadsheet formula guard (apostrophe before = + - @ ' " after leading whitespace).
enum class ExportTarget : std::uint8_t { File, Clipboard };

class TaskExport {
public:
    static QString escapeField(const QString &s);
    static QString unescapeField(const QString &s);   // single pass, unknown escapes kept verbatim
    static QByteArray toTsv(const QList<ExportRow> &rows, const ExportHeader &header,
                            ExportTarget target = ExportTarget::File);
    static QList<ExportRow> rowsFrom(const QList<TaskSnapshot> &tasks);
    // Parses an export: rows of unescaped fields, header row included.
    static QList<QStringList> parseTsv(const QByteArray &utf8);
};

} // namespace hxidm::core
