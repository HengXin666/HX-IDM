// hxidm-cli: drive a running HX-IDM over its REST API.
// Env: HXIDM_URL (default http://127.0.0.1:17800), HXIDM_TOKEN. Exit codes: 0 ok, 1 error, 2 usage, 3 auth.
#include "commands.h"

#include <QCommandLineParser>
#include <QCoreApplication>

using namespace hxidm;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("hxidm-cli"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));

    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral(
        "HX-IDM command line client.\n\nCommands:\n  ping\n  add <url...> [--out NAME] [--dir DIR] [--queue Q]\n"
        "  list [--json]\n  pause <id>\n  resume <id>\n  remove <id> [--delete-files]"));
    p.addHelpOption();
    p.addVersionOption();
    const QCommandLineOption json(QStringLiteral("json"), QStringLiteral("Print raw JSON."));
    const QCommandLineOption url(QStringLiteral("url"), QStringLiteral("Server URL (overrides HXIDM_URL)."), QStringLiteral("url"));
    const QCommandLineOption out(QStringLiteral("out"), QStringLiteral("File name for add."), QStringLiteral("name"));
    const QCommandLineOption dir(QStringLiteral("dir"), QStringLiteral("Save directory for add."), QStringLiteral("dir"));
    const QCommandLineOption queue(QStringLiteral("queue"), QStringLiteral("Queue for add."), QStringLiteral("queue"));
    const QCommandLineOption del(QStringLiteral("delete-files"), QStringLiteral("remove: also delete files."));
    p.addOptions({json, url, out, dir, queue, del});
    p.addPositionalArgument(QStringLiteral("command"), QStringLiteral("ping | add | list | pause | resume | remove"));
    p.process(app);

    QTextStream so(stdout), se(stderr);
    const QStringList args = p.positionalArguments();
    if (args.isEmpty()) {
        se << p.helpText();
        return 2;
    }
    api::ApiClient env = api::ApiClient::fromEnvironment();
    const api::ApiClient client = p.isSet(url) ? api::ApiClient(QUrl(p.value(url)), qEnvironmentVariable("HXIDM_TOKEN")) : env;
    const QString cmd = args.first();
    const QStringList rest = args.mid(1);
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
