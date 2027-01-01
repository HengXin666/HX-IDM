#!/usr/bin/env bash
# App-side cost of a running multi-file download (#26): CPU and RSS of the real hxidm while it downloads a share.
#   scripts/measure-download.sh <hxidm binary> [files] [MiB per file] [per-connection rate] [profile]
# files / MiB: the share (default 10 x 150 MiB). rate: nginx limit_rate per request (default 640k, so 48
# connections make ~30 MiB/s like the real link). profile: none | perf (perf record -g over 20 s of the steady part).
# A local nginx serves HTTPS (TLS 1.3, self-signed CA passed as the task's caFile). A script resolver plugin in the
# scratch data dir turns https://127.0.0.1:<port>/share into the files, so core runs one MultiJob (3 files at once,
# 16 connections each): the path a netdisk / QQ share takes. The app runs offscreen with the window shown,
# scratch HOME / XDG dirs; finished files are deleted as they land so the run fits in a small /tmp.
# Prints CPU% (utime+stime over the steady window), RSS samples (MiB) and throughput; logs under $OUT.
set -euo pipefail

BIN=$(readlink -f "$1")
FILES=${2:-10}
MIB=${3:-150}
RATE=${4:-640k}
PROFILE=${5:-none}
OUT=${OUT:-/tmp/hxidm-dl-measure}
rm -rf "$OUT"; mkdir -p "$OUT"
SCRATCH=$(mktemp -d /tmp/hxidm-dl.XXXXXX)
SRV=$SCRATCH/srv
cleanup() {
    [ -n "${PID:-}" ] && kill "$PID" 2>/dev/null || true
    [ -f "$SRV/nginx.pid" ] && kill "$(cat "$SRV/nginx.pid")" 2>/dev/null || true
    sleep 1
    rm -rf "$SCRATCH" /dev/shm/hxidm-dl-src
}
trap cleanup EXIT

# ---- server ----
mkdir -p "$SRV/www" "$SRV/tmp" /dev/shm/hxidm-dl-src
head -c $((MIB << 20)) /dev/urandom > /dev/shm/hxidm-dl-src/body.bin
for i in $(seq 0 $((FILES - 1))); do ln -s /dev/shm/hxidm-dl-src/body.bin "$SRV/www/f$i.bin"; done
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 30 -subj "/CN=127.0.0.1" \
    -addext "subjectAltName=IP:127.0.0.1" -keyout "$SRV/key.pem" -out "$SRV/cert.pem" 2>/dev/null
PORT=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
cat > "$SRV/nginx.conf" <<EOF
worker_processes 1;
pid $SRV/nginx.pid;
error_log $SRV/error.log warn;
events { worker_connections 1024; }
http {
    access_log off;
    client_body_temp_path $SRV/tmp; proxy_temp_path $SRV/tmp; fastcgi_temp_path $SRV/tmp;
    uwsgi_temp_path $SRV/tmp; scgi_temp_path $SRV/tmp;
    sendfile on; keepalive_requests 100000;
    default_type application/octet-stream;
    ssl_protocols TLSv1.3; ssl_certificate $SRV/cert.pem; ssl_certificate_key $SRV/key.pem;
    ssl_session_cache shared:S:10m;
    server { listen 127.0.0.1:$PORT ssl; root $SRV/www; limit_rate $RATE; }
}
EOF
nginx -c "$SRV/nginx.conf" -e "$SRV/error.log"

# ---- app ----
export HOME=$SCRATCH/home XDG_CONFIG_HOME=$SCRATCH/config XDG_DATA_HOME=$SCRATCH/data XDG_CACHE_HOME=$SCRATCH/cache
export XDG_RUNTIME_DIR=$SCRATCH/run QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QT_LOGGING_RULES='*.debug=false'
export NO_PROXY=127.0.0.1,localhost no_proxy=127.0.0.1,localhost
mkdir -p "$HOME" "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME/HX" && chmod 700 "$XDG_RUNTIME_DIR"
APIPORT=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
printf '[api]\nenabled=true\nport=%s\ntoken=m\n' "$APIPORT" > "$XDG_CONFIG_HOME/HX/HX-IDM.conf"
PLUG=$XDG_DATA_HOME/HX/HX-IDM/plugins/perf-share
mkdir -p "$PLUG"
cat > "$PLUG/manifest.json" <<EOF
{ "id": "hx.perf-share", "name": "perf share", "version": "1.0.0", "description": "measure-download.sh",
  "kind": ["resolver"], "matches": ["^https://127\\\\.0\\\\.0\\\\.1:[0-9]+/share\$"], "priority": 100 }
