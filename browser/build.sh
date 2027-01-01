#!/usr/bin/env bash
# Packages the extension into dist/browser/ (never signs): the Firefox .xpi (manifest without the Chrome-only
# background.service_worker, linted by web-ext) and a Chromium .zip of the folder as it is.
#   browser/build.sh            -> dist/browser/hx-idm-firefox-<ver>.xpi, dist/browser/hx-idm-chromium-<ver>.zip
#   browser/build.sh --stage    -> only prepare dist/browser/firefox-src (what `web-ext sign` uploads)
# Needs node/npx (web-ext 8 is fetched by npx) and jq.
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
OUT="${HXIDM_BROWSER_OUT:-${HERE}/../dist/browser}"
WEB_EXT=(npx --yes web-ext@8)
version="$(jq -r .version "${HERE}/manifest.json")"
stage="${OUT}/firefox-src"

rm -rf "${stage}"
mkdir -p "${stage}"
(cd "${HERE}" && tar --exclude=test --exclude=native --exclude=README.md --exclude=build.sh -cf - .) | tar -xf - -C "${stage}"
jq 'del(.background.service_worker)' "${HERE}/manifest.json" > "${stage}/manifest.json"
[[ "${1:-}" == --stage ]] && { echo "${stage}"; exit 0; }

"${WEB_EXT[@]}" lint --source-dir "${stage}" --warnings-as-errors
"${WEB_EXT[@]}" build --source-dir "${stage}" --artifacts-dir "${OUT}" --filename "hx-idm-firefox-${version}.xpi" --overwrite-dest
(cd "${HERE}" && rm -f "${OUT}/hx-idm-chromium-${version}.zip" \
    && zip -qr "${OUT}/hx-idm-chromium-${version}.zip" . -x 'test/*' 'native/*' README.md build.sh web-ext-config.cjs)
ls -l "${OUT}"/*.xpi "${OUT}"/*.zip
