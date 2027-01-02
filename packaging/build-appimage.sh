#!/usr/bin/env bash
# Builds dist/HX-IDM-<version>-x86_64.AppImage and dist/SHA256SUMS (CI only: .github/workflows/appimage.yml).
# hxidm (Release) with its Qt deployed by linuxdeploy + linuxdeploy-plugin-qt (Quick, Widgets, DBus, Sql, the QML that
# qml/ and HX-UI-Qt import, wayland/offscreen platforms; no xcb, the owner forbids X11, and the fcitx5 input
# method plugin built by packaging/build-fcitx5-qt.sh), libtorrent-rasterbar, libcurl and OpenSSL as linked,
# the example plugins in usr/bin/plugins (the app scans <applicationDirPath>/plugins), packed by appimagetool.
# Tools are pinned and sha256-checked (same releases as HX-MiteMite).
#
# Environment:
#   HXIDM_EXPECT_VERSION   fail unless project(VERSION) in CMakeLists.txt equals this
#   HXIDM_RELEASE          ON for a release (CI: only on a v* tag): the plain version, no git build id (default OFF)
#   BUILD_DIR, DIST_DIR    default build/appimage and dist
#   HXIDM_APPIMAGE_TOOLS   cache dir for the downloaded tools (default $BUILD_DIR/tools)
#   QMAKE                  qmake of the Qt to deploy (default: $QT_ROOT_DIR/bin/qmake, qmake6 or qmake)
#   FCITX5_QT_PREFIX       an install of the fcitx5-qt plugin built against that Qt (default: build it into
#                          $BUILD_DIR/fcitx5-qt; needs extra-cmake-modules); HXIDM_NO_FCITX=1 skips it
#   FETCHCONTENT_SOURCE_DIR_HXUIQT  build against a local HX-UI-Qt checkout (CI: the workflow's hxui_ref)
# shellcheck disable=SC2016  # '$ORIGIN' is for patchelf, not the shell
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd -- "${HERE}/.." && pwd)"

ARCH=x86_64
LINUXDEPLOY_VERSION=1-alpha-20251107-1
LINUXDEPLOY_SHA256=c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
LINUXDEPLOY_QT_VERSION=1-alpha-20250213-1
LINUXDEPLOY_QT_SHA256=15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724
APPIMAGETOOL_VERSION=1.9.1
APPIMAGETOOL_SHA256=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0

BUILD_DIR="${BUILD_DIR:-${ROOT}/build/appimage}"
DIST_DIR="${DIST_DIR:-${ROOT}/dist}"
TOOLS="${HXIDM_APPIMAGE_TOOLS:-${BUILD_DIR}/tools}"
APPDIR="${BUILD_DIR}/AppDir"

log() { printf '\033[1m==> %s\033[0m\n' "$*"; }
die() { echo "error: $*" >&2; exit 1; }

VERSION="$(sed -nE 's/^project\(HX-IDM VERSION ([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' "${ROOT}/CMakeLists.txt")"
[[ -n "${VERSION}" ]] || die "could not read project(VERSION) from CMakeLists.txt"
if [[ -n "${HXIDM_EXPECT_VERSION:-}" && "${HXIDM_EXPECT_VERSION}" != "${VERSION}" ]]; then
    die "version mismatch: expected ${HXIDM_EXPECT_VERSION}, CMakeLists.txt says ${VERSION}"
fi
OUTPUT_NAME="HX-IDM-${VERSION}-${ARCH}.AppImage"

fetch() { # fetch <url> <sha256> <dest>: download once into the tools cache, always verify
    local url="$1" sum="$2" dest="$3"
    if [[ ! -f "${dest}" ]] || ! echo "${sum}  ${dest}" | sha256sum -c --status; then
        log "download ${url}"
        curl --fail --silent --show-error --location --retry 3 --output "${dest}.tmp" "${url}"
        mv "${dest}.tmp" "${dest}"
    fi
    echo "${sum}  ${dest}" | sha256sum -c --quiet || die "sha256 mismatch for ${url}"
}

find_qmake() {
    if [[ -n "${QMAKE:-}" ]]; then printf '%s' "${QMAKE}"; return; fi
    if [[ -n "${QT_ROOT_DIR:-}" && -x "${QT_ROOT_DIR}/bin/qmake" ]]; then printf '%s' "${QT_ROOT_DIR}/bin/qmake"; return; fi
    command -v qmake6 || command -v qmake || die "no qmake found; set QMAKE or QT_ROOT_DIR"
}

