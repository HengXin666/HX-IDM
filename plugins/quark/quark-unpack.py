#!/usr/bin/env python3
"""quark-unpack (HX-IDM bundled port): unpack MP4/ZIP files that carry a stored 7z, 7z volumes, nested layers.

    quark-unpack.py <input> [output] [--password PW]

Same algorithm and command line as tools/quark-dl/quark-unpack.py: find the ZIP local header of the embedded .7z,
carve its stored-deflate payload with a CRC32 check, then extract the 7z (merging .7z.NNN volumes, up to 6 layers)
and check each file's CRC32. Uses py7zr when installed, else the `7z` / `7za` / `7zz` command.
"""
import argparse
import glob
import os
import re
import shutil
import struct
import subprocess
import sys
import zlib

SIG_7Z = bytes.fromhex("377abcaf271c")
VOLUME = re.compile(r"\.7z\.\d{3}(?:\.[^/\\]+)?$", re.I)
BUF = 8 * 1024 * 1024

try:
    import py7zr
except ImportError:
    py7zr = None


def sniff(path):
    with open(path, "rb") as f:
        head = f.read(64)
    if head[:6] == SIG_7Z:
        return "7z"
    if head[:4] in (b"PK\x03\x04", b"PK\x05\x06"):
        return "zip"
    if head[4:8] == b"ftyp":
        return "mp4"
    return "other"


def local_header(fh, off):
    fh.seek(off)
    h = fh.read(30)
    if len(h) < 30 or h[:4] != b"PK\x03\x04":
        return None
    _ver, _flags, method, _t, _d, crc, csize, usize, nlen, elen = struct.unpack("<HHHHHIIIHH", h[4:30])
    name = fh.read(nlen)
    extra = fh.read(elen)
    if 0xFFFFFFFF in (usize, csize):  # ZIP64 extra field
        e = 0
        while e + 4 <= len(extra):
            hid, hsz = struct.unpack("<HH", extra[e:e + 4])
            data, k = extra[e + 4:e + 4 + hsz], 0
            if hid == 0x0001:
                if usize == 0xFFFFFFFF:
                    usize = struct.unpack("<Q", data[k:k + 8])[0]
                    k += 8
                if csize == 0xFFFFFFFF:
                    csize = struct.unpack("<Q", data[k:k + 8])[0]
            e += 4 + hsz
    return {"base": off, "name": name, "usize": usize, "csize": csize,
            "data_off": off + 30 + nlen + elen, "method": method, "crc": crc}


def find_embedded_7z(path):
    total = os.path.getsize(path)
    with open(path, "rb") as fh:
        pos, prev = 0, b""
        while True:
            fh.seek(pos)
            buf = fh.read(BUF)
            if not buf:
                return None
            data, base, start = prev + buf, pos - len(prev), 0
            while True:
                i = data.find(b"PK\x03\x04", start)
                if i < 0:
                    break
                info = local_header(fh, base + i)
                if info and info["name"].lower().endswith(b".7z") and info["data_off"] + info["csize"] <= total:
                    return info
                start = i + 1
            prev = data[-4:]
            pos += len(buf)


def carve(path, info, dst):
    """Copy the payload (method 0, or deflate made of stored blocks) and check CRC32 and size."""
    crc, out_len, remaining = 0, 0, info["csize"]
    with open(path, "rb") as fin, open(dst, "wb") as fout:
        fin.seek(info["data_off"])
        while info["method"] == 0 and remaining > 0:
            chunk = fin.read(min(BUF, remaining))
            if not chunk:
                break
            fout.write(chunk)
            crc = zlib.crc32(chunk, crc)
            out_len += len(chunk)
            remaining -= len(chunk)
        while remaining > 0:
            head = fin.read(5)
            if len(head) < 5:
                break
            if (head[0] >> 1) & 3 != 0:
                print("  [!] 不是存储型 deflate 块", file=sys.stderr)
                break
            length = head[1] | (head[2] << 8)
            if (length ^ (head[3] | (head[4] << 8))) != 0xFFFF:
                print("  [!] LEN/NLEN 校验失败", file=sys.stderr)
                break
            payload = fin.read(length)
            fout.write(payload)
            crc = zlib.crc32(payload, crc)
            out_len += len(payload)
            remaining -= 5 + length
    good = (crc & 0xFFFFFFFF) == info["crc"] and out_len == info["usize"]
    print(f"  CRC=0x{crc & 0xFFFFFFFF:08x} 期望=0x{info['crc']:08x} 输出={out_len} 期望={info['usize']} "
          f"{'✅ 通过' if good else '❌ 失败'}")
    return good


def merge_volumes(paths, dst):
    with open(dst, "wb") as out:
        for p in sorted(paths):
            with open(p, "rb") as f:
                shutil.copyfileobj(f, out, BUF)
    return dst


def seven_zip_cli():
    for name in ("7z", "7za", "7zz"):
        exe = shutil.which(name)
        if exe:
            return exe
    return None


