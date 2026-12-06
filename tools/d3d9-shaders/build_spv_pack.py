#!/usr/bin/env python3
"""
build_spv_pack.py — Parallel D3D9 SM2/3 bytecode -> SPIR-V -> sc2-spirv.pak (SC2SPV01) builder.

Uses d3d9sm.py + d3d9-vers-spirv.py (MIT, elkir0/sc2-android-recomp) across all CPU cores
to translate dumped/extracted D3D9 shader .bin files into the mmap-ready sc2-spirv.pak format
loaded by runtime/d3d9/sc2_spv_pack.c.

Usage:
    python3 tools/d3d9-shaders/build_spv_pack.py <shaders_dir> <out.pak> [-j N] [--skip-val]
"""
import argparse
import importlib.util
import os
import struct
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)


def _load_translator():
    spec = importlib.util.spec_from_file_location(
        "d3d9_vers_spirv", os.path.join(HERE, "d3d9-vers-spirv.py")
    )
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


_MOD = None


def _init_worker():
    global _MOD
    _MOD = _load_translator()


def _translate_one(args):
    path, fname, skip_val = args
    code = open(path, "rb").read()
    h = _MOD.fnv1a64(code)
    try:
        t = _MOD.Traducteur(code)
        glsl = t.glsl()
    except Exception as e:
        return None, (fname, f"glsl: {e}")

    ext = ".frag" if t.ps else ".vert"
    with tempfile.TemporaryDirectory() as tmp:
        gpath = os.path.join(tmp, "s" + ext)
        spath = os.path.join(tmp, "s.spv")
        with open(gpath, "w") as f:
            f.write(glsl)
        r = subprocess.run(
            ["glslangValidator", "-V", "-S", "frag" if t.ps else "vert", "-o", spath, gpath],
            capture_output=True,
            text=True,
        )
        if r.returncode != 0 or not os.path.exists(spath):
            msg = (r.stdout + r.stderr).strip().splitlines()
            return None, (fname, f"glslang: {msg[-1] if msg else 'fail'}")
        if not skip_val:
            rv = subprocess.run(["spirv-val", spath], capture_output=True, text=True)
            if rv.returncode != 0:
                msg = (rv.stdout + rv.stderr).strip().splitlines()
                return None, (fname, f"spirv-val: {msg[-1] if msg else 'fail'}")
        spv = open(spath, "rb").read()

    if len(spv) < 4 or (len(spv) & 3) != 0:
        return None, (fname, "invalid spv size")
    if struct.unpack_from("<I", spv, 0)[0] != 0x07230203:
        return None, (fname, "bad spv magic")

    entrees = list(t.entrees[:16])
    samplers = [t.samplers.get(k, 0) for k in range(16)]
    return (h, 1 if t.ps else 0, entrees, samplers, spv), None


def write_pack(entries, out_path):
    # Dedupe & sort by (hash, ps)
    by_key = {}
    for e in entries:
        by_key[(e[0], e[1])] = e
    items = [by_key[k] for k in sorted(by_key.keys())]
    n = len(items)

    off_index = 64
    cur = off_index + n * 96
    if cur & 15:
        cur = (cur + 15) & ~15

    offsets = []
    for h, ps, entrees, samplers, spv in items:
        offsets.append(cur)
        cur += len(spv)
        if cur & 15:
            cur = (cur + 15) & ~15
    total_size = cur

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    tmp_path = out_path + ".tmp"
    with open(tmp_path, "wb") as f:
        # 64-byte header
        f.write(b"SC2SPV01")
        f.write(struct.pack("<IIQQ", 1, n, off_index, total_size))
        f.write(b"\x00" * 32)
        # 96-byte index entries
        for (h, ps, entrees, samplers, spv), off_spv in zip(items, offsets):
            nent = min(len(entrees), 16)
            nmots = len(spv) // 4
            f.write(struct.pack("<QBBHIIIQ", h, ps, nent, 0, nmots, 0, 0, off_spv))
            ent_bytes = bytearray(48)
            for i in range(nent):
                r, u, x = entrees[i]
                ent_bytes[i * 3 + 0] = r & 0xFF
                ent_bytes[i * 3 + 1] = u & 0xFF
                ent_bytes[i * 3 + 2] = x & 0xFF
            f.write(ent_bytes)
            f.write(bytes(s & 0xFF for s in samplers[:16]))
        # Pad before blobs
        pos = f.tell()
        if pos < (offsets[0] if offsets else total_size):
            f.write(b"\x00" * ((offsets[0] if offsets else total_size) - pos))
        # Blobs
        for (h, ps, entrees, samplers, spv), off_spv in zip(items, offsets):
            assert f.tell() == off_spv, f"offset mismatch {f.tell()} != {off_spv}"
            f.write(spv)
            rem = len(spv) & 15
            if rem:
                f.write(b"\x00" * (16 - rem))
        assert f.tell() == total_size
    os.replace(tmp_path, out_path)
    return n, total_size


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("shaders_dir")
    ap.add_argument("out_pak")
    ap.add_argument("-j", "--jobs", type=int, default=os.cpu_count() or 8)
    ap.add_argument("--skip-val", action="store_true")
    args = ap.parse_args()

    files = sorted(
        f for f in os.listdir(args.shaders_dir)
        if f.endswith(".bin") and f[:3] in ("vs_", "ps_")
    )
    print(f"[spv-pack] Translating {len(files)} shaders with {args.jobs} workers...")
    t0 = time.time()
    work = [(os.path.join(args.shaders_dir, f), f, args.skip_val) for f in files]
    ok, fail = [], []
    with ProcessPoolExecutor(max_workers=args.jobs, initializer=_init_worker) as ex:
        for i, (res, err) in enumerate(ex.map(_translate_one, work, chunksize=8), 1):
            if res is not None:
                ok.append(res)
            else:
                fail.append(err)
            if i % 500 == 0 or i == len(files):
                dt = time.time() - t0
                print(f"[spv-pack] {i}/{len(files)} ({len(ok)} ok, {len(fail)} skipped) in {dt:.1f}s", flush=True)

    n, sz = write_pack(ok, args.out_pak)
    print(f"[spv-pack] Wrote {args.out_pak}: {n} entries, {sz / 1048576.0:.2f} MiB ({time.time() - t0:.1f}s)")


if __name__ == "__main__":
    main()
