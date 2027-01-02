// Qt plugin wrapper of the Firefox session reader (plugins/browser-session): one CookieSource that gives tasks and
// resolvers the user's Firefox login and lists the open tabs for the 浏览器 page. docs/plugins/browser-session.md.
#pragma once

#include "firefoxsession.h"

#include <hxidm/plugin.h>

class BrowserSessionPlugin : public QObject, public hxidm::Plugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID HxIdmPlugin_iid FILE "browser-session.json")
    Q_INTERFACES(hxidm::Plugin)
public:
    hxidm::PluginInfo info() const override;
    void configure(const QJsonObject &settings) override;
    QList<hxidm::CookieSource *> cookieSources() override { return {&m_session}; }

private:
    hxidm::browser::FirefoxSession m_session;
};
