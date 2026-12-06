#!/usr/bin/env python3
"""Build an external PS4 precompiled GCN shader cache (SC2GCN01) from sc2-spirv-ps4-full.pak.

Uses host libpsbc.a across all CPU cores with persistent worker processes so PS4 never
needs to run libpsbc.orbis.a at runtime (0 runtime compile crashes, 0 shader stutter).

Usage:
    python3 tools/build-ps4-gcn-pack.py <ps4_stack_dir> <in_spirv_ps4.pak> <out_gcn.pak> [-j N]
"""
import argparse
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

BATCH_CPP = r"""
#include "psbc_compile.h"
#include <cstdio>
#include <cstdint>
#include <vector>

int main() {
    uint32_t hdr[4];
    while (std::fread(hdr, sizeof(uint32_t), 4, stdin) == 4) {
        uint32_t nwords = hdr[0], stage = hdr[1], uniforms = hdr[2], textures = hdr[3];
        if (nwords < 5 || nwords > 1024 * 1024) return 2;
        std::vector<uint32_t> words(nwords);
        if (std::fread(words.data(), sizeof(uint32_t), nwords, stdin) != nwords) return 3;
        PsbcCompileOptions opts{};
        opts.target = PSBC_TARGET_PS4_BASE;
        opts.stage = static_cast<PsbcStage>(stage);
        opts.entrypoint = "main";
        opts.optimise = true;
        opts.validate_resource_layout = true;
        opts.uniform_binding_mask = uniforms;
        opts.texture_binding_mask = textures;
        PsbcShaderOutput bin{};
        PsbcResult res = psbc_compile_shader(words.data(), words.size() * 4, &opts, &bin);
        uint32_t out_len = (res == PSBC_RESULT_OK && bin.data && bin.size) ? static_cast<uint32_t>(bin.size) : 0u;
        if (std::fwrite(&out_len, sizeof(uint32_t), 1, stdout) != 1) return 4;
        if (out_len) {
            if (std::fwrite(bin.data, 1, out_len, stdout) != out_len) return 5;
            psbc_free_output(&bin);
        }
        std::fflush(stdout);
    }
    return 0;
}
"""

HASH_CPP = r"""
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static uint64_t fnv1a64(const uint8_t *p, size_t n) {
    uint64_t h = 0xCBF29CE484222325ULL;
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 0x100000001B3ULL; }
    return h;
}

int main(int argc, char **argv) {
    if (argc < 2) return 1;
    FILE *f = std::fopen(argv[1], "rb");
    if (!f) return 2;
    uint8_t hdr[64];
    if (std::fread(hdr, 1, 64, f) != 64) return 3;
    uint32_t count = 0; uint64_t idx_off = 0;
    std::memcpy(&count, hdr + 12, 4);
    std::memcpy(&idx_off, hdr + 16, 8);
    std::vector<uint8_t> idx(count * 96ULL);
    std::fseek(f, (long)idx_off, SEEK_SET);
    if (std::fread(idx.data(), 1, idx.size(), f) != idx.size()) return 4;
    std::vector<uint8_t> buf;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *e = idx.data() + (size_t)i * 96;
        uint32_t words = 0; uint64_t off = 0;
        std::memcpy(&words, e + 12, 4);
        std::memcpy(&off, e + 24, 8);
        size_t sz = (size_t)words * 4;
        if (buf.size() < sz) buf.resize(sz);
        std::fseek(f, (long)off, SEEK_SET);
        uint64_t h = 0;
        if (std::fread(buf.data(), 1, sz, f) == sz) h = fnv1a64(buf.data(), sz);
        std::fwrite(&h, 8, 1, stdout);
    }
    return 0;
}
"""


def fnv1a64(b: bytes) -> int:
    h = 0xCBF29CE484222325
    for x in b:
        h ^= x
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def collect_dim3d_keys(raw_pak: Path) -> set[int]:
    """Return shader keys of pixel shaders that declare OpTypeImage Dim=3D in the unpatched SPIR-V pack."""
    keys: set[int] = set()
    with raw_pak.open("rb") as f:
        hdr = f.read(64)
        magic, version, count, index, length = struct.unpack_from("<8sIIQQ", hdr)
        if (magic, version, index) != (b"SC2SPV01", 1, 64):
            raise ValueError(f"Invalid raw SC2SPV01 pack: {raw_pak}")
        f.seek(index)
        idx_bytes = f.read(count * 96)
        for i in range(count):
            key, ps, _, _, words, shadows, _, offset = struct.unpack_from("<QBBHIIIQ", idx_bytes, i * 96)
            if ps != 1 or shadows:
                continue
            f.seek(offset)
            head = f.read(min(words * 4, 2048))
            nw = len(head) // 4
            w = struct.unpack(f"<{nw}I", head)
            pos = 5
            while pos < nw:
                ln, op = w[pos] >> 16, w[pos] & 0xFFFF
                if ln == 0 or op == 54:  # OpFunction
                    break
                if op == 25 and ln >= 4 and pos + 3 < nw and w[pos + 3] == 2:  # OpTypeImage Dim=3D
                    keys.add(key)
                    break
                pos += ln
    return keys


