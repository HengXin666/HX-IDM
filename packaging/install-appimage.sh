#!/usr/bin/env bash
# Installs a HX-IDM AppImage (built by CI, never here) for the current user. Idempotent; each file is written beside
# its target and renamed over it, so a crash never leaves a half-written one.
#   ~/Apps/HX-IDM.AppImage                                     the AppImage (the one it replaced: HX-IDM.AppImage.old)
#   ~/.local/share/icons/hicolor/scalable/apps/hx-idm.svg      icon (and every NxN PNG the AppImage carries)
#   ~/.local/share/applications/hx-idm.desktop                 desktop entry, Exec= the AppImage, magnet / .torrent
#   ~/.config/systemd/user/hx-idm.service                      resident unit (--start-hidden), enabled, not started
#   ~/.local/share/hx-idm/native-host                          browser native messaging host: the AppImage in
#                                                              --native-messaging mode (starts HX-IDM when needed)
#   ~/.mozilla/native-messaging-hosts/org.hx.idm.json          Firefox host manifest (extension hx-idm@hengxin666);
#                                                              an XDG Firefox (profile in ~/.config/mozilla, no ~/.mozilla)
#                                                              gets ~/.config/mozilla/native-messaging-hosts instead, read
#                                                              by Firefox 164+; ~/.mozilla is never created for it, since
#                                                              a bare ~/.mozilla moves Firefox back to the legacy profile root
#   ~/.config/{chromium,google-chrome,microsoft-edge}/NativeMessagingHosts/org.hx.idm.json
#                                                              only with HXIDM_CHROMIUM_EXTENSION_ID, for installed browsers
# The new AppImage must pass --version before it replaces anything. With --start the service is stopped (SIGTERM:
# downloads pause and save), the task database is copied to <data>/backups/pre-install-<time>/ (newest 3 kept), and
# the new build must stay active without restarting for HXIDM_HEALTH_SECS (10); otherwise the previous AppImage and
# that database copy go back, the database the failed build left is kept beside the copy, and the script fails.
# Usage: packaging/install-appimage.sh [--start] [--default-handler] [HX-IDM-<ver>-x86_64.AppImage]
#        packaging/install-appimage.sh --rollback     swap HX-IDM.AppImage and .old, restart if running
#   --start             also (re)start hx-idm.service now, behind the health gate above
#   --default-handler   make HX-IDM the default app for magnet: links and .torrent files (otherwise the current
#                       default for them is kept, written to mimeapps.list if it was only implicit)
#   (default file: newest HX-IDM-*.AppImage in the current directory, then in dist/)
# Environment: APPS_DIR (default ~/Apps), SYSTEMCTL (default systemctl; false = leave the unit alone),
#   HXIDM_FIREFOX_EXTENSION_ID (default hx-idm@hengxin666),
#   HXIDM_CHROMIUM_EXTENSION_ID (the 32-letter id chrome://extensions shows; unset: no Chromium manifests)
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd -- "${HERE}/.." && pwd)"
APPS_DIR="${APPS_DIR:-${HOME}/Apps}"
DEST="${APPS_DIR}/HX-IDM.AppImage"
DATA_HOME="${XDG_DATA_HOME:-${HOME}/.local/share}"
CONFIG_HOME="${XDG_CONFIG_HOME:-${HOME}/.config}"
ICONS="${DATA_HOME}/icons/hicolor"
DESKTOP_ID=hx-idm.desktop
DESKTOP_DEST="${DATA_HOME}/applications/${DESKTOP_ID}"
UNIT=hx-idm.service
UNIT_DEST="${CONFIG_HOME}/systemd/user/${UNIT}"
MIME_TYPES=(x-scheme-handler/magnet application/x-bittorrent)
SYSTEMCTL="${SYSTEMCTL:-systemctl}"
NATIVE_HOST=org.hx.idm
NATIVE_LAUNCHER="${DATA_HOME}/hx-idm/native-host"
FIREFOX_EXTENSION_ID="${HXIDM_FIREFOX_EXTENSION_ID:-hx-idm@hengxin666}"
CHROMIUM_EXTENSION_ID="${HXIDM_CHROMIUM_EXTENSION_ID:-}"
DATA_DIR="${DATA_HOME}/HX/HX-IDM"   # QStandardPaths::AppDataLocation for HX / HX-IDM
BACKUPS="${DATA_DIR}/backups"
HEALTH_SECS="${HXIDM_HEALTH_SECS:-10}"

log() { printf '\033[1m==> %s\033[0m\n' "$*"; }
die() { echo "error: $*" >&2; exit 1; }

