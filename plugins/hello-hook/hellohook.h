// Minimal C++ plugin: a Hook that logs every task event (qInfo, and to settings.logFile when set).
#pragma once

#include <hxidm/plugin.h>

#include <QMutex>
#include <QObject>

class HelloHookPlugin : public QObject, public hxidm::Plugin, public hxidm::Hook {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID HxIdmPlugin_iid FILE "hellohook.json")
    Q_INTERFACES(hxidm::Plugin)
public:
    hxidm::PluginInfo info() const override;
    void configure(const QJsonObject &settings) override;
    QList<hxidm::Hook *> hooks() override { return {this}; }

    QString id() const override { return QStringLiteral("hello"); }
    void onEvent(const hxidm::TaskEvent &event) override;

private:
    QMutex m_mutex;
    QString m_logFile;
};
