#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
glslangValidator -V tests/cube.vert -o "$out/cube.vert.spv"
glslangValidator -V tests/cube.frag -o "$out/cube.frag.spv"
python3 - "$out/cube.frag.spv" <<'PY'
import sys,importlib.util,pathlib
sys.path.insert(0,'tools')
spec=importlib.util.spec_from_file_location('patch','tools/patch-spirv-ps4.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
p=pathlib.Path(sys.argv[1]);p.write_bytes(m.patch_spv(p.read_bytes())[0])
PY
spirv-val "$out/cube.frag.spv"
cc -O2 -DSC2_TEST_CUBE_ATLAS -I runtime -I runtime/d3d9 tests/test_cube_atlas.c \
  runtime/d3d9/sc2_d3d9v.c -ldl -lpthread -lm -o "$out/test"
"$out/test" "$out/cube.vert.spv" "$out/cube.frag.spv"
