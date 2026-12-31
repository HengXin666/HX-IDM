#!/usr/bin/env bash
# Installs a HX-IDM AppImage (built by CI, never here) for the current user. Idempotent; each file is written beside
# its target and renamed over it, so a crash never leaves a half-written one.
#   ~/Apps/HX-IDM.AppImage                                     the AppImage
#   ~/.local/share/icons/hicolor/scalable/apps/hx-idm.svg      icon (and every NxN PNG the AppImage carries)
#   ~/.local/share/applications/hx-idm.desktop                 desktop entry, Exec= the AppImage, magnet / .torrent
#   ~/.config/systemd/user/hx-idm.service                      resident unit (--start-hidden), enabled, not started
# Usage: packaging/install-appimage.sh [--start] [--default-handler] [HX-IDM-<ver>-x86_64.AppImage]
#   --start             also (re)start hx-idm.service now
#   --default-handler   make HX-IDM the default app for magnet: links and .torrent files (otherwise the current
#                       default for them is kept, written to mimeapps.list if it was only implicit)
#   (default file: newest HX-IDM-*.AppImage in the current directory, then in dist/)
# Environment: APPS_DIR (default ~/Apps)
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

start=0 default_handler=0 src=""
for arg in "$@"; do
    case "${arg}" in
        --start) start=1 ;;
        --default-handler) default_handler=1 ;;
        -h|--help) sed -n '2,14p' "${BASH_SOURCE[0]}"; exit 0 ;;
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

log "AppImage -> ${DEST}"
if [[ "${src}" != "$(readlink -f "${DEST}" 2>/dev/null || true)" ]]; then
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
if command -v systemctl >/dev/null && systemctl --user show-environment >/dev/null 2>&1; then
    systemctl --user daemon-reload
    systemctl --user enable "${UNIT}" >/dev/null 2>&1 || systemctl --user enable "${UNIT}"
    if [[ ${start} == 1 ]]; then
        log "restart ${UNIT}"
        systemctl --user restart "${UNIT}"
    fi
else
    echo "warning: no systemd user session; ${UNIT} installed but not enabled" >&2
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
echo "installed ${DEST} ($(cat "${ext}/hx-idm-bundle.txt" 2>/dev/null || echo 'version unknown'))"
