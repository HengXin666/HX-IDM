// Qt plugin wrapper of the unpack hook (unpackhook.h): settings page, configure, and taskNote, which PluginHost
// forwards into the task's log. Loaded by PluginHost from <app>/plugins.
#pragma once

#include "unpackhook.h"

#include <hxidm/plugin.h>

class UnpackPlugin : public QObject, public hxidm::Plugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID HxIdmPlugin_iid FILE "unpack.json")
    Q_INTERFACES(hxidm::Plugin)
public:
    UnpackPlugin();
    hxidm::PluginInfo info() const override;
    void configure(const QJsonObject &settings) override;
    QList<hxidm::Hook *> hooks() override { return {&m_hook}; }

signals:
    void taskNote(quint64 taskId, const QString &line);

private:
    hxidm::unpack::UnpackHook m_hook;
};
