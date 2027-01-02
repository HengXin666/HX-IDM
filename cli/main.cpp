// hxidm-cli: drive a running HX-IDM over its REST API.
// Env: HXIDM_URL (default http://127.0.0.1:17800), HXIDM_TOKEN. Exit codes: 0 ok, 1 error, 2 usage, 3 auth.
#include "browsertabs.h"
#include "commands.h"

#include <hxidm/version.h>

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QUrl>

using namespace hxidm;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("hxidm-cli"));
    QCoreApplication::setApplicationVersion(QStringLiteral(HXIDM_VERSION_FULL));   // cmake/HxidmVersion.cmake

    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral(
        "HX-IDM command line client.\n\nCommands:\n  ping\n  add <url...> [--out NAME] [--dir DIR] [--queue Q] [--passcode CODE]\n"
        "      a netdisk share link (https://pan.quark.cn/s/...) goes to its plugin; --passcode adds ?pwd=CODE\n"
        "  list [--json]\n  pause <id>\n  resume <id>\n  remove <id> [--delete-files]\n"
        "  browser-tabs [--profile DIR] [--cookies-for URL]... [--json]\n"
        "      local, no server: the Firefox profile in use, its open tabs, and the cookie names a url would get"));
    p.addHelpOption();
    p.addVersionOption();
    const QCommandLineOption json(QStringLiteral("json"), QStringLiteral("Print raw JSON."));
    const QCommandLineOption url(QStringLiteral("url"), QStringLiteral("Server URL (overrides HXIDM_URL)."), QStringLiteral("url"));
    const QCommandLineOption out(QStringLiteral("out"), QStringLiteral("File name for add."), QStringLiteral("name"));
    const QCommandLineOption dir(QStringLiteral("dir"), QStringLiteral("Save directory for add."), QStringLiteral("dir"));
    const QCommandLineOption queue(QStringLiteral("queue"), QStringLiteral("Queue for add."), QStringLiteral("queue"));
    const QCommandLineOption passcode(QStringLiteral("passcode"), QStringLiteral("add: share extraction code (提取码)."),
                                      QStringLiteral("code"));
    const QCommandLineOption del(QStringLiteral("delete-files"), QStringLiteral("remove: also delete files."));
    const QCommandLineOption profile(QStringLiteral("profile"), QStringLiteral("browser-tabs: Firefox profile folder."),
                                     QStringLiteral("dir"));
    const QCommandLineOption cookiesFor(QStringLiteral("cookies-for"),
                                        QStringLiteral("browser-tabs: list the cookie names this url gets (repeatable)."),
                                        QStringLiteral("url"));
    p.addOptions({json, url, out, dir, queue, passcode, del, profile, cookiesFor});
    p.addPositionalArgument(QStringLiteral("command"), QStringLiteral("ping | add | list | pause | resume | remove | browser-tabs"));
    p.process(app);

    QTextStream so(stdout), se(stderr);
    const QStringList args = p.positionalArguments();
    if (args.isEmpty()) {
        se << p.helpText();
        return 2;
    }
    if (args.first() == QLatin1String("browser-tabs"))
        return cli::browserTabs(p.value(profile), p.values(cookiesFor), p.isSet(json), so, se);
    api::ApiClient env = api::ApiClient::fromEnvironment();
    const api::ApiClient client = p.isSet(url) ? api::ApiClient(QUrl(p.value(url)), qEnvironmentVariable("HXIDM_TOKEN")) : env;
    const QString cmd = args.first();
    QStringList rest = args.mid(1);
    if (cmd == QLatin1String("add") && p.isSet(passcode))
        for (QString &u : rest)
            if (!u.contains(QLatin1String("pwd=")) && !u.contains(QLatin1String("passcode=")))
                u += (u.contains(u'?') ? u'&' : u'?') + QStringLiteral("pwd=") + QString::fromLatin1(QUrl::toPercentEncoding(p.value(passcode)));
    const bool asJson = p.isSet(json);

    if (cmd == QLatin1String("ping"))
        return cli::ping(client, so, se, asJson);
    if (cmd == QLatin1String("list"))
        return cli::list(client, so, se, asJson);
    if (cmd == QLatin1String("add") && !rest.isEmpty())
        return cli::add(client, rest, {p.value(out), p.value(dir), p.value(queue)}, so, se, asJson);
    if ((cmd == QLatin1String("pause") || cmd == QLatin1String("resume") || cmd == QLatin1String("remove"))
        && rest.size() == 1)
        return cli::act(client, cmd, rest.first(), p.isSet(del), so, se, asJson);
    se << "usage error\n" << p.helpText();
    return 2;
}
