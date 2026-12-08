"""Portable shader pack helpers shared with the native pack layout. No game data."""
import os,struct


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

def fnv1a64(b: bytes) -> int:
    h = 0xCBF29CE484222325
    for x in b:
        h ^= x
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h
