// FilePicker: every file / folder pick in the app, exposed to QML as `picker`. Tries, in order:
//   1. xdg-desktop-portal FileChooser on the session bus (routed to HX-Erabu on the owner's desktop),
//   2. `hx-pick` from PATH when the portal is unavailable,
//   3. Qt's own dialog, only when neither answers.
// A cancel at any step is final: it never opens the next one.
//   picker.chooseFolder(qsTr("选择保存目录"), dir, paths => { if (paths.length) dir = paths[0] })
//   picker.openFiles(qsTr("打开种子"), "", [{ name: "种子", patterns: ["*.torrent"] }], true, paths => …)
//   picker.saveFile(qsTr("导出 TXT"), "/home/me/tasks.txt", [{ name: "文本", patterns: ["*.txt"] }], paths => …)
#pragma once

#include "PickRequest.h"

#include <QDBusConnection>
#include <QJSValue>
#include <QObject>
#include <QVariantList>

namespace hxidm::app {

class FilePicker : public QObject {
    Q_OBJECT
public:
    struct Backends {
        QDBusConnection bus = QDBusConnection::sessionBus();
        QString hxPick;   // absolute path of hx-pick, empty = none
        std::function<void(const PickRequest &, QObject *owner, PickDone)> qtDialog;
    };
    static Backends systemBackends();

    explicit FilePicker(QObject *parent = nullptr);
    FilePicker(Backends backends, QObject *parent = nullptr);

    // Calls done once with the chosen local paths (empty = cancelled) and the backend that answered.
    void pick(const PickRequest &request, std::function<void(const QStringList &, PickBackend)> done);

    Q_INVOKABLE void chooseFolder(const QString &title, const QString &start, const QJSValue &onPicked);
    Q_INVOKABLE void openFiles(const QString &title, const QString &start, const QVariantList &filters, bool multiple,
                               const QJSValue &onPicked);
    Q_INVOKABLE void saveFile(const QString &title, const QString &startPath, const QVariantList &filters,
                              const QJSValue &onPicked);

private:
    void runHxPick(const PickRequest &request, PickDone done);
    void pickForQml(const PickRequest &request, const QJSValue &onPicked);

    Backends backends_;
};

QStringList hxPickArguments(const PickRequest &request);
void openQtDialog(const PickRequest &request, QObject *owner, PickDone done);

} // namespace hxidm::app