def extract(archive, dest, password):
    """Extract archive into dest; returns {relative name: (crc32, size)} for the CRC check (empty with the CLI)."""
    if py7zr is not None:
        with py7zr.SevenZipFile(archive, mode="r", password=password) as z:
            infos = {i.filename.replace("/", os.sep): (getattr(i, "crc32", None), i.uncompressed)
                     for i in z.list() if not i.is_directory}
        with py7zr.SevenZipFile(archive, mode="r", password=password) as z:
            z.extractall(path=dest)
        return infos
    exe = seven_zip_cli()
    if not exe:
        raise RuntimeError("缺少 py7zr (pip install py7zr) 且没有 7z 命令")
    res = subprocess.run([exe, "x", "-y", f"-o{dest}", f"-p{password or ''}", archive],
                         capture_output=True, text=True)
    if res.returncode != 0:
        text = res.stderr + res.stdout
        raise RuntimeError("Wrong password" if "Wrong password" in text else text.strip().splitlines()[-1:])
    return {}


def unwrap(archive, work, outdir, password, depth=0):
    if depth >= 6:
        raise RuntimeError("递归层数超过 6 层")
    stage = os.path.join(work, f"stage{depth}")
    shutil.rmtree(stage, ignore_errors=True)
    os.makedirs(stage)
    infos = extract(archive, stage, password)
    got = [os.path.join(r, f) for r, _, fs in os.walk(stage) for f in fs]
    if len(got) > 1 and all(re.search(r"\.7z\.\d{3}$", f, re.I) for f in got):
        print(f"  [层{depth}] 分卷 x{len(got)}, 合并后继续")
        merged = merge_volumes(got, os.path.join(work, f"merged{depth}.7z"))
        shutil.rmtree(stage, ignore_errors=True)
        return unwrap(merged, work, outdir, password, depth + 1)
    os.makedirs(outdir, exist_ok=True)
    ok, bad = 0, []
    for src in got:
        rel = os.path.relpath(src, stage)
        dst = os.path.join(outdir, rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.move(src, dst)
        want = infos.get(rel)
        if not want or not want[0]:
            continue
        crc = 0
        with open(dst, "rb") as f:
            for chunk in iter(lambda: f.read(BUF), b""):
                crc = zlib.crc32(chunk, crc)
        if (crc & 0xFFFFFFFF) == want[0] and os.path.getsize(dst) == want[1]:
            ok += 1
        else:
            bad.append(rel)
    shutil.rmtree(stage, ignore_errors=True)
    print(f"  [层{depth}] 解压 {len(got)} 个文件, CRC 通过 {ok}, 失败 {len(bad)}")
    for rel in bad:
        print(f"    ❌ CRC 不符: {rel}")
    if bad:
        raise RuntimeError(f"{len(bad)} 个文件 CRC 不符")
    return outdir


def main():
    ap = argparse.ArgumentParser(description="MP4/ZIP/7z 伪装归档解包")
    ap.add_argument("input")
    ap.add_argument("output", nargs="?")
    ap.add_argument("-p", "--password")
    ap.add_argument("--work-dir")
    ap.add_argument("--keep-work", action="store_true")
    args = ap.parse_args()

    src = os.path.abspath(args.input)
    if not os.path.isfile(src):
        print(f"输入不存在: {src}", file=sys.stderr)
        return 2
    kind, base = sniff(src), os.path.basename(src)
    stem = re.sub(r"\.7z\.\d{3}.*$", "", base, flags=re.I) if VOLUME.search(base) else os.path.splitext(base)[0]
    outdir = args.output or os.path.join(os.path.dirname(src), stem + "_out")
    work = args.work_dir or os.path.join(os.path.dirname(src), ".quark-unpack-work")
    os.makedirs(work, exist_ok=True)
    print(f"源文件: {src} 大小={os.path.getsize(src)} 类型={kind}")
    try:
        if kind == "7z":
            archive = src
            if VOLUME.search(base):
                prefix = re.sub(r"\.7z\.\d{3}.*$", "", src, flags=re.I)
                vols = sorted(v for v in glob.glob(glob.escape(prefix) + ".7z.*") if os.path.isfile(v))
                print(f"分卷 x{len(vols)}, 先合并")
                archive = merge_volumes(vols, os.path.join(work, "merged_input.7z"))
            unwrap(archive, work, outdir, args.password)
        elif kind in ("mp4", "zip"):
            info = find_embedded_7z(src)
            if not info:
                print("❌ 未找到内嵌 ZIP(.7z) 载荷", file=sys.stderr)
                return 1
            inner = os.path.join(work, "inner.7z")
            if not carve(src, info, inner):
                return 2
            unwrap(inner, work, outdir, args.password)
        else:
            print(f"不支持的文件类型: {kind}", file=sys.stderr)
            return 2
        count = sum(len(fs) for _, _, fs in os.walk(outdir))
        print(f"完成: {outdir} 文件数={count}")
        return 0
    except Exception as e:  # noqa: BLE001 - the caller reads the message
        print(f"❌ 解包失败: {type(e).__name__}: {e}", file=sys.stderr)
        return 1
    finally:
        if not args.keep_work:
            shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
