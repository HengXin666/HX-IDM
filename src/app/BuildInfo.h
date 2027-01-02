// What this build is, from <hxidm/version.h> (cmake/HxidmVersion.cmake: project(VERSION) + git).
// QML reads it as the context property `build`: { version, rev, commit, id, full, dirty, release, short }.
#pragma once

#include <hxidm/version.h>

#include <QString>
#include <QVariantMap>

namespace hxidm::app {

// "v0.2.0 · r123" for the sidebar; "v0.2.0" for a release build (HXIDM_RELEASE) or one without a git revision
inline QString shortVersion()
{
    const QString rev = HXIDM_RELEASE ? QString() : QStringLiteral(HXIDM_BUILD_REV);
    return QStringLiteral("v" HXIDM_VERSION) + (rev.isEmpty() ? QString() : QStringLiteral(" · r") + rev);
}

inline QVariantMap buildInfo()
{
    return {{QStringLiteral("version"), QStringLiteral(HXIDM_VERSION)},
            {QStringLiteral("rev"), QStringLiteral(HXIDM_BUILD_REV)},
            {QStringLiteral("commit"), QStringLiteral(HXIDM_BUILD_COMMIT)},
            {QStringLiteral("id"), QStringLiteral(HXIDM_BUILD_ID)},
            {QStringLiteral("full"), QStringLiteral(HXIDM_VERSION_FULL)},
            {QStringLiteral("dirty"), HXIDM_BUILD_DIRTY != 0},
            {QStringLiteral("release"), HXIDM_RELEASE != 0},
            {QStringLiteral("short"), shortVersion()}};
}

} // namespace hxidm::app
