#!/usr/bin/env bash
# Updates HX-IDM to the newest GitHub Release or prerelease of HengXin666/HX-IDM (built by
# .github/workflows/appimage.yml; nothing is built here), then installs it with install-appimage.sh.
# Usage: update.sh [--tag v<release>] [--stable] [install-appimage.sh options...]
#   --tag      that release instead of the newest
#   --stable   newest non-prerelease only
# Needs gh (signed in). Environment: HXIDM_REPO (default HengXin666/HX-IDM)
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO="${HXIDM_REPO:-HengXin666/HX-IDM}"
CACHE="${XDG_CACHE_HOME:-${HOME}/.cache}/hx-idm-install"

log() { printf '\033[1m==> %s\033[0m\n' "$*"; }
die() { echo "error: $*" >&2; exit 1; }

tag="" stable=0 pass=()
while (($#)); do
    case "$1" in
        --tag) tag="${2:?--tag needs a tag}"; shift ;;
        --tag=*) tag="${1#--tag=}" ;;
        --stable) stable=1 ;;
        -h|--help) sed -n '2,7p' "${BASH_SOURCE[0]}"; exit 0 ;;
        *) pass+=("$1") ;;
    esac
    shift
done
command -v gh >/dev/null || die "gh not found"

if [[ -z "${tag}" ]]; then
    filter='.[] | select(.isDraft | not)'
    ((stable)) && filter='.[] | select((.isDraft | not) and (.isPrerelease | not))'
    tag="$(gh release list -R "${REPO}" --limit 30 --json tagName,isDraft,isPrerelease,createdAt \
        --jq "[${filter}] | sort_by(.createdAt) | last | .tagName // empty")"
    [[ -n "${tag}" ]] || die "no release in ${REPO}"
fi

# install.sh needs the AppImage helper scripts; the ones beside this file (a checkout or the release's update.sh)
installer="${HERE}/install-appimage.sh"
mkdir -p "${CACHE}"
tmp="$(mktemp -d "${CACHE}/update.XXXXXX")"
trap 'rm -rf -- "${tmp}"' EXIT
log "download ${REPO} ${tag}"
gh release download "${tag}" -R "${REPO}" -D "${tmp}" -p 'HX-IDM-*-x86_64.AppImage' -p SHA256SUMS
if [[ -f "${tmp}/SHA256SUMS" ]]; then
    (cd "${tmp}" && grep -E 'HX-IDM-.*\.AppImage$' SHA256SUMS | sha256sum -c --quiet) || die "checksum mismatch"
fi
app="$(ls -1 "${tmp}"/HX-IDM-*-x86_64.AppImage | head -n1)"
if [[ ! -x "${installer}" ]]; then
    gh api "repos/${REPO}/contents/packaging/install-appimage.sh?ref=${tag}" --jq .content | base64 -d > "${tmp}/install-appimage.sh"
    gh api "repos/${REPO}/contents/packaging/hx-idm.service?ref=${tag}" --jq .content | base64 -d > "${tmp}/hx-idm.service"
    gh api "repos/${REPO}/contents/packaging/hx-idm.desktop?ref=${tag}" --jq .content | base64 -d > "${tmp}/hx-idm.desktop"
    gh api "repos/${REPO}/contents/packaging/hx-idm.svg?ref=${tag}" --jq .content | base64 -d > "${tmp}/hx-idm.svg"
    installer="${tmp}/install-appimage.sh"
    chmod +x "${installer}"
fi
"${installer}" "${pass[@]}" "${app}"
echo "updated to ${tag}"
