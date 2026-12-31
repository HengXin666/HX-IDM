#!/usr/bin/env bash
# Idle cost of a resident hxidm: CPU time, context switches, wakeups, RSS and threads over a window.
#   scripts/measure-idle.sh <hxidm binary> <scenario> [seconds]
# scenario: shown       window open, no task
#           hidden      started with --start-hidden (no QML ever loaded)
#           closed      window shown for 10 s, then sent to the background (`hxidm --hide`)
#           paused      one paused http task, then the window closed as in closed (REST API on to add / pause it)
#           active      one http download from a local ranged server (~0.5 MB/s per connection), window shown (REST API on)
# Runs on its own Xvfb display with a scratch HOME / XDG dirs, so the user's settings and data are never touched.
# Prints one line: scenario cpu_ms ctx_vol ctx_invol wakeups rss_kb threads
set -euo pipefail

BIN=$(readlink -f "$1")
SCEN=$2
SECS=${3:-60}
SCRATCH=$(mktemp -d /tmp/hxidm-measure.XXXXXX)
trap 'kill $(jobs -p) 2>/dev/null || true; rm -rf "$SCRATCH"' EXIT
export HOME=$SCRATCH XDG_CONFIG_HOME=$SCRATCH/config XDG_DATA_HOME=$SCRATCH/data XDG_RUNTIME_DIR=$SCRATCH/run
mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
export QT_QUICK_BACKEND=software HXUI_REDUCED_MOTION=0 QT_LOGGING_RULES='*.debug=false'

# A local server: a 2 GB file of zeros with ranges, ~0.5 MB/s per connection, active for the whole window.
serve() {
    python3 - "$SCRATCH" <<'PY' &
import http.server, os, sys, time
root = sys.argv[1]
SIZE = 2 << 30
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass
    def head(self):
        rng = self.headers.get("Range", "")
        start, end = 0, SIZE - 1
        if rng.startswith("bytes="):
            a, _, b = rng[6:].partition("-")
            start = int(a or 0); end = int(b) if b else SIZE - 1
            self.send_response(206); self.send_header("Content-Range", f"bytes {start}-{end}/{SIZE}")
        else:
            self.send_response(200)
        self.send_header("Accept-Ranges", "bytes"); self.send_header("Content-Length", str(end - start + 1))
        self.send_header("Content-Type", "application/octet-stream"); self.end_headers()
        return end - start + 1
    def do_HEAD(self): self.head()
    def do_GET(self):
        left = self.head(); chunk = b"\0" * 16384
        try:
            while left > 0:   # ~0.5 MB/s per connection
                n = min(left, len(chunk)); self.wfile.write(chunk[:n]); left -= n; time.sleep(0.03)
        except Exception: pass
with open(os.path.join(root, "port"), "w") as f:
    s = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H); f.write(str(s.server_port))
s.serve_forever()
PY
    for _ in $(seq 50); do [ -s "$SCRATCH/port" ] && break; sleep 0.1; done
}

ARGS=()
case $SCEN in
    hidden) ARGS=(--start-hidden) ;;
esac
APIPORT=$(( 20000 + RANDOM % 20000 ))
if [ "$SCEN" = paused ] || [ "$SCEN" = active ]; then   # the REST API adds and pauses the task
    mkdir -p "$XDG_CONFIG_HOME/HX"
    printf '[api]\nenabled=true\nport=%s\ntoken=m\n' "$APIPORT" > "$XDG_CONFIG_HOME/HX/HX-IDM.conf"
fi

export DISPLAY=:$(( 100 + RANDOM % 800 ))
Xvfb "$DISPLAY" -screen 0 1600x1000x24 -nolisten tcp > /dev/null 2>&1 &
sleep 1
"$BIN" "${ARGS[@]}" > "$SCRATCH/app.log" 2>&1 &
PID=$!
sleep 8   # startup: QML load, restore, plugin scan, bt session

