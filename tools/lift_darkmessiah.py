#!/usr/bin/env python3
"""Lift Dark Messiah of Might and Magic (Single Player) Source Engine DLLs into C99.

Zero-copyright driver script: reads the player's local game directory and runs
the pure-Python x86-32 static recompiler (lift_x86.py) with deterministic,
non-overlapping 32-bit image bases (< 0x03000000).
"""
import argparse
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_GAME_DIR = ROOT / "data" / "Dark Messiah Might and Magic Single Player"
DEFAULT_RECONSTRUCTED_DIR = ROOT / "data" / "dll_analysis" / "reconstructed"

# Deterministic 64 KiB-aligned virtual address map (total ~42.5 MB, fits easily
# inside both Linux 2 GB arena and PS4 1280 MB WB_ONION DirectMemory arena).
STAGE1_DLLS = [
    ("bin/launcher.dll",          0x00400000),
    ("bin/tier0.dll",             0x00440000),
    ("bin/vstdlib.dll",           0x00480000),
    ("bin/filesystem_steam.dll",  0x004A0000),
]

CORE_DLLS = STAGE1_DLLS + [
    # engine/server/client stay at their exact native ImageBase (0x20000000 /
    # 0x22000000 / 0x24000000) so delta==0 and all absolute addresses inside
    # the 83 reconstructed SecuROM/SLL function bodies need zero extra relocs.
    ("bin/engine.dll",            0x20000000),
    ("bin/materialsystem.dll",    0x00C80000),
    ("bin/shaderapidx9.dll",      0x00D30000),
    ("bin/stdshader_dx9.dll",     0x00DE0000),
    ("bin/stdshader_hdr_dx9.dll", 0x00E30000),
    ("bin/studiorender.dll",      0x014D0000),
    ("bin/datacache.dll",         0x017B0000),
    ("bin/vphysics.dll",          0x017E0000),
    ("bin/vgui2.dll",             0x01920000),
    ("bin/vguimatsurface.dll",    0x01990000),
    ("bin/gameui.dll",            0x01A70000),
    ("bin/soundemittersystem.dll",0x01C40000),
    ("bin/unicode.dll",           0x01C80000),
    ("bin/vaudio_miles.dll",      0x01C90000),
    ("bin/mss32.dll",             0x01CA0000),
    ("bin/binkw32.dll",           0x01D30000),
    ("mm/bin/client.dll",         0x24000000),
    ("mm/bin/server.dll",         0x22000000),
    ("bin/datamodel.dll",         0x02C80000),
    ("bin/dmserializers.dll",     0x02D80000),
    ("bin/valve_avi.dll",         0x02DB0000),
    ("bin/stdshader_dx6.dll",     0x02DE0000),
    ("bin/stdshader_dx7.dll",     0x02E20000),
    ("bin/stdshader_dx8.dll",     0x02E50000),
]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--game-dir", type=Path, default=DEFAULT_GAME_DIR)
    ap.add_argument("--reconstructed-dir", type=Path, default=DEFAULT_RECONSTRUCTED_DIR,
                    help="Optional directory with *_sll_reconstructed.dll overrides")
    ap.add_argument("-o", "--out", type=Path, default=ROOT / "generated")
    ap.add_argument("-j", "--chunks", type=int, default=64)
    ap.add_argument("--stage1", action="store_true",
                    help="Lift only Stage 1 boot DLLs (launcher, tier0, vstdlib, filesystem_steam)")
    ap.add_argument("--pure", action="store_true", default=True,
                    help="Use pure-Python x86 decoder (python.wasm compatible, default ON)")
    ap.add_argument("--capstone", action="store_true",
                    help="Use Capstone instead of pure-Python decoder")
    args = ap.parse_args()

    dll_list = STAGE1_DLLS if args.stage1 else CORE_DLLS
    chunks = 8 if args.stage1 and args.chunks == 64 else args.chunks

    def resolve_dll(rel: str):
        orig = args.game_dir / rel
        if not orig.is_file():
            raise SystemExit(f"Missing {orig}")
        if args.reconstructed_dir and args.reconstructed_dir.is_dir():
            cand = args.reconstructed_dir / f"{orig.stem}_sll_reconstructed.dll"
            if cand.is_file():
                try:
                    override_rel = str(cand.resolve().relative_to(ROOT))
                except ValueError:
                    override_rel = str(cand)
                print(f"[dm-lift] Using reconstructed {orig.name} -> {override_rel}")
                return cand, orig.name, override_rel
        return orig, orig.name, None

    first_rel, first_base = dll_list[0]
    first_path, _, _ = resolve_dll(first_rel)

    cmd = [
        sys.executable,
        str(ROOT / "tools" / "lift_x86.py"),
        f"{first_path}@0x{first_base:08x}",
        "-o", str(args.out),
        "-j", str(chunks),
    ]
    if not args.capstone:
        cmd.append("--pure")

    manifest = []
    resolved = []
    for rel, base in dll_list:
        p, name, override_rel = resolve_dll(rel)
        manifest.append({"rel": rel, "name": name, "base": base, "override": override_rel})
        resolved.append((p, base))
    for p, base in resolved[1:]:
        cmd.extend(["--dll", f"{p}@0x{base:08x}"])

    args.out.mkdir(parents=True, exist_ok=True)
    # Write a C header with the deterministic DLL base table so runtime/main.c
    # loads the exact same binaries at the exact same guest addresses.
    hdr = args.out / "dm_dll_map.h"
    with open(hdr, "w") as f:
        f.write("/* Auto-generated by tools/lift_darkmessiah.py */\n")
        f.write("#ifndef DM_DLL_MAP_H\n#define DM_DLL_MAP_H\n#include <stdint.h>\n\n")
        f.write("typedef struct DmDllSpec { const char *rel_path; const char *name; uint32_t base; const char *override_path; } DmDllSpec;\n\n")
        f.write("static const DmDllSpec g_dm_dll_map[] = {\n")
        for m in manifest:
            ov = f'"{m["override"]}"' if m["override"] else "NULL"
            f.write(f'    {{ "{m["rel"]}", "{m["name"]}", 0x{m["base"]:08x}u, {ov} }},\n')
        f.write("};\n")
        f.write(f"#define DM_DLL_MAP_COUNT {len(manifest)}u\n")
        f.write("#endif\n")

    print(f"[dm-lift] Lifting {len(dll_list)} DLLs into {args.out} ({chunks} chunks)...")
    subprocess.run(cmd, check=True)
    from dm_hotpaths import apply
    apply(args.out)


if __name__ == "__main__":
    main()
