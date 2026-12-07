#!/bin/sh
# Requires a built Linux backend, Vulkan device, glslangValidator and a C compiler.
set -eu
cd "$(dirname "$0")/.."
build=${1:-build-wayland}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
glslangValidator -V tests/query.vert -o "$out/query.vert.spv"
glslangValidator -V tests/query.frag -o "$out/query.frag.spv"
cc -O2 -I runtime/d3d9 tests/test_occlusion.c \
  "$build/CMakeFiles/dark_messiah_recomp.dir/runtime/d3d9/sc2_d3d9v.c.o" \
  -ldl -lpthread -lm -o "$out/test"
"$out/test" "$out/query.vert.spv" "$out/query.frag.spv"
SC2_VK_SYNCHRONE=1 "$out/test" "$out/query.vert.spv" "$out/query.frag.spv"