# hxidm has no install rules: the executable, the example plugins, the desktop entry and the icon are staged by hand
stage_app() {
    local build="$1"
    mkdir -p "${APPDIR}/usr/bin" "${APPDIR}/usr/share/applications" "${APPDIR}/usr/share/icons/hicolor/scalable/apps"
    install -m 0755 "${build}/src/app/hxidm" "${APPDIR}/usr/bin/hxidm"
    if [[ -x "${build}/cli/hxidm-cli" ]]; then install -m 0755 "${build}/cli/hxidm-cli" "${APPDIR}/usr/bin/hxidm-cli"; fi
    [[ -d "${build}/plugins-dist" ]] || die "no ${build}/plugins-dist (HXIDM_PLUGIN_OUTPUT_DIR)"
    cp -r "${build}/plugins-dist" "${APPDIR}/usr/bin/plugins"
    # the bundled entry runs the binary; install-appimage.sh points Exec at ~/Apps/HX-IDM.AppImage
    sed -E 's|^Exec=.*|Exec=hxidm %U|; s|^TryExec=.*|TryExec=hxidm|' "${HERE}/hx-idm.desktop" \
        > "${APPDIR}/usr/share/applications/hx-idm.desktop"
    install -m 0644 "${HERE}/hx-idm.svg" "${APPDIR}/usr/share/icons/hicolor/scalable/apps/hx-idm.svg"
    stage_png_icons
}

# hand-made PNGs per size (the small ones are tighter crops of the mascot, not scaled-down copies)
stage_png_icons() {
    local png n
    for png in "${HERE}"/icons/hx-idm-*.png; do
        n="$(basename -- "${png}" .png)"; n="${n#hx-idm-}"
        install -D -m 0644 "${png}" "${APPDIR}/usr/share/icons/hicolor/${n}x${n}/apps/hx-idm.png"
    done
}

# linuxdeploy-plugin-qt deploys every SQL driver and fails on those whose client library is absent (mimer, oci...);
# HX-IDM uses SQLite only, so the others are moved aside while it runs (CMake's find_package needs them in place)
hide_sql_drivers() {
    local dir="$1/sqldrivers" stash="${BUILD_DIR}/sqldrivers-hidden" f
    [[ -d "${dir}" ]] || return 0
    mkdir -p "${stash}"
    for f in "${dir}"/libqsql*.so; do
        [[ -e "${f}" && "$(basename -- "${f}")" != libqsqlite.so ]] && mv -f "${f}" "${stash}/"
    done
    trap 'mv -f "'"${stash}"'"/*.so "'"${dir}"'"/ 2>/dev/null || true' EXIT
}