newest() { # newest existing file among the arguments, or nothing
    local f best=""
    for f in "$@"; do [[ -f "${f}" && ( -z "${best}" || "${f}" -nt "${best}" ) ]] && best="${f}"; done
    printf '%s' "${best}"
}

put() { # put <src> <dest> <mode>: copy beside dest, then rename over it
    mkdir -p "$(dirname -- "$2")"
    install -m "$3" "$1" "$2.new"
    mv -f "$2.new" "$2"
}

have_systemd() { command -v "${SYSTEMCTL}" >/dev/null && "${SYSTEMCTL}" --user show-environment >/dev/null 2>&1; }

snapshot_db() { # copy the stopped app's database files to a new backups/pre-install-<time>/; prints that dir
    local snap f
    mkdir -p "${BACKUPS}"
    snap="$(mktemp -d "${BACKUPS}/pre-install-$(date +%Y%m%d-%H%M%S).XXXX")"
    for f in "${DATA_DIR}"/hxidm.sqlite{,-wal,-shm}; do if [[ -f "${f}" ]]; then cp -p "${f}" "${snap}/"; fi; done
    ls -1dt "${BACKUPS}"/pre-install-* | tail -n +4 | xargs -r rm -rf --
    printf '%s' "${snap}"
}

healthy() { # the unit stays active under one MainPID for HEALTH_SECS
    local pid i
    pid="$("${SYSTEMCTL}" --user show -p MainPID --value "${UNIT}")"
    [[ "${pid}" != 0 ]] || return 1
    for ((i = 0; i < HEALTH_SECS; i++)); do
        sleep 1
        "${SYSTEMCTL}" --user is-active --quiet "${UNIT}" || return 1
        [[ "$("${SYSTEMCTL}" --user show -p MainPID --value "${UNIT}")" == "${pid}" ]] || return 1
    done
}

show_journal() {
    command -v journalctl >/dev/null && journalctl --user -u "${UNIT}" -n 20 --no-pager >&2 || true
}

restore_db() { # restore_db <snapshot>: the current files move to <snapshot>/failed, the copy goes back
    local f
    mkdir -p "$1/failed"
    for f in "${DATA_DIR}"/hxidm.sqlite{,-wal,-shm}; do if [[ -f "${f}" ]]; then mv -f "${f}" "$1/failed/"; fi; done
    for f in "$1"/hxidm.sqlite{,-wal,-shm}; do if [[ -f "${f}" ]]; then cp -p "${f}" "${DATA_DIR}/"; fi; done
}

if [[ "${1:-}" == --rollback ]]; then
    [[ -f "${DEST}.old" ]] || die "no previous AppImage (${DEST}.old)"
    log "rollback: ${DEST}.old <-> ${DEST}"
    ln -f "${DEST}" "${DEST}.swap"
    mv -f "${DEST}.old" "${DEST}"
    mv -f "${DEST}.swap" "${DEST}.old"
    if have_systemd && "${SYSTEMCTL}" --user is-active --quiet "${UNIT}"; then
        "${SYSTEMCTL}" --user stop "${UNIT}"
        "${SYSTEMCTL}" --user start "${UNIT}"
        healthy || { show_journal; die "the previous build does not stay up; database copies: ${BACKUPS}"; }
    fi
    echo "rolled back ${DEST} (the newer one is ${DEST}.old; --rollback again to return to it)"
    exit 0
fi

start=0 default_handler=0 src=""
for arg in "$@"; do
    case "${arg}" in
        --start) start=1 ;;
        --default-handler) default_handler=1 ;;
        -h|--help) sed -n '2,29p' "${BASH_SOURCE[0]}"; exit 0 ;;
        -*) die "unknown option ${arg}" ;;
        *) src="${arg}" ;;
    esac
done
if [[ -z "${src}" ]]; then
    src="$(newest ./HX-IDM-*.AppImage)"
    [[ -n "${src}" ]] || src="$(newest "${ROOT}"/dist/HX-IDM-*.AppImage)"
    [[ -n "${src}" ]] || die "no HX-IDM-*.AppImage here or in dist/; pass its path"
fi
[[ -f "${src}" ]] || die "${src}: no such file"
# type 2 AppImages carry "AI\x02" at offset 8
[[ "$(od -An -c -j8 -N3 "${src}" | tr -d ' ')" == 'AI002' ]] || die "${src} is not a type 2 AppImage"
src="$(readlink -f "${src}")"
QT_QPA_PLATFORM=offscreen timeout 60 "${src}" --version >/dev/null 2>&1 \
    || die "${src} does not start (--version failed); nothing was replaced"

