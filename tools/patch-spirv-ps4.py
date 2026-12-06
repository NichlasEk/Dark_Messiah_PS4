#!/usr/bin/env python3
"""Patch all SPIR-V shaders in sc2-spirv.pak for PS4 (libpsbc / vulkan-ps4):
1. Converts PushConstant blocks -> Uniform Buffer (DescriptorSet 0, Binding 15)
   so they pass libpsbc's standalone PS4 ABI while keeping full hp + at support.
2. Converts rare 3D (14) and Cube (36) OpTypeImage -> 2D (with .xy shuffle on
   their sample coordinates) since libpsbc PS4 standalone ABI only supports 2D
   fragment samplers.
"""
import struct
import sys

SPV_PACK_MAGIC = b"SC2SPV01"
SPV_PACK_ENTREE = 96
UBO_BINDING = 15


def patch_spv(spv_bytes, ubo_binding=UBO_BINDING):
    words = list(struct.unpack(f"<{len(spv_bytes) // 4}I", spv_bytes))
    assert words[0] == 0x07230203, "invalid SPIR-V magic"
    bound = words[3]

    # Pass 1: parse instructions & track types
    insts = []
    i = 5
    pc_vars = []
    max_binding = 0
    non2d_img_types = set()       # result_id of OpTypeImage with dim != 1 (2D)
    non2d_sampled_types = set()   # result_id of OpTypeSampledImage wrapping non2d_img_types
    non2d_ptr_types = set()       # result_id of OpTypePointer wrapping non2d_sampled_types
    non2d_vars = set()            # result_id of OpVariable with non2d_ptr_types
    non2d_loaded = set()          # result_id of OpLoad of non2d_vars
    float_id = None
    v2float_id = None

    while i < len(words):
        w0 = words[i]
        wc = w0 >> 16
        op = w0 & 0xFFFF
        inst = list(words[i : i + wc])

        if op == 22 and len(inst) == 3 and inst[2] == 32:  # OpTypeFloat 32
            float_id = inst[1]
        elif op == 23 and len(inst) == 4 and inst[2] == float_id and inst[3] == 2:  # OpTypeVector %float 2
            v2float_id = inst[1]
        elif op == 25 and len(inst) >= 4:  # OpTypeImage: result, sampled_type, dim, ...
            if inst[3] != 1:  # 3D (2) or Cube (3) -> 2D (1)
                non2d_img_types.add(inst[1])
                inst[3] = 1
        elif op == 27 and len(inst) >= 3:  # OpTypeSampledImage: result, img_type
            if inst[2] in non2d_img_types:
                non2d_sampled_types.add(inst[1])
        elif op == 32 and len(inst) >= 4:  # OpTypePointer: result, storage_class, type
            if inst[2] == 9:  # PushConstant -> Uniform
                inst[2] = 2
            if inst[3] in non2d_sampled_types:
                non2d_ptr_types.add(inst[1])
        elif op == 59 and len(inst) >= 4:  # OpVariable: type, result, storage_class
            if inst[3] == 9:  # PushConstant -> Uniform
                inst[3] = 2
                pc_vars.append(inst[2])
            if inst[1] in non2d_ptr_types:
                non2d_vars.add(inst[2])
        elif op == 61 and len(inst) >= 4:  # OpLoad: type, result, ptr
            if inst[1] in non2d_sampled_types or inst[3] in non2d_vars:
                non2d_loaded.add(inst[2])
        elif op == 71 and len(inst) >= 4 and inst[2] == 33:  # OpDecorate Binding
            if inst[3] > max_binding:
                max_binding = inst[3]
            if inst[3] >= ubo_binding:
                inst[3] = ubo_binding - 1

        insts.append((op, inst))
        i += wc

    # If we need v2float for 3D/Cube coord shuffle and it doesn't exist yet, allocate it
    need_v2float_decl = False
    if non2d_loaded and v2float_id is None and float_id is not None:
        v2float_id = bound
        bound += 1
        need_v2float_decl = True

    # Pass 2: rewrite OpImageSample* on non2d_loaded by inserting OpVectorShuffle %v2float %coord %coord 0 1
    rewritten = []
    for op, inst in insts:
        if op in (87, 88) and len(inst) >= 5 and inst[3] in non2d_loaded and v2float_id is not None:
            # OpImageSampleImplicitLod / ExplicitLod: type, result, sampled_img, coord, ...
            coord_id = inst[4]
            xy_id = bound
            bound += 1
            # OpVectorShuffle (op 79): 7 words: [7<<16|79, v2float_id, xy_id, coord_id, coord_id, 0, 1]
            rewritten.append((79, [(7 << 16) | 79, v2float_id, xy_id, coord_id, coord_id, 0, 1]))
            inst = list(inst)
            inst[4] = xy_id
            rewritten.append((op, inst))
        else:
            rewritten.append((op, inst))
        if need_v2float_decl and op == 22 and len(inst) == 3 and inst[1] == float_id:
            # Insert OpTypeVector %v2float %float 2 right after OpTypeFloat 32
            rewritten.append((23, [(4 << 16) | 23, v2float_id, float_id, 2]))
            need_v2float_decl = False

    # Pass 3: insert OpDecorate DescriptorSet 0 & Binding ubo_binding for pc_vars
    last_dec = -1
    for idx, (op, _) in enumerate(rewritten):
        if op in (71, 72, 73, 74):
            last_dec = idx
    insert_at = (last_dec + 1) if last_dec >= 0 else 0

    extra = []
    for vid in pc_vars:
        extra.append((71, [(4 << 16) | 71, vid, 34, 0]))
        extra.append((71, [(4 << 16) | 71, vid, 33, ubo_binding]))

    out_words = list(words[:5])
    out_words[3] = bound
    if extra and insert_at == 0:
        for _, einst in extra:
            out_words.extend(einst)
        for _, inst in rewritten:
            out_words.extend(inst)
    else:
        for idx, (op, inst) in enumerate(rewritten):
            out_words.extend(inst)
            if extra and idx == insert_at - 1:
                for _, einst in extra:
                    out_words.extend(einst)

    return struct.pack(f"<{len(out_words)}I", *out_words), max_binding, bool(pc_vars), bool(non2d_img_types)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else "extracted/sc2-spirv.pak"
    dst = sys.argv[2] if len(sys.argv) > 2 else "extracted/sc2-spirv-ps4.pak"

    data = open(src, "rb").read()
    magic, ver, n, off_idx, taille = struct.unpack("<8sIIQQ", data[:32])
    assert magic == SPV_PACK_MAGIC and ver == 1 and off_idx == 64

    new_entries = []
    blobs = bytearray()
    base_off = (64 + n * SPV_PACK_ENTREE + 15) & ~15
    patched_pc = 0
    patched_dim = 0
    max_b_seen = 0

    for i in range(n):
        ent = bytearray(data[64 + i * SPV_PACK_ENTREE : 64 + (i + 1) * SPV_PACK_ENTREE])
        h, ps, nent, nconst, nmots, nmots_o, pad, off_spv = struct.unpack("<QBBHIIIQ", ent[:32])

        spv1 = data[off_spv : off_spv + nmots * 4]
        p1, mb1, dpc1, ddim1 = patch_spv(spv1)
        if mb1 > max_b_seen:
            max_b_seen = mb1
        if dpc1:
            patched_pc += 1
        if ddim1:
            patched_dim += 1

        if nmots_o:
            spv2 = data[off_spv + nmots * 4 : off_spv + (nmots + nmots_o) * 4]
            p2, _, _, _ = patch_spv(spv2)
        else:
            p2 = b""

        while (base_off + len(blobs)) % 16 != 0:
            blobs.append(0)
        new_off = base_off + len(blobs)
        blobs.extend(p1)
        blobs.extend(p2)

        struct.pack_into("<QBBHIIIQ", ent, 0, h, ps, nent, nconst, len(p1) // 4, len(p2) // 4, 0, new_off)
        new_entries.append(bytes(ent))

    out = bytearray()
    pad_idx = base_off - (64 + n * SPV_PACK_ENTREE)
    total_size = base_off + len(blobs)
    hdr = bytearray(64)
    struct.pack_into("<8sIIQQ", hdr, 0, SPV_PACK_MAGIC, 1, n, 64, total_size)
    out.extend(hdr)
    for ent in new_entries:
        out.extend(ent)
    out.extend(b"\x00" * pad_idx)
    out.extend(blobs)

    assert len(out) == total_size
    open(dst, "wb").write(out)
    print(f"Patched {patched_pc}/{n} PushConstant, {patched_dim} 3D/Cube->2D -> {dst} ({total_size} bytes)")


if __name__ == "__main__":
    main()
