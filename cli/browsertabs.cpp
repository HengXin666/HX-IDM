#include "browsertabs.h"

#include "firefox.h"
#include "firefoxsession.h"

#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace hxidm::cli {

int browserTabs(const QString &profile, const QStringList &cookieUrls, bool json, QTextStream &out, QTextStream &err)
{
    browser::FirefoxSession session;
    browser::SessionSettings s;
    s.profileDir = profile;
    session.setSettings(s);
    QElapsedTimer t;
    t.start();
    const QString dir = session.profileDir();   // reads session + cookies once
    const qint64 readMs = t.elapsed();
    t.restart();
    const QList<BrowserPage> pages = session.openPages();
    const qint64 listMs = t.elapsed();
    if (dir.isEmpty()) {
        err << "no Firefox profile found (tried: " << browser::firefoxRoots(QDir::homePath()).join(QStringLiteral(", "))
            << "); pass --profile DIR\n";
        return 1;
    }
    QJsonArray cookieRows;
    for (const QString &u : cookieUrls) {
        const QString header = session.cookieHeaderFor(QUrl(u));
        QStringList names;
        for (const QString &pair : header.split(QStringLiteral("; "), Qt::SkipEmptyParts))
            names << pair.section(u'=', 0, 0);
        cookieRows.append(QJsonObject{{QStringLiteral("url"), u}, {QStringLiteral("count"), int(names.size())},
                                      {QStringLiteral("names"), QJsonArray::fromStringList(names)},
                                      {QStringLiteral("headerLength"), int(header.size())}});
    }
    if (json) {
        QJsonArray tabs;
        for (const BrowserPage &p : pages)
            tabs.append(QJsonObject{{QStringLiteral("window"), p.window}, {QStringLiteral("index"), p.index},
                                    {QStringLiteral("active"), p.active}, {QStringLiteral("title"), p.title},
                                    {QStringLiteral("url"), p.url}});
        out << QJsonDocument(QJsonObject{{QStringLiteral("profile"), dir},
                                         {QStringLiteral("session"), browser::sessionFileOf(dir)},
                                         {QStringLiteral("cookies"), int(session.cookieCount())},
                                         {QStringLiteral("readMs"), readMs},
                                         {QStringLiteral("tabs"), tabs},
                                         {QStringLiteral("cookiesFor"), cookieRows}})
                   .toJson(QJsonDocument::Indented);
        return 0;
    }
    out << "profile: " << dir << "\nsession: " << browser::sessionFileOf(dir) << "\ncookies: " << session.cookieCount()
        << " (values not shown)\nread: " << readMs << " ms, list: " << listMs << " ms\ntabs: " << pages.size() << "\n";
    for (const BrowserPage &p : pages)
        out << "  [" << p.window << ':' << p.index << ']' << (p.active ? " *" : "  ") << ' ' << p.title << "\n      "
            << p.url << '\n';
    for (const auto &v : std::as_const(cookieRows)) {
        const QJsonObject o = v.toObject();
        QStringList names;
        for (const auto &n : o.value(QStringLiteral("names")).toArray())
            names << n.toString();
        out << "cookies for " << o.value(QStringLiteral("url")).toString() << ": " << o.value(QStringLiteral("count")).toInt()
            << (names.isEmpty() ? QString() : QStringLiteral(" (") + names.join(QStringLiteral(", ")) + u')') << '\n';
    }
    return 0;
}

} // namespace hxidm::cli
