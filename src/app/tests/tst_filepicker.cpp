// FilePicker on a private session bus (dbus-run-session): a fake org.freedesktop.portal.Desktop answers OpenFile /
// SaveFile with a Response on the request object; hx-pick is a shell script; Qt's dialog is a counting stub.
#include "FilePicker.h"
#include "PortalFileChooser.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusVirtualObject>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace hxidm::app;

namespace {
constexpr auto kPortal = "org.freedesktop.portal.Desktop";

// Answers every FileChooser call with (response, uris) after replying with the request handle.
class FakePortal : public QDBusVirtualObject {
public:
    explicit FakePortal(QDBusConnection bus) : bus_(std::move(bus)) {}
    uint response = 0;
    QStringList uris;
    QString lastMethod;
    QVariantMap lastOptions;
    QString lastTitle;

    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &msg, const QDBusConnection &) override
    {
        if (msg.interface() != QLatin1String("org.freedesktop.portal.FileChooser"))
            return false;
        lastMethod = msg.member();
        lastTitle = msg.arguments().value(1).toString();
        lastOptions = qdbus_cast<QVariantMap>(msg.arguments().value(2));
        QString sender = msg.service().mid(1);
        sender.replace(QLatin1Char('.'), QLatin1Char('_'));
        const QString handle = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2")
                                   .arg(sender, lastOptions.value(QStringLiteral("handle_token")).toString());
        bus_.send(msg.createReply(QVariant::fromValue(QDBusObjectPath(handle))));
        QTimer::singleShot(10, [this, handle] {
            QDBusMessage sig = QDBusMessage::createSignal(handle, QStringLiteral("org.freedesktop.portal.Request"),
                                                          QStringLiteral("Response"));
            sig << response << QVariantMap{{QStringLiteral("uris"), uris}};
            bus_.send(sig);
        });
        return true;
    }

private:
    QDBusConnection bus_;
};
} // namespace

class TstFilePicker : public QObject {
    Q_OBJECT
    QTemporaryDir tmp_;
    int qtDialogs_ = 0;
    QString hxPickLog_;

    FilePicker::Backends backends(const QString &hxPick = {})
    {
        FilePicker::Backends b;
        b.hxPick = hxPick;
        b.qtDialog = [this](const PickRequest &, QObject *, PickDone done) {
            ++qtDialogs_;
            done(PickOutcome::Picked, {QStringLiteral("/from/qt")});
        };
        return b;
    }

    QString writeHxPick(int exitCode, const QString &output)
    {
        const QString path = tmp_.filePath(QStringLiteral("hx-pick-%1").arg(exitCode));
        QFile f(path);
        f.open(QIODevice::WriteOnly);
        f.write(QStringLiteral("#!/bin/sh\nprintf '%s\\n' \"$@\" > '%1'\nprintf '%2'\nexit %3\n")
                    .arg(hxPickLog_, output, QString::number(exitCode)).toUtf8());
        f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        return path;
    }

    static std::pair<QStringList, PickBackend> run(FilePicker &picker, const PickRequest &request)
    {
        QStringList paths{QStringLiteral("<unanswered>")};
        PickBackend backend{};
        bool done = false;
        picker.pick(request, [&](const QStringList &p, PickBackend b) { paths = p; backend = b; done = true; });
        if (!QTest::qWaitFor([&] { return done; }, 10000))
            qWarning("pick did not answer");
        return {paths, backend};
    }

