// `hxidm-cli browser-tabs`: what the browser-session plugin reads from this machine's Firefox, without the app.
// Lists the profile, the open tabs and, with --cookies-for URL, the names of the cookies that url would get
// (never their values). For checking the plugin on a real profile; it only reads copies.
#pragma once

#include <QTextStream>

namespace hxidm::cli {

int browserTabs(const QString &profile, const QStringList &cookieUrls, bool json, QTextStream &out, QTextStream &err);

} // namespace hxidm::cli