def neutral_grade(source: bytes) -> bytes:
    """Keep tonemapped RGB in rX when a PS4 3D volume LUT cannot be sampled.

    Removes the 6-instruction in-place 3D LUT lookup sequence (already rewritten to .xy by
    patch-spirv-ps4.py):
        OpLoad %s, OpLoad %rval %rvar, OpVectorShuffle .xyz, OpVectorShuffle .xy,
        OpImageSampleImplicitLod/ExplicitLod, OpStore %rvar %res
    """
    words = struct.unpack(f"<{len(source)//4}I", source)
    insts = []
    i = 5
    while i < len(words):
        length, op = words[i] >> 16, words[i] & 0xFFFF
        insts.append((i, i + length, op, words[i : i + length]))
        i += length
    for idx in range(len(insts) - 5):
        _, _, op0, w0 = insts[idx]
        _, _, op1, w1 = insts[idx + 1]
        _, _, op2, w2 = insts[idx + 2]
        _, _, op3, w3 = insts[idx + 3]
        _, _, op4, w4 = insts[idx + 4]
        _, _, op5, w5 = insts[idx + 5]
        if op0 == 61 and op1 == 61 and op2 == 79 and op3 == 79 and op4 in (87, 88) and op5 == 62:
            if (
                len(w2) == 8 and w2[3] == w1[2] and w2[4] == w1[2] and w2[5:8] == (0, 1, 2)
                and len(w3) == 7 and w3[3] == w2[2] and w3[4] == w2[2] and w3[5:7] == (0, 1)
                and w4[3] == w0[2] and w4[4] == w3[2]
                and w5[1] == w1[3] and w5[2] == w4[2]
            ):
                start = insts[idx][0]
                end = insts[idx + 5][1]
                return source[: 4 * start] + source[4 * end :]
    return source