close_window() {
    if "$BIN" --help 2>/dev/null | grep -q -- '--hide'; then
        "$BIN" --hide > /dev/null 2>&1
    else   # before background mode: the close button only hid the window, as unmapping it does
        xdotool search --pid "$PID" --onlyvisible --name HX-IDM windowunmap %@
    fi
    sleep 4
}
api() { curl -s -H "Authorization: Bearer m" -X "$1" "http://127.0.0.1:$APIPORT/api/v1/$2" ${3:+-d "$3"} > /dev/null; }
case $SCEN in
    paused|active)
        serve
        api POST tasks "{\"url\":\"http://127.0.0.1:$(cat "$SCRATCH/port")/big.iso\",\"dir\":\"$SCRATCH/dl\"}"
        sleep 4
        [ "$SCEN" = paused ] && { api POST tasks/pause; sleep 3; close_window; } ;;
    closed)
        close_window ;;
esac


# Per thread: tid, run time (ns, schedstat), voluntary and involuntary switches. Deltas are summed over the threads
# alive at both ends (a thread that ends inside the window drops out); utime+stime ticks of the whole process,
# dead threads included, are the cross-check for CPU.
threads_snap() {
    for t in /proc/$PID/task/*; do
        echo "${t##*/} $(awk '{print $1}' "$t/schedstat" 2>/dev/null) $(awk '$1 == "voluntary_ctxt_switches:" {v = $2} $1 == "nonvoluntary_ctxt_switches:" {n = $2} END {print v, n}' "$t/status" 2>/dev/null)"
    done
}
ticks() { awk '{print $14 + $15}' "/proc/$PID/stat"; }
TCK=$(getconf CLK_TCK)
threads_snap > "$SCRATCH/t0"; T0=$(ticks)
sleep "$SECS"
threads_snap > "$SCRATCH/t1"; T1=$(ticks)
read -r MS V N < <(awk 'NR == FNR {ns[$1] = $2; v[$1] = $3; n[$1] = $4; next}
    ($1 in ns) && NF == 4 {dns += $2 - ns[$1]; dv += $3 - v[$1]; dn += $4 - n[$1]}
    END {printf "%d %d %d\n", dns / 1000000, dv, dn}' "$SCRATCH/t0" "$SCRATCH/t1")
TASK=
if [ "$SCEN" = paused ] || [ "$SCEN" = active ]; then
    TASK=$(curl -s -H "Authorization: Bearer m" "http://127.0.0.1:$APIPORT/api/v1/tasks" \
        | python3 -c 'import json,sys; t=(json.load(sys.stdin) or [{}])[0]; print(t.get("state"), t.get("done"), (t.get("error") or {}).get("message", ""))' 2>/dev/null || true)
    TASK=${TASK// /:}
fi
RSS=$(awk '$1 == "VmRSS:" {print $2}' "/proc/$PID/status")
THR=$(awk '$1 == "Threads:" {print $2}' "/proc/$PID/status")

# Wakeups: blocking syscalls returning, counted by strace over a separate window (ptrace inflates the numbers
# above, so it never overlaps them), scaled to per-SECS.
WSECS=${WAKE_SECS:-20}
WAKE=n/a
if command -v strace > /dev/null && [ "${NO_STRACE:-0}" != 1 ]; then
    sudo -n strace -f -c -p "$PID" -o "$SCRATCH/strace.txt" \
        -e trace=futex,poll,ppoll,epoll_wait,epoll_pwait,nanosleep,clock_nanosleep,select,pselect6 2>/dev/null & SPID=$!
    sleep "$WSECS"
    sudo -n pkill -INT -P "$SPID" strace 2>/dev/null || sudo -n kill -INT "$SPID" 2>/dev/null || true
    sudo -n pkill -INT -f "strace -f -c -p $PID" 2>/dev/null || true
    wait "$SPID" 2>/dev/null || true
    if [ -e "$SCRATCH/strace.txt" ]; then
        WAKE=$(awk -v f="$SECS" -v w="$WSECS" '$NF ~ /^(poll|ppoll|epoll_wait|epoll_pwait|nanosleep|clock_nanosleep|select|pselect6|futex)$/ {s += $4} END {printf "%d", s * f / w}' "$SCRATCH/strace.txt")
        cp "$SCRATCH/strace.txt" "/tmp/hxidm-strace-$SCEN.txt"
    fi
fi

echo "$SCEN cpu_ms=$MS cpu_ticks_ms=$(( (T1 - T0) * 1000 / TCK )) ctx_vol=$V ctx_invol=$N wakeups=$WAKE rss_kb=$RSS threads=$THR${TASK:+ task=$TASK}"