    // The fake portal lives on its own connection so the picker's calls cross the bus like a real one.
    std::unique_ptr<FakePortal> servePortal(const QString &connName)
    {
        QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);
        auto portal = std::make_unique<FakePortal>(bus);
        bus.registerVirtualObject(QStringLiteral("/org/freedesktop/portal/desktop"), portal.get());
        if (!bus.registerService(QLatin1String(kPortal)))
            qWarning("could not own the portal name");
        return portal;
    }
    static void stopPortal(const QString &connName)
    {
        QDBusConnection bus(connName);
        bus.unregisterObject(QStringLiteral("/org/freedesktop/portal/desktop"));
        bus.unregisterService(QLatin1String(kPortal));
        QDBusConnection::disconnectFromBus(connName);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(QDBusConnection::sessionBus().isConnected());
        hxPickLog_ = tmp_.filePath(QStringLiteral("hx-pick.args"));
    }
    void init() { qtDialogs_ = 0; QFile::remove(hxPickLog_); }

    void folderPickReturnsLocalPath()
    {
        auto portal = servePortal(QStringLiteral("portal1"));
        portal->uris = {QStringLiteral("file:///home/hx/%E4%B8%8B%E8%BD%BD/my%20files")};
        FilePicker picker(backends(writeHxPick(0, QStringLiteral("/from/hxpick"))));
        const auto [paths, backend] = run(picker, {PickRequest::Kind::Folder, QStringLiteral("选择保存目录"),
                                                   QStringLiteral("/home/hx/Downloads"), {}, {}, {}});
        stopPortal(QStringLiteral("portal1"));
        QCOMPARE(paths, QStringList{QStringLiteral("/home/hx/下载/my files")});
        QCOMPARE(backend, PickBackend::Portal);
        QCOMPARE(portal->lastMethod, QStringLiteral("OpenFile"));
        QCOMPARE(portal->lastTitle, QStringLiteral("选择保存目录"));
        QCOMPARE(portal->lastOptions.value(QStringLiteral("directory")).toBool(), true);
        QCOMPARE(portal->lastOptions.value(QStringLiteral("current_folder")).toByteArray(),
                 QByteArray("/home/hx/Downloads\0", 19));
        QVERIFY(!portal->lastOptions.value(QStringLiteral("handle_token")).toString().isEmpty());
        QCOMPARE(qtDialogs_, 0);
        QVERIFY(!QFile::exists(hxPickLog_));
    }

    void cancelReturnsNothingAndOpensNothingElse()
    {
        auto portal = servePortal(QStringLiteral("portal2"));
        portal->response = 1;
        FilePicker picker(backends(writeHxPick(0, QStringLiteral("/from/hxpick"))));
        const auto [paths, backend] = run(picker, {PickRequest::Kind::Folder, {}, {}, {}, {}, {}});
        stopPortal(QStringLiteral("portal2"));
        QVERIFY(paths.isEmpty());
        QCOMPARE(backend, PickBackend::Portal);
        QCOMPARE(qtDialogs_, 0);
        QVERIFY(!QFile::exists(hxPickLog_));
    }

    void saveSendsNameAndFilters()
    {
        auto portal = servePortal(QStringLiteral("portal3"));
        portal->uris = {QStringLiteral("file:///tmp/out.txt")};
        FilePicker picker(backends());
        const auto [paths, backend] = run(picker, {PickRequest::Kind::SaveFile, QStringLiteral("导出 TXT"),
                                                   QStringLiteral("/tmp"), QStringLiteral("tasks.txt"),
                                                   {{QStringLiteral("文本"), {QStringLiteral("*.txt")}}}, {}});
        stopPortal(QStringLiteral("portal3"));
        QCOMPARE(paths, QStringList{QStringLiteral("/tmp/out.txt")});
        QCOMPARE(portal->lastMethod, QStringLiteral("SaveFile"));
        QCOMPARE(portal->lastOptions.value(QStringLiteral("current_name")).toString(), QStringLiteral("tasks.txt"));
        registerPortalTypes();
        const auto filters = qdbus_cast<QList<PortalFilter>>(portal->lastOptions.value(QStringLiteral("filters")));
        QCOMPARE(filters.size(), 1);
        QCOMPARE(filters[0].name, QStringLiteral("文本"));
        QCOMPARE(filters[0].patterns.size(), 1);
        QCOMPARE(filters[0].patterns[0].type, 0u);
        QCOMPARE(filters[0].patterns[0].pattern, QStringLiteral("*.txt"));
        QCOMPARE(qtDialogs_, 0);
    }

    void noPortalRunsHxPick()
    {
        FilePicker picker(backends(writeHxPick(0, QStringLiteral("/a/one.torrent\\n/b/two.torrent\\n"))));
        const auto [paths, backend] = run(picker, {PickRequest::Kind::OpenFiles, QStringLiteral("打开种子"),
                                                   QStringLiteral("/srv"), {},
                                                   {{QStringLiteral("种子"), {QStringLiteral("*.torrent")}}}, {}});
        QCOMPARE(backend, PickBackend::HxPick);
        QCOMPARE(paths, (QStringList{QStringLiteral("/a/one.torrent"), QStringLiteral("/b/two.torrent")}));
        QFile log(hxPickLog_);
        QVERIFY(log.open(QIODevice::ReadOnly));
        const QString args = QString::fromUtf8(log.readAll());
        QCOMPARE(args, QStringLiteral("--getopenfilename\n--multiple\n--separate-output\n--title\n打开种子\n/srv\n"
                                      "*.torrent|种子\n"));
        QCOMPARE(qtDialogs_, 0);
    }

    void hxPickCancelIsFinal()
    {
        FilePicker picker(backends(writeHxPick(1, {})));
        const auto [paths, backend] = run(picker, {PickRequest::Kind::Folder, {}, {}, {}, {}, {}});
        QCOMPARE(backend, PickBackend::HxPick);
        QVERIFY(paths.isEmpty());
        QCOMPARE(qtDialogs_, 0);
    }

    void qtDialogOnlyWhenNothingElse()
    {
        FilePicker picker(backends(tmp_.filePath(QStringLiteral("no-such-hx-pick"))));
        const auto [paths, backend] = run(picker, {PickRequest::Kind::Folder, {}, {}, {}, {}, {}});
        QCOMPARE(backend, PickBackend::QtDialog);
        QCOMPARE(paths, QStringList{QStringLiteral("/from/qt")});
        QCOMPARE(qtDialogs_, 1);
    }
};

QTEST_GUILESS_MAIN(TstFilePicker)
#include "tst_filepicker.moc"
