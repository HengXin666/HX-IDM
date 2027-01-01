#include "FilePicker.h"

#include "PortalFileChooser.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QLoggingCategory>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>

Q_LOGGING_CATEGORY(lcPicker, "hxidm.picker")

namespace hxidm::app {

namespace {
QList<PickFilter> filtersFromQml(const QVariantList &list)
{
    QList<PickFilter> out;
    for (const QVariant &v : list) {
        const QVariantMap m = v.toMap();
        PickFilter f{m.value(QStringLiteral("name")).toString(), m.value(QStringLiteral("patterns")).toStringList()};
        if (!f.patterns.isEmpty())
            out.append(f);
    }
    return out;
}

QString qtNameFilters(const QList<PickFilter> &filters)
{
    QStringList out;
    for (const PickFilter &f : filters)
        out.append(QStringLiteral("%1 (%2)").arg(f.name, f.patterns.join(QLatin1Char(' '))));
    return out.join(QStringLiteral(";;"));
}
} // namespace

FilePicker::Backends FilePicker::systemBackends()
{
    Backends b;
    b.hxPick = QStandardPaths::findExecutable(QStringLiteral("hx-pick"));
    b.qtDialog = openQtDialog;
    return b;
}

FilePicker::FilePicker(QObject *parent) : FilePicker(systemBackends(), parent) {}

FilePicker::FilePicker(Backends backends, QObject *parent) : QObject(parent), backends_(std::move(backends)) {}

void FilePicker::pick(const PickRequest &request, std::function<void(const QStringList &, PickBackend)> done)
{
    PortalFileChooser::start(backends_.bus, request, this, [this, request, done](PickOutcome o, const QStringList &paths) {
        if (o == PickOutcome::Picked)
            return done(paths, PickBackend::Portal);
        runHxPick(request, [this, request, done](PickOutcome o, const QStringList &paths) {
            if (o == PickOutcome::Picked)
                return done(paths, PickBackend::HxPick);
            qCWarning(lcPicker) << "no portal FileChooser and no hx-pick; using Qt's dialog";
            if (!backends_.qtDialog)
                return done({}, PickBackend::QtDialog);
            backends_.qtDialog(request, this, [done](PickOutcome, const QStringList &paths) {
                done(paths, PickBackend::QtDialog);
            });
        });
    });
}

QStringList hxPickArguments(const PickRequest &request)
{
    using Kind = PickRequest::Kind;
    QStringList args;
    switch (request.kind) {
    case Kind::Folder: args << QStringLiteral("--getexistingdirectory"); break;
    case Kind::SaveFile: args << QStringLiteral("--getsavefilename"); break;
    case Kind::OpenFiles: args << QStringLiteral("--getopenfilename") << QStringLiteral("--multiple"); break;
    case Kind::OpenFile: args << QStringLiteral("--getopenfilename"); break;
    }
    args << QStringLiteral("--separate-output");
    if (!request.title.isEmpty())
        args << QStringLiteral("--title") << request.title;
    QString start = request.folder.isEmpty() ? QDir::homePath() : request.folder;
    if (request.kind == Kind::SaveFile && !request.name.isEmpty())
        start = QDir(start).filePath(request.name);
    args << start;
    if (request.kind != Kind::Folder && !request.filters.isEmpty()) {
        QStringList lines;   // kdialog style: "*.a *.b|Name" per line
        for (const PickFilter &f : request.filters)
            lines.append(f.patterns.join(QLatin1Char(' ')) + QLatin1Char('|') + f.name);
        args << lines.join(QLatin1Char('\n'));
    }
    return args;
}

void FilePicker::runHxPick(const PickRequest &request, PickDone done)
{
    if (backends_.hxPick.isEmpty())
        return done(PickOutcome::Unavailable, {});
    auto *proc = new QProcess(this);
    proc->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    auto finished = std::make_shared<bool>(false);
    auto end = [proc, done, finished](PickOutcome o, const QStringList &paths) {
        if (std::exchange(*finished, true))
            return;
        proc->deleteLater();
        done(o, paths);
    };
    connect(proc, &QProcess::errorOccurred, this, [end](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            end(PickOutcome::Unavailable, {});
    });
    connect(proc, &QProcess::finished, this, [proc, end](int code, QProcess::ExitStatus status) {
        if (status != QProcess::NormalExit || (code != 0 && code != 1))
            return end(PickOutcome::Unavailable, {});   // 1 is kdialog's cancel; anything else is a broken hx-pick
        QStringList paths;
        if (code == 0)
            for (const QString &line : QString::fromLocal8Bit(proc->readAllStandardOutput()).split(QLatin1Char('\n')))
                if (!line.trimmed().isEmpty())
                    paths.append(line);
        end(PickOutcome::Picked, paths);
    });
    proc->start(backends_.hxPick, hxPickArguments(request));
}

void openQtDialog(const PickRequest &request, QObject *owner, PickDone done)
{
    using Kind = PickRequest::Kind;
    if (!qobject_cast<QApplication *>(QCoreApplication::instance()))
        return done(PickOutcome::Unavailable, {});
    auto *dlg = new QFileDialog(nullptr, request.title, request.folder);
    QObject::connect(owner, &QObject::destroyed, dlg, &QObject::deleteLater);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    switch (request.kind) {
    case Kind::Folder: dlg->setFileMode(QFileDialog::Directory); dlg->setOption(QFileDialog::ShowDirsOnly); break;
    case Kind::OpenFiles: dlg->setFileMode(QFileDialog::ExistingFiles); break;
    case Kind::OpenFile: dlg->setFileMode(QFileDialog::ExistingFile); break;
    case Kind::SaveFile:
        dlg->setAcceptMode(QFileDialog::AcceptSave);
        dlg->selectFile(request.name);
        break;
    }
    if (!request.filters.isEmpty() && request.kind != Kind::Folder)
        dlg->setNameFilter(qtNameFilters(request.filters));
    QObject::connect(dlg, &QFileDialog::finished, dlg, [dlg, done](int result) {
        done(PickOutcome::Picked, result == QDialog::Accepted ? dlg->selectedFiles() : QStringList{});
    });
    dlg->open();
}

void FilePicker::pickForQml(const PickRequest &request, const QJSValue &onPicked)
{
    pick(request, [onPicked](const QStringList &paths, PickBackend) {
        if (QJSValue cb = onPicked; cb.isCallable())
            cb.call({QJSValue(paths.join(QLatin1Char('\n')))});
    });
}

void FilePicker::chooseFolder(const QString &title, const QString &start, const QJSValue &onPicked)
{
    pickForQml({PickRequest::Kind::Folder, title, start, {}, {}, {}}, onPicked);
}

void FilePicker::openFiles(const QString &title, const QString &start, const QVariantList &filters, bool multiple,
                           const QJSValue &onPicked)
{
    pickForQml({multiple ? PickRequest::Kind::OpenFiles : PickRequest::Kind::OpenFile, title, start, {},
                filtersFromQml(filters), {}},
               onPicked);
}

void FilePicker::saveFile(const QString &title, const QString &startPath, const QVariantList &filters,
                          const QJSValue &onPicked)
{
    const QFileInfo fi(startPath);
    pickForQml({PickRequest::Kind::SaveFile, title, fi.absolutePath(), fi.fileName(), filtersFromQml(filters), {}},
               onPicked);
}

} // namespace hxidm::app
