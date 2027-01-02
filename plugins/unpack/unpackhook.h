// 下载完自动解压: a Hook that, when a download completes (every task of a group: options group.name; a volume set: all
// its volumes), unpacks the archives among its files with HX-Erabu's CLI (unpacker.h). Settings: erabuPath,
// passwords (default passwords, secret), deleteArchives. Task meta read: options["unpack.password"]
// (several separated by \n), options["group.name"]. docs/plugins/unpack.md.
//
// Reports each step as taskNote(taskId, line) ("解压中：…", "已解压：… → …", "需要密码：…", "密码错误：…", "等待分卷：…",
// "解压失败：…"); the plugin host forwards a C++ plugin's taskNote signal into the task's log.
#pragma once

#include "unpacker.h"

#include <hxidm/plugin.h>

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QSet>

namespace hxidm::unpack {

struct Settings {
    QString erabuPath;        // empty = ~/Apps/HX-Erabu.AppImage or hx-erabu on PATH
    QStringList passwords;    // tried after the task's own
    bool deleteArchives = false;
    static Settings fromJson(const QJsonObject &o);
};

// The downloaded files of a task, absolute (wanted files of a multi-file task, else the single file)
QStringList taskFiles(const TaskSnapshot &task);
QStringList taskPasswords(const TaskSpec &spec);
QString taskGroup(const TaskSpec &spec);

class UnpackHook : public QObject, public Hook {
    Q_OBJECT
public:
    explicit UnpackHook(QObject *parent = nullptr) : QObject(parent) {}
    QString id() const override { return QStringLiteral("unpack"); }
    void onEvent(const TaskEvent &event) override;
    void setSettings(const Settings &s);
    bool busy() const { return m_running || !m_jobs.isEmpty(); }

signals:
    void taskNote(quint64 taskId, const QString &line);
    void idle();                 // every queued unpack finished

private:
    struct Group {
        QSet<quint64> pending;   // tasks of the group not finished yet
        QList<quint64> ids;
        QStringList files;
        QStringList passwords;
    };
    struct Job {
        QList<quint64> ids;
        QStringList files;
        QString group;
        QStringList passwords;
    };
    void enqueue(Job job);
    void runNext();
    void retryWaiting(const QStringList &files);

    mutable QMutex m_mutex;      // settings only; events arrive on one thread
    Settings m_settings;
    QHash<QString, Group> m_groups;
    QList<Job> m_jobs;
    QList<Job> m_waiting;        // a volume was missing: tried again when another download lands in its folder
    bool m_running = false;
};

} // namespace hxidm::unpack