EOF
cat > "$PLUG/main.js" <<EOF
function resolve(url) {
  const base = url.replace(/\/share\$/, '');
  const items = [];
  for (let i = 0; i < $FILES; ++i)
    items.push({ title: 'share/f' + i + '.bin', url: base + '/f' + i + '.bin', size: $((MIB << 20)) });
  return { items: items };
}
EOF
DL=$SCRATCH/dl
mkdir -p "$DL"
"$BIN" > "$OUT/app.log" 2>&1 &
PID=$!
for _ in $(seq 100); do curl -s -o /dev/null "http://127.0.0.1:$APIPORT/api/v1/tasks" -H "Authorization: Bearer m" && break; sleep 0.2; done
sleep 3
IDLE_RSS=$(awk '$1 == "VmRSS:" {printf "%.0f", $2 / 1024}' "/proc/$PID/status")
api() { curl -s -H "Authorization: Bearer m" -H "Content-Type: application/json" -X "$1" "http://127.0.0.1:$APIPORT/api/v1/$2" ${3:+-d "$3"}; }
api POST tasks "{\"url\":\"https://127.0.0.1:$PORT/share\",\"dir\":\"$DL\",\"options\":{\"caFile\":\"$SRV/cert.pem\"}}" > "$OUT/add.json"

# finished files go away as they land (the run must fit in /tmp); .hxidm temp files stay
reap() { find "$DL" -type f ! -name '*.hxidm' -size +1M -delete 2>/dev/null || true; }
TCK=$(getconf CLK_TCK)
ticks() { awk '{print $14 + $15}' "/proc/$PID/stat"; }
rss() { awk '$1 == "VmRSS:" {printf "%.0f", $2 / 1024}' "/proc/$PID/status"; }
task() { api GET tasks | python3 -c 'import json,sys; t=(json.load(sys.stdin) or [{}])[0]; print(t.get("state"), int(t.get("done") or 0), int(t.get("downloadSpeed") or 0), t.get("connections"))'; }

# warm-up: until 10 % is done, then a steady window until 85 % (or 240 s)
TOTAL=$((FILES * MIB << 20))
START=$(date +%s.%N)
while :; do
    reap; read -r ST DONE SPD CONN < <(task)
    [ "$DONE" -ge $((TOTAL / 10)) ] && break
    [ "$ST" = failed ] && { echo "task failed"; api GET tasks; exit 1; }
    awk -v a="$(date +%s.%N)" -v b="$START" 'BEGIN{exit !(a-b>120)}' && { echo "no progress"; api GET tasks; exit 1; }
    sleep 0.5
done
T0=$(ticks); W0=$(date +%s.%N); D0=$DONE
: > "$OUT/samples.txt"
PERFPID=
if [ "$PROFILE" = perf ]; then
    perf record -F 499 -g -p "$PID" -o "$OUT/perf.data" -- sleep 20 > "$OUT/perf-record.log" 2>&1 &
    PERFPID=$!
fi
while :; do
    reap; read -r ST DONE SPD CONN < <(task)
    echo "$(date +%s.%N) $(rss) $DONE $SPD $CONN $ST" >> "$OUT/samples.txt"
    [ "$DONE" -ge $((TOTAL * 85 / 100)) ] && break
    [ "$ST" = completed ] || [ "$ST" = failed ] && break
    awk -v a="$(date +%s.%N)" -v b="$W0" 'BEGIN{exit !(a-b>240)}' && break
    sleep 1
done
T1=$(ticks); W1=$(date +%s.%N); D1=$DONE
cp "/proc/$PID/smaps_rollup" "$OUT/smaps_rollup.txt" 2>/dev/null || true
awk '/^[0-9a-f]+-[0-9a-f]+ /{name=$6} /^Rss:/{r[name]+=$2} END{for (n in r) if (r[n] > 2048) printf "%8d KiB %s\n", r[n], n}' \
    "/proc/$PID/smaps" 2>/dev/null | sort -rn > "$OUT/rss-by-mapping.txt" || true
echo "idle rss before the task: $IDLE_RSS MiB" > "$OUT/idle.txt"
[ -n "$PERFPID" ] && wait "$PERFPID" || true
cat "$OUT/idle.txt"
python3 - "$OUT/samples.txt" "$T0" "$T1" "$W0" "$W1" "$D0" "$D1" "$TCK" <<'PY'
import sys
f, t0, t1, w0, w1, d0, d1, tck = sys.argv[1:]
secs = float(w1) - float(w0)
cpu = (int(t1) - int(t0)) / int(tck)
rows = [l.split() for l in open(f) if l.strip()]
rss = [int(r[1]) for r in rows]
conns = [int(r[4]) for r in rows if r[4].isdigit()]
mib = (int(d1) - int(d0)) / 2**20
print(f"window {secs:.1f} s  cpu {cpu:.2f} s = {100*cpu/secs:.1f} % of one core  "
      f"{mib/secs:.1f} MiB/s  cpu {cpu/(mib/1024):.2f} s/GiB  "
      f"rss MiB min/median/max {min(rss)}/{sorted(rss)[len(rss)//2]}/{max(rss)}  "
      f"connections median {sorted(conns)[len(conns)//2] if conns else '?'}")
PY
