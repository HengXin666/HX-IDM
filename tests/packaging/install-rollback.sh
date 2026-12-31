#!/usr/bin/env bash
# packaging/install-appimage.sh against fake AppImages and a fake systemctl, in a scratch HOME:
# upgrade keeps the previous AppImage, a build that fails its self-test never replaces anything, a build that fails
# the health gate is rolled back with the database it found, --rollback swaps the previous one back (twice: forward
# again), and data written across upgrade -> downgrade -> upgrade is all still there.
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
T="$(mktemp -d)"
cleanup() {
    for p in "${T}"/sd/*.pid; do [[ -f "${p}" ]] && kill -KILL "$(cat "${p}")" 2>/dev/null || true; done
    rm -rf "${T}"
}
trap cleanup EXIT

export HOME="${T}/home" XDG_CONFIG_HOME="${T}/config" XDG_DATA_HOME="${T}/data" XDG_CACHE_HOME="${T}/cache"
export APPS_DIR="${T}/apps" HXIDM_HEALTH_SECS=2 SD="${T}/sd"
mkdir -p "${HOME}" "${SD}" "${T}/bin"
DB="${XDG_DATA_HOME}/HX/HX-IDM/hxidm.sqlite"
DEST="${APPS_DIR}/HX-IDM.AppImage"

# systemctl --user for one simple unit: start runs ExecStart in the background, stop sends SIGTERM and waits
cat > "${T}/bin/systemctl" <<'SH'
#!/usr/bin/env bash
[[ "$1" == --user ]] && shift
cmd="$1"; shift
[[ "${1:-}" == --quiet ]] && shift
[[ "${1:-}" == -p ]] && { shift 2; [[ "${1:-}" == --value ]] && shift; cmd=show-pid; }
unit="${1:-}" pidf="${SD}/${1:-x}.pid"
alive() { [[ -f "${pidf}" ]] && kill -0 "$(cat "${pidf}")" 2>/dev/null; }
case "${cmd}" in
    show-environment|daemon-reload|enable) exit 0 ;;
    is-active) alive ;;
    show-pid) if alive; then cat "${pidf}"; else echo 0; fi ;;
    start)
        alive && exit 0
        exec_line="$(sed -n 's/^ExecStart=//p' "${XDG_CONFIG_HOME}/systemd/user/${unit}")"
        read -r exe args <<< "${exec_line}"
        sh "${exe}" ${args} </dev/null >>"${SD}/journal" 2>&1 &
        echo $! > "${pidf}" ;;
    stop)
        if alive; then
            pid="$(cat "${pidf}")"; kill -TERM "${pid}"
            for _ in $(seq 50); do kill -0 "${pid}" 2>/dev/null || break; sleep 0.1; done
        fi
        rm -f "${pidf}" ;;
    restart) "$0" --user stop "${unit}"; "$0" --user start "${unit}" ;;
    *) echo "fake systemctl: ${cmd}?" >&2; exit 1 ;;
esac
SH
chmod +x "${T}/bin/systemctl"
export PATH="${T}/bin:${PATH}"

# fake_app <version> <mode>: good = runs until SIGTERM, then records it; bad = writes, then crashes;
# noversion = fails --version. "AI\x02" at offset 8 makes it pass the type 2 AppImage check.
fake_app() {
    local f="${T}/HX-IDM-$1-x86_64.AppImage"
    {
        printf '#2345678AI\002\n'
        cat <<SH
case "\$1" in
    --version) [ "$2" = noversion ] && exit 1; echo "HX-IDM $1"; exit 0 ;;
    --appimage-extract) exit 1 ;;
esac
db="\${XDG_DATA_HOME}/HX/HX-IDM/hxidm.sqlite"
mkdir -p "\${db%/*}"
echo "start $1" >> "\${db}"
[ "$2" = bad ] && { sleep 0.5; exit 1; }
trap 'echo "saved $1" >> "\${db}"; exit 0' TERM
while :; do sleep 0.1; done
SH
    } > "${f}"
    chmod +x "${f}"
    printf '%s' "${f}"
}

fails=0
check() { # check <what> <command...>
    if "${@:2}"; then echo "ok   $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi
}
running() { [[ "$(systemctl --user show -p MainPID --value hx-idm.service)" != 0 ]]; }
version_of() { sh "$1" --version; }
install() { "${ROOT}/packaging/install-appimage.sh" "$@" > "${T}/install.log" 2>&1 || echo "(install $* exited $?)"; }

install --start "$(fake_app v1 good)"
check "v1 installed and running" running
check "v1 is the AppImage" [ "$(version_of "${DEST}")" = "HX-IDM v1" ]
check "first install has no previous" [ ! -e "${DEST}.old" ]

install --start "$(fake_app v2 good)"
check "upgrade keeps v1 as previous" [ "$(version_of "${DEST}.old")" = "HX-IDM v1" ]
check "v2 is the AppImage" [ "$(version_of "${DEST}")" = "HX-IDM v2" ]
check "v1 saved on SIGTERM before v2 started" grep -qx "saved v1" "${DB}"

pid_before="$(systemctl --user show -p MainPID --value hx-idm.service)"
check "self-test failure is refused" bash -c '! "$0" --start "$1" > /dev/null 2>&1' \
    "${ROOT}/packaging/install-appimage.sh" "$(fake_app v4 noversion)"
check "self-test failure leaves v2 in place" [ "$(version_of "${DEST}")" = "HX-IDM v2" ]
check "self-test failure leaves v2 running" [ "$(systemctl --user show -p MainPID --value hx-idm.service)" = "${pid_before}" ]

before_bad="$(cat "${DB}")"
check "unhealthy v3 makes install fail" bash -c '! "$0" --start "$1" > /dev/null 2>&1' \
    "${ROOT}/packaging/install-appimage.sh" "$(fake_app v3 bad)"
check "v3 rolled back to v2" [ "$(version_of "${DEST}")" = "HX-IDM v2" ]
check "v2 running again" running
check "database is the one v3 found" bash -c '[ "$(head -n "$(wc -l <<< "$1")" "$0")" = "$1" ] && ! grep -q "v3" "$0"' \
    "${DB}" "${before_bad}"
check "v3's database kept aside" grep -rqx "start v3" "${XDG_DATA_HOME}/HX/HX-IDM/backups"

check "a rolled back install leaves no previous" [ ! -e "${DEST}.old" ]

install --start "$(fake_app v5 good)"
check "v5 keeps v2 as previous" [ "$(version_of "${DEST}.old")" = "HX-IDM v2" ]
install --rollback
check "--rollback puts v2 back" [ "$(version_of "${DEST}")" = "HX-IDM v2" ]
check "--rollback restarts it" bash -c 'tail -n1 "$0" | grep -qx "start v2"' "${DB}"
install --rollback
check "a second --rollback is v5 again" [ "$(version_of "${DEST}")" = "HX-IDM v5" ]
check "upgrade -> downgrade -> upgrade keeps every write" bash -c \
    'for l in "start v1" "saved v1" "start v2" "saved v2" "start v5" "saved v5"; do grep -qx "$l" "$0" || exit 1; done
     tail -n1 "$0" | grep -qx "start v5"' "${DB}"

check "newest 3 database copies kept" [ "$(ls -1d "${XDG_DATA_HOME}"/HX/HX-IDM/backups/pre-install-* | wc -l)" -le 3 ]

systemctl --user stop hx-idm.service
((fails == 0)) || { echo "--- last install log"; cat "${T}/install.log"; exit 1; }
echo "all passed"
