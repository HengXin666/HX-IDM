// Qt plugin hx.uc: the UC网盘 profile of the Quark share engine (same API at pc-api.uc.cn, pr=UCBrowser).
#pragma once

#include "familyplugin.h"

class UcPlugin : public hxidm::quark::FamilyPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID HxIdmPlugin_iid FILE "uc.json")
    Q_INTERFACES(hxidm::Plugin)
public:
    UcPlugin() : FamilyPlugin(hxidm::quark::Profile::uc()) {}
};
