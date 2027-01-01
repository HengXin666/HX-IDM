#!/usr/bin/env python3
"""Native messaging smoke test for an installed HX-IDM, the way Firefox runs the host.

Reads the host manifest install-appimage.sh wrote, starts its `path` with Firefox's arguments (manifest path, extension
id), and speaks length-prefixed JSON on stdin/stdout:
  1. no HX-IDM running: an add starts it in the background and lands in it (reply via "instance")
  2. ping: running
  3. the task shows up in the app (REST API, enabled with a scratch token by the caller)
Usage: native-host-smoke.py <manifest.json> <extension-id> <api-port> <api-token>
Run it only against a scratch HOME / XDG dirs: it starts HX-IDM and leaves it running for the caller to stop.
"""
import json
import struct
import subprocess
import sys
import time
import urllib.request

SMOKE_URL = "http://127.0.0.1:9/hxidm-native-smoke.bin"


def frame(obj):
    data = json.dumps(obj).encode()
    return struct.pack("=I", len(data)) + data


def unframe(data):
    out = []
    while len(data) >= 4:
        (n,) = struct.unpack("=I", data[:4])
        out.append(json.loads(data[4 : 4 + n]))
        data = data[4 + n :]
    return out


def talk(manifest, ext_id, messages, timeout=60):
    host = json.load(open(manifest))
    assert ext_id in host.get("allowed_extensions", []), f"{ext_id} not allowed by {manifest}"
    proc = subprocess.run(
        [host["path"], manifest, ext_id],
        input=b"".join(frame(m) for m in messages),
        stdout=subprocess.PIPE,
        timeout=timeout,
    )
    assert proc.returncode == 0, f"host exited with {proc.returncode}"
    replies = unframe(proc.stdout)
    assert len(replies) == len(messages), f"expected {len(messages)} replies, got {replies}"
    return replies


def main():
    manifest, ext_id, port, token = sys.argv[1:5]
    first = talk(manifest, ext_id, [{"type": "ping", "id": 1}])[0]
    print("ping before start:", first)
    assert first.get("host") is True and first.get("running") is False, first

    add = {"type": "add", "id": 2, "url": SMOKE_URL, "referer": "https://smoke.example/", "fileName": "smoke.bin",
           "cookie": "smoke=fake", "userAgent": "native-host-smoke"}
    reply = talk(manifest, ext_id, [add])[0]
    print("add:", reply)
    assert reply.get("ok") is True and reply.get("via") == "instance" and reply.get("id") == 2, reply

    ping = talk(manifest, ext_id, [{"type": "ping", "id": 3}])[0]
    print("ping after start:", ping)
    assert ping.get("ok") is True and ping.get("running") is True, ping

    local = urllib.request.build_opener(urllib.request.ProxyHandler({}))   # 127.0.0.1 never goes through a proxy
    req = urllib.request.Request(f"http://127.0.0.1:{port}/api/v1/tasks", headers={"Authorization": f"Bearer {token}"})
    for _ in range(40):
        try:
            tasks = json.load(local.open(req, timeout=2))
            if any(t.get("url") == SMOKE_URL and t.get("fileName") == "smoke.bin" for t in tasks):
                print("task in HX-IDM:", [t["url"] for t in tasks])
                return 0
        except OSError:
            pass
        time.sleep(0.5)
    print("the handed-off task never showed up in HX-IDM", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