def compile_chunk(compiler_path: str, items):
    """Run a persistent worker process; restart it automatically if any single shader crashes."""
    results = []
    proc = None
    failed = 0

    def start_proc():
        return subprocess.Popen(
            [compiler_path],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
        )

    proc = start_proc()
    for spv_hash, spv_size, stage, uniforms, textures, compiled_src in items:
        if proc.poll() is not None:
            proc = start_proc()
        frame = struct.pack("<4I", len(compiled_src) // 4, stage, uniforms, textures) + compiled_src
        try:
            proc.stdin.write(frame)
            proc.stdin.flush()
            hdr = proc.stdout.read(4)
            if len(hdr) != 4:
                raise EOFError("worker died")
            out_len = struct.unpack("<I", hdr)[0]
            if out_len == 0:
                failed += 1
                continue
            gcn = proc.stdout.read(out_len)
            if len(gcn) != out_len:
                raise EOFError("short gcn read")
            results.append((spv_hash, spv_size, stage, uniforms, textures, gcn))
        except Exception:
            failed += 1
            try:
                proc.kill()
                proc.wait()
            except Exception:
                pass
            proc = start_proc()

    try:
        proc.stdin.close()
        proc.wait(timeout=5)
    except Exception:
        try:
            proc.kill()
        except Exception:
            pass
    return results, failed


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("ps4_stack", type=Path)
    ap.add_argument("in_pak", type=Path)
    ap.add_argument("out_pak", type=Path)
    ap.add_argument("--raw-pak", type=Path, default=None,
                    help="Unpatched SC2SPV01 pack to detect all Dim=3D LUT shaders (default: sibling sc2-spirv-full.pak)")
    ap.add_argument("-j", "--jobs", type=int, default=os.cpu_count() or 8)
    args = ap.parse_args()

    t0 = time.time()
    psbc = args.ps4_stack / "opengnm-psbc"

    raw_pak = args.raw_pak
    if raw_pak is None:
        cand = args.in_pak.parent / "sc2-spirv-full.pak"
        if cand.is_file():
            raw_pak = cand
    if raw_pak is not None and raw_pak.is_file():
        dim3d_keys = collect_dim3d_keys(raw_pak)
        print(f"[gcn-pack] Detected {len(dim3d_keys)} Dim=3D LUT shaders from {raw_pak.name} ({time.time()-t0:.1f}s)", flush=True)
    else:
        dim3d_keys = {0xde936e96f6262a87}
        print("[gcn-pack] Warning: --raw-pak not found, only patching Mar Sara LUT de936e96f6262a87", flush=True)
    data = args.in_pak.read_bytes()
    magic, version, count, index, length = struct.unpack_from("<8sIIQQ", data)
    if (magic, version, index, length) != (b"SC2SPV01", 1, 64, len(data)):
        raise ValueError(f"Invalid SC2SPV01 pack: {args.in_pak}")

    print(f"[gcn-pack] Loaded {args.in_pak} ({count} shaders, {len(data)/1048576:.1f} MiB)", flush=True)

    with tempfile.TemporaryDirectory() as tmp:
        hcpp = Path(tmp) / "hash.cpp"
        hbin = Path(tmp) / "hash-pack"
        hcpp.write_text(HASH_CPP)
        subprocess.run(["c++", "-O3", str(hcpp), "-o", str(hbin)], check=True)
        raw_hashes = subprocess.check_output([str(hbin), str(args.in_pak)])
        hashes = struct.unpack(f"<{count}Q", raw_hashes)
        print(f"[gcn-pack] Hashed {count} shaders in C++ ({time.time()-t0:.1f}s)", flush=True)

        # Dedupe by (spv_hash, spv_size, stage, uniforms, textures)
        work = []
        seen = set()
        lut_patched = 0
        for i in range(count):
            key, ps, _, _, words, shadows, _, offset = struct.unpack_from("<QBBHIIIQ", data, index + i * 96)
            if ps not in (0, 1) or shadows:
                continue
            stage, uniforms, textures = (5, 0x8002, 0x7FFC) if ps else (1, 0x8001, 0)
            src = data[offset : offset + 4 * words]
            if len(src) != 4 * words or src[:4] != b"\x03\x02\x23\x07":
                continue
            spv_hash = hashes[i]
            k = (spv_hash, len(src), stage, uniforms, textures)
            if k in seen:
                continue
            seen.add(k)
            if key in dim3d_keys:
                compiled_src = neutral_grade(src)
                if compiled_src is not src:
                    lut_patched += 1
            else:
                compiled_src = src
            work.append((spv_hash, len(src), stage, uniforms, textures, compiled_src))

        print(f"[gcn-pack] Compiling {len(work)} unique shaders ({lut_patched} 3D LUTs patched to neutral_grade) with {args.jobs} persistent libpsbc workers...", flush=True)

        cpp = Path(tmp) / "batch.cpp"
        compiler = Path(tmp) / "batch-psbc"
        cpp.write_text(BATCH_CPP)
        subprocess.run(
            ["c++", "-O2", "-I", str(psbc / "libpsbc"), str(cpp), str(psbc / "libpsbc.a"),
             "-pthread", "-lm", "-o", str(compiler)],
            check=True,
        )

        # Split work into chunks (more chunks than workers for smooth load balancing & progress)
        chunk_size = 250
        chunks = [work[i : i + chunk_size] for i in range(0, len(work), chunk_size)]
        all_ok = []
        total_fail = 0
        done_shaders = 0

        with ThreadPoolExecutor(max_workers=args.jobs) as ex:
            futs = [ex.submit(compile_chunk, str(compiler), ch) for ch in chunks]
            for idx_c, fut in enumerate(futs, 1):
                res, fail = fut.result()
                all_ok.extend(res)
                total_fail += fail
                done_shaders += len(chunks[idx_c - 1])
                if idx_c % 20 == 0 or idx_c == len(chunks):
                    print(
                        f"[gcn-pack] {done_shaders}/{len(work)} ({len(all_ok)} ok, {total_fail} failed) in {time.time()-t0:.1f}s",
                        flush=True,
                    )

    # Sort by (spv_hash, spv_size, stage, uniforms, textures)
    all_ok.sort(key=lambda e: (e[0], e[1], e[2], e[3], e[4]))
    n = len(all_ok)
    header_size = 32
    entry_size = 32
    cur = header_size + n * entry_size
    if cur & 15:
        cur = (cur + 15) & ~15

    offsets = []
    for e in all_ok:
        offsets.append(cur)
        cur += len(e[5])
        if cur & 15:
            cur = (cur + 15) & ~15
    total_size = cur

    args.out_pak.parent.mkdir(parents=True, exist_ok=True)
    tmp_out = Path(str(args.out_pak) + ".tmp")
    with open(tmp_out, "wb") as f:
        f.write(b"SC2GCN01")
        f.write(struct.pack("<IIQQ", 1, n, total_size, 0))
        for (spv_hash, spv_size, stage, uniforms, textures, gcn), off in zip(all_ok, offsets):
            f.write(struct.pack("<QIIIIII", spv_hash, spv_size, stage, uniforms, textures, off, len(gcn)))
        pos = f.tell()
        if pos < (offsets[0] if offsets else total_size):
            f.write(b"\x00" * ((offsets[0] if offsets else total_size) - pos))
        for (_, _, _, _, _, gcn), off in zip(all_ok, offsets):
            assert f.tell() == off
            f.write(gcn)
            rem = len(gcn) & 15
            if rem:
                f.write(b"\x00" * (16 - rem))
        assert f.tell() == total_size
    os.replace(tmp_out, args.out_pak)
    print(
        f"[gcn-pack] Wrote {args.out_pak}: {n} entries ({total_fail} failed), "
        f"{total_size / 1048576.0:.2f} MiB in {time.time()-t0:.1f}s",
        flush=True,
    )


if __name__ == "__main__":
    main()