log "AppImage -> ${DEST}"
if [[ "${src}" != "$(readlink -f "${DEST}" 2>/dev/null || true)" ]]; then
    [[ -f "${DEST}" ]] && ln -f "${DEST}" "${DEST}.old"
    put "${src}" "${DEST}" 0755
fi
chmod 0755 "${DEST}"

# pull files out of the AppImage without FUSE and without starting the app
tmp="$(mktemp -d)"
trap 'rm -rf "${tmp}"' EXIT
(cd "${tmp}" && "${DEST}" --appimage-extract 'usr/share/*' >/dev/null 2>&1) || true
ext="${tmp}/squashfs-root/usr/share"

log "icons -> ${ICONS}"
icon="${ext}/icons/hicolor/scalable/apps/hx-idm.svg"
[[ -f "${icon}" ]] || icon="${HERE}/hx-idm.svg"
put "${icon}" "${ICONS}/scalable/apps/hx-idm.svg" 0644
for png in "${ext}"/icons/hicolor/*/apps/hx-idm.png; do
    [[ -f "${png}" ]] || continue
    size="$(basename -- "$(dirname -- "$(dirname -- "${png}")")")"
    put "${png}" "${ICONS}/${size}/apps/hx-idm.png" 0644
done

# A new entry for magnet / .torrent would silently win over a system-wide handler that is only the default by
# preference (nothing in mimeapps.list); without --default-handler that handler is written down first, so it stays
previous_defaults=()
if [[ ${default_handler} == 0 ]] && command -v xdg-mime >/dev/null; then
    for t in "${MIME_TYPES[@]}"; do
        prev="$(xdg-mime query default "${t}" 2>/dev/null || true)"
        if [[ -n "${prev}" && "${prev}" != "${DESKTOP_ID}" ]]; then previous_defaults+=("${t}=${prev}"); fi
    done
fi

log "desktop entry -> ${DESKTOP_DEST}"
entry="${ext}/applications/${DESKTOP_ID}"
[[ -f "${entry}" ]] || entry="${HERE}/${DESKTOP_ID}"
awk -v dest="${DEST}" '
    /^Exec=/ { print "Exec=" dest " %U"; next }
    /^TryExec=/ { print "TryExec=" dest; next }
    /^X-AppImage-/ { next }
    { print }' "${entry}" > "${tmp}/${DESKTOP_ID}"
grep -qx "Exec=${DEST} %U" "${tmp}/${DESKTOP_ID}" || die "could not set Exec in ${entry}"
put "${tmp}/${DESKTOP_ID}" "${DESKTOP_DEST}" 0644
if command -v desktop-file-validate >/dev/null; then
    desktop-file-validate "${DESKTOP_DEST}" || die "${DESKTOP_DEST} does not validate"
fi
if command -v update-desktop-database >/dev/null; then
    update-desktop-database -q "$(dirname -- "${DESKTOP_DEST}")" || true
fi
if command -v gtk-update-icon-cache >/dev/null && [[ -f "${ICONS}/index.theme" ]]; then
    gtk-update-icon-cache -q -t "${ICONS}" || true
fi
for k in kbuildsycoca6 kbuildsycoca5; do
    if command -v "${k}" >/dev/null; then "${k}" >/dev/null 2>&1 || true; break; fi
done

log "systemd user unit -> ${UNIT_DEST}"
sed -E "s|^ExecStart=[^ ]+|ExecStart=${DEST}|" "${HERE}/${UNIT}" > "${tmp}/${UNIT}"
put "${tmp}/${UNIT}" "${UNIT_DEST}" 0644
if have_systemd; then
    "${SYSTEMCTL}" --user daemon-reload
    "${SYSTEMCTL}" --user enable "${UNIT}" >/dev/null 2>&1 || "${SYSTEMCTL}" --user enable "${UNIT}"
    if [[ ${start} == 1 ]]; then
        log "restart ${UNIT} (health gate ${HEALTH_SECS}s)"
        "${SYSTEMCTL}" --user stop "${UNIT}"
        snap="$(snapshot_db)"
        "${SYSTEMCTL}" --user start "${UNIT}" || true
        if ! healthy; then
            show_journal
            [[ -f "${DEST}.old" ]] || die "${UNIT} did not stay up and there is no previous AppImage"
            log "unhealthy: back to the previous AppImage and the database from ${snap}"
            "${SYSTEMCTL}" --user stop "${UNIT}" || true
            mv -f "${DEST}.old" "${DEST}"
            restore_db "${snap}"
            "${SYSTEMCTL}" --user start "${UNIT}"
            healthy || die "the previous build does not stay up either; see the journal above"
            die "the new build failed the health gate; rolled back (its database: ${snap}/failed)"
        fi
    fi
else
    echo "warning: no systemd user session; ${UNIT} installed but not enabled" >&2
fi

# Browser native messaging: Firefox (and Chromium when its extension id is given) start this launcher, which runs the
# AppImage as host org.hx.idm; the host hands downloads to the running HX-IDM and starts it hidden when none runs
json_str() { python3 -c 'import json,sys; print(json.dumps(sys.argv[1]))' "$1" 2>/dev/null || printf '"%s"' "$1"; }
log "native messaging host ${NATIVE_HOST} -> ${NATIVE_LAUNCHER}"
printf '#!/bin/sh\n# %s native messaging host for HX-IDM (written by install-appimage.sh)\nexec %q --native-messaging "$@"\n' \
    "${NATIVE_HOST}" "${DEST}" > "${tmp}/native-host"
put "${tmp}/native-host" "${NATIVE_LAUNCHER}" 0755
native_manifest() { # native_manifest <allowed key> <allowed value> <dest dir>
    printf '{\n  "name": "%s",\n  "description": "HX-IDM native messaging host",\n  "path": %s,\n  "type": "stdio",\n  "%s": [%s]\n}\n' \
        "${NATIVE_HOST}" "$(json_str "${NATIVE_LAUNCHER}")" "$1" "$(json_str "$2")" > "${tmp}/${NATIVE_HOST}.json"
    put "${tmp}/${NATIVE_HOST}.json" "$3/${NATIVE_HOST}.json" 0644
    log "  $3/${NATIVE_HOST}.json"
}
# Firefox 147+ keeps a new profile in $XDG_CONFIG_HOME/mozilla and reads host manifests there only from 164 on
# (bug 2005167); creating ~/.mozilla for it would switch Firefox back to the legacy profile root, so it is left alone
firefox_xdg=0
if [[ ! -d "${HOME}/.mozilla" && -f "${CONFIG_HOME}/mozilla/firefox/profiles.ini" ]]; then
    firefox_xdg=1
    native_manifest allowed_extensions "${FIREFOX_EXTENSION_ID}" "${CONFIG_HOME}/mozilla/native-messaging-hosts"
else
    native_manifest allowed_extensions "${FIREFOX_EXTENSION_ID}" "${HOME}/.mozilla/native-messaging-hosts"
fi
if [[ -n "${CHROMIUM_EXTENSION_ID}" ]]; then
    [[ "${CHROMIUM_EXTENSION_ID}" =~ ^[a-p]{32}$ ]] || die "HXIDM_CHROMIUM_EXTENSION_ID is not a Chromium extension id"
    for b in chromium google-chrome microsoft-edge; do
        [[ -d "${CONFIG_HOME}/${b}" ]] || continue
        native_manifest allowed_origins "chrome-extension://${CHROMIUM_EXTENSION_ID}/" "${CONFIG_HOME}/${b}/NativeMessagingHosts"
    done
fi

for pd in "${previous_defaults[@]}"; do
    t="${pd%%=*}" prev="${pd#*=}"
    if [[ "$(xdg-mime query default "${t}" 2>/dev/null || true)" != "${prev}" ]]; then
        log "keep ${prev} as the default for ${t}"
        xdg-mime default "${prev}" "${t}"
    fi
done
if [[ ${default_handler} == 1 ]]; then
    command -v xdg-mime >/dev/null || die "--default-handler needs xdg-mime"
    for t in "${MIME_TYPES[@]}"; do
        log "default for ${t}: ${DESKTOP_ID}"
        xdg-mime default "${DESKTOP_ID}" "${t}"
    done
fi
if [[ ${firefox_xdg} == 1 ]] && ! grep -qs "${NATIVE_LAUNCHER}" /usr/lib/mozilla/native-messaging-hosts/${NATIVE_HOST}.json; then
    ff="$(firefox --version 2>/dev/null | grep -oE '[0-9]+' | head -n1 || true)"
    if [[ -z "${ff}" || "${ff}" -lt 164 ]]; then
        echo "note: Firefox ${ff:-?} with an XDG profile reads host manifests only from ~/.mozilla (which would hide" >&2
        echo "      the profile) or the system directory; until Firefox 164, register it there once with:" >&2
        echo "      sudo install -Dm644 ${CONFIG_HOME}/mozilla/native-messaging-hosts/${NATIVE_HOST}.json /usr/lib/mozilla/native-messaging-hosts/${NATIVE_HOST}.json" >&2
    fi
fi
echo "installed ${DEST} ($(cat "${ext}/hx-idm-bundle.txt" 2>/dev/null || echo 'version unknown'))"
