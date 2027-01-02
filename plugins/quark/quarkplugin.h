// Qt plugin hx.quark: the Quark profile of the share engine (plugins/quark). Loaded by PluginHost from <app>/plugins.
#pragma once

#include "familyplugin.h"

class QuarkPlugin : public hxidm::quark::FamilyPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID HxIdmPlugin_iid FILE "quark.json")
    Q_INTERFACES(hxidm::Plugin)
public:
    QuarkPlugin() : FamilyPlugin(hxidm::quark::Profile::quark()) {}
};