deploy_wayland_integrations() { # linuxdeploy-plugin-qt leaves out xdg-shell and the EGL client integration
    local plugdir="$1" qtlibs="$2" dir lib
    for dir in wayland-shell-integration wayland-graphics-integration-client wayland-decoration-client; do
        [[ -d "${plugdir}/${dir}" ]] || continue
        mkdir -p "${APPDIR}/usr/plugins/${dir}"
        cp -L "${plugdir}/${dir}"/*.so "${APPDIR}/usr/plugins/${dir}/"
        patchelf --set-rpath '$ORIGIN/../../lib' "${APPDIR}/usr/plugins/${dir}"/*.so
    done
    for lib in libQt6WaylandEglClientHwIntegration.so.6 libQt6WlShellIntegration.so.6; do
        [[ -e "${qtlibs}/${lib}" && ! -e "${APPDIR}/usr/lib/${lib}" ]] || continue
        cp -L "${qtlibs}/${lib}" "${APPDIR}/usr/lib/"
        patchelf --set-rpath '$ORIGIN' "${APPDIR}/usr/lib/${lib}"
    done
}

# No X11 in the AppImage (the owner: 禁止用 X11): linuxdeploy-plugin-qt always deploys the xcb platform plugin with
# QtGui, so it and everything only it needs are removed again. Wayland and offscreen stay
strip_x11() {
    local f
    rm -f "${APPDIR}"/usr/plugins/platforms/libqxcb*.so
    rm -rf "${APPDIR}/usr/plugins/xcbglintegrations"
    # linuxdeploy copies each library's copyright into usr/share/doc/<package>
    rm -rf "${APPDIR}"/usr/share/doc/libxcb* "${APPDIR}"/usr/share/doc/libx11* "${APPDIR}"/usr/share/doc/libxkbcommon-x11*
    for f in "${APPDIR}"/usr/lib/libQt6XcbQpa.so* "${APPDIR}"/usr/lib/libxcb*.so* "${APPDIR}"/usr/lib/libX*.so* \
        "${APPDIR}"/usr/lib/libxkbcommon-x11.so* "${APPDIR}"/usr/lib/libSM.so* "${APPDIR}"/usr/lib/libICE.so*; do
        [[ -e "${f}" ]] && { echo "drop ${f#"${APPDIR}"/}"; rm -f "${f}"; }
    done
    return 0
}

# Text fields' input method: Qt's wayland plugin speaks text-input-v3 itself (hxidm asks for
# QT_IM_MODULES="wayland;fcitx", src/app/ImEnv.h); the fcitx5 plugin, built against the bundled Qt without X11, is
# the fallback when the compositor offers no text-input
deploy_fcitx() {
    local prefix="$1" plugin
    plugin="$(find "${prefix}" -name libfcitx5platforminputcontextplugin.so -print -quit 2>/dev/null || true)"
    [[ -n "${plugin}" ]] || die "no fcitx5 plugin in ${prefix}"
    mkdir -p "${APPDIR}/usr/plugins/platforminputcontexts"
    cp -L "${plugin}" "${APPDIR}/usr/plugins/platforminputcontexts/"
    patchelf --set-rpath '$ORIGIN/../../lib' "${APPDIR}/usr/plugins/platforminputcontexts/libfcitx5platforminputcontextplugin.so"
}

verify_appdir() {
    local f missing=0 out bad
    log "check AppDir"
    for f in usr/bin/hxidm usr/bin/qt.conf usr/bin/plugins/libhxidm_hello_hook.so usr/bin/plugins/libhxidm_quark.so usr/bin/plugins/libhxidm_browser_session.so \
        usr/bin/plugins/libhxidm_uc.so usr/bin/plugins/libhxidm_baidu.so usr/bin/plugins/libhxidm_unpack.so \
        usr/bin/plugins/quark/quark-unpack.py \
        usr/bin/plugins/generic-media-sniffer/manifest.json usr/bin/plugins/mirror-list/main.js \
        usr/bin/plugins/mikuclub/main.js usr/bin/plugins/lanzou/main.js usr/bin/plugins/tianyi/main.js \
        usr/lib/libQt6Quick.so.6 usr/lib/libQt6DBus.so.6 usr/lib/libQt6HttpServer.so.6 usr/lib/libQt6WebSockets.so.6 \
        usr/lib/libQt6WaylandClient.so.6 usr/plugins/platforms/libqoffscreen.so \
        usr/plugins/sqldrivers/libqsqlite.so usr/plugins/wayland-shell-integration/libxdg-shell.so \
        usr/qml/QtQuick/Controls/Basic usr/qml/QtQuick/Layouts usr/qml/QtQuick/Shapes usr/qml/QtQuick/Effects usr/qml/QtQuick/Dialogs \
        usr/share/applications/hx-idm.desktop usr/share/icons/hicolor/scalable/apps/hx-idm.svg; do
        if [[ ! -e "${APPDIR}/${f}" ]]; then echo "missing: ${f}" >&2; missing=1; fi
    done
    compgen -G "${APPDIR}/usr/plugins/platforms/libqwayland*.so" >/dev/null \
        || { echo "missing: usr/plugins/platforms/libqwayland*.so" >&2; missing=1; }
    bad="$(find "${APPDIR}/usr/lib" "${APPDIR}/usr/plugins" \( -name 'libqxcb*' -o -name 'libQt6XcbQpa*' -o -name 'libxcb*' \
        -o -name 'libX11*' -o -path '*xcbglintegrations*' \) -print)"
    [[ -z "${bad}" ]] || { echo "X11 left in the AppDir:" >&2; echo "${bad}" >&2; missing=1; }
    if [[ "${HXIDM_NO_FCITX:-0}" != 1 && ! -e "${APPDIR}/usr/plugins/platforminputcontexts/libfcitx5platforminputcontextplugin.so" ]]; then
        echo "missing: usr/plugins/platforminputcontexts/libfcitx5platforminputcontextplugin.so" >&2; missing=1
    fi
    compgen -G "${APPDIR}/usr/lib/libtorrent-rasterbar.so*" >/dev/null || { echo "missing: libtorrent-rasterbar" >&2; missing=1; }
    compgen -G "${APPDIR}/usr/lib/libcurl.so*" >/dev/null || { echo "missing: libcurl" >&2; missing=1; }
    bad="$(grep -cE '^(Plugins|Qml2Imports|QmlImports)' "${APPDIR}/usr/bin/qt.conf" || true)"
    [[ "${bad}" -ge 2 ]] || { echo "qt.conf does not name Plugins and QML imports:" >&2; cat "${APPDIR}/usr/bin/qt.conf" >&2; missing=1; }
    while IFS= read -r -d '' f; do
        file -b "${f}" | grep -q '^ELF' || continue
        out="$(env -u LD_LIBRARY_PATH ldd "${f}" 2>&1 || true)"
        if grep -q 'not found' <<<"${out}"; then
            echo "unresolved in ${f#"${APPDIR}"/}:" >&2; grep 'not found' <<<"${out}" >&2; missing=1
        fi
        bad="$(grep -E 'lib(Qt6|icu|torrent-rasterbar|curl)[^ ]* => ' <<<"${out}" | grep -v -F "${APPDIR}/" || true)"
        if [[ -n "${bad}" ]]; then echo "resolves outside the AppDir in ${f#"${APPDIR}"/}:" >&2; echo "${bad}" >&2; missing=1; fi
    done < <(find "${APPDIR}/usr" -type f \( -name '*.so*' -o -path '*/usr/bin/*' \) -print0)
    [[ "${missing}" -eq 0 ]] || die "AppDir check failed"
    echo "AppDir ok: $(find "${APPDIR}/usr/lib" -name '*.so*' | wc -l) libs, $(find "${APPDIR}/usr/plugins" -name '*.so' | wc -l) Qt plugins, $(du -sh "${APPDIR}" | cut -f1)"
}

main() {
    mkdir -p "${BUILD_DIR}" "${DIST_DIR}" "${TOOLS}"
    rm -rf "${APPDIR}"

    local ld="${TOOLS}/linuxdeploy-${ARCH}.AppImage" ldqt="${TOOLS}/linuxdeploy-plugin-qt-${ARCH}.AppImage"
    local ait="${TOOLS}/appimagetool-${ARCH}.AppImage"
    fetch "https://github.com/linuxdeploy/linuxdeploy/releases/download/${LINUXDEPLOY_VERSION}/linuxdeploy-${ARCH}.AppImage" \
        "${LINUXDEPLOY_SHA256}" "${ld}"
    fetch "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/${LINUXDEPLOY_QT_VERSION}/linuxdeploy-plugin-qt-${ARCH}.AppImage" \
        "${LINUXDEPLOY_QT_SHA256}" "${ldqt}"
    fetch "https://github.com/AppImage/appimagetool/releases/download/${APPIMAGETOOL_VERSION}/appimagetool-${ARCH}.AppImage" \
        "${APPIMAGETOOL_SHA256}" "${ait}"
    chmod +x "${ld}" "${ldqt}" "${ait}"

    local qmake qt_prefix qt_libs plugdir build="${BUILD_DIR}/qt"
    qmake="$(find_qmake)"
    qt_prefix="$("${qmake}" -query QT_INSTALL_PREFIX)"
    qt_libs="$("${qmake}" -query QT_INSTALL_LIBS)"
    plugdir="$("${qmake}" -query QT_INSTALL_PLUGINS)"

    log "hxidm ${VERSION} (Release, HXIDM_RELEASE=${HXIDM_RELEASE:-OFF}) against Qt $("${qmake}" -query QT_VERSION)"
    cmake -S "${ROOT}" -B "${build}" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="${qt_prefix}" \
        -DHXIDM_BUILD_TESTS=OFF -DHXIDM_RELEASE="${HXIDM_RELEASE:-OFF}" \
        ${FETCHCONTENT_SOURCE_DIR_HXUIQT:+-DFETCHCONTENT_SOURCE_DIR_HXUIQT="${FETCHCONTENT_SOURCE_DIR_HXUIQT}"}
    cmake --build "${build}"
    stage_app "${build}"
    hide_sql_drivers "${plugdir}"

    log "linuxdeploy (Qt plugins, QML from qml/ and HX-UI-Qt, libtorrent / curl / OpenSSL)"
    local platforms="" hxui_qml p
    for p in libqwayland.so libqwayland-egl.so libqwayland-generic.so libqoffscreen.so; do
        if [[ -f "${plugdir}/platforms/${p}" ]]; then platforms="${platforms:+${platforms};}${p}"; fi
    done
    hxui_qml="${FETCHCONTENT_SOURCE_DIR_HXUIQT:-${build}/_deps/hxuiqt-src}/src/qml"
    (
        cd "${BUILD_DIR}"
        export APPIMAGE_EXTRACT_AND_RUN=1 # CI runners have no FUSE
        export ARCH VERSION QMAKE="${qmake}"
        # HX-UI-Qt is linked statically; scan its QML too so the Qt modules it imports get deployed
        export QML_SOURCES_PATHS="${ROOT}/qml:${hxui_qml}"
        export EXTRA_PLATFORM_PLUGINS="${platforms}"
        export LD_LIBRARY_PATH="${qt_libs}${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}"
        export PATH="${TOOLS}:${PATH}"
        ln -sf "${ldqt}" "${TOOLS}/linuxdeploy-plugin-qt"
        local extra=()
        if [[ -x "${APPDIR}/usr/bin/hxidm-cli" ]]; then extra+=(--executable "${APPDIR}/usr/bin/hxidm-cli"); fi
        "${ld}" --appdir "${APPDIR}" \
            --executable "${APPDIR}/usr/bin/hxidm" "${extra[@]}" \
            --deploy-deps-only "${APPDIR}/usr/bin/plugins" \
            --desktop-file "${APPDIR}/usr/share/applications/hx-idm.desktop" \
            --icon-file "${HERE}/hx-idm.svg" \
            --custom-apprun "${HERE}/AppRun" \
            --plugin qt
    )
    # HX-IDM's C++ plugins live in usr/bin/plugins: resolve Qt from usr/lib
    find "${APPDIR}/usr/bin/plugins" -maxdepth 1 -name '*.so' -exec patchelf --set-rpath '$ORIGIN/../../lib' {} +
    deploy_wayland_integrations "${plugdir}" "${qt_libs}"
    strip_x11
    if [[ "${HXIDM_NO_FCITX:-0}" != 1 ]]; then
        local fcitx_prefix="${FCITX5_QT_PREFIX:-${BUILD_DIR}/fcitx5-qt}"
        if [[ -z "$(find "${fcitx_prefix}" -name libfcitx5platforminputcontextplugin.so -print -quit 2>/dev/null)" ]]; then
            QMAKE="${qmake}" "${HERE}/build-fcitx5-qt.sh" "${fcitx_prefix}"
        fi
        deploy_fcitx "${fcitx_prefix}"
    fi
    stage_png_icons
    rm -f "${APPDIR}/.DirIcon"
    cp "${APPDIR}/usr/share/icons/hicolor/256x256/apps/hx-idm.png" "${APPDIR}/.DirIcon"
    echo "hx-idm ${VERSION} $(git -C "${ROOT}" describe --always --dirty 2>/dev/null || echo unknown)" \
        > "${APPDIR}/usr/share/hx-idm-bundle.txt"
    verify_appdir

    log "appimagetool -> ${OUTPUT_NAME}"
    APPIMAGE_EXTRACT_AND_RUN=1 ARCH="${ARCH}" "${ait}" --no-appstream "${APPDIR}" "${BUILD_DIR}/${OUTPUT_NAME}"
    mv -f "${BUILD_DIR}/${OUTPUT_NAME}" "${DIST_DIR}/${OUTPUT_NAME}"
    (cd "${DIST_DIR}" && sha256sum "${OUTPUT_NAME}" > SHA256SUMS)
    log "done: ${DIST_DIR}/${OUTPUT_NAME}"
    cat "${DIST_DIR}/SHA256SUMS"
}

main "$@"
