#!/bin/sh
# Source folder for the installer ("fuente"): tracked files + the third-party code needed for Vulkan / DirectX 11, without tests.
# usage: tools/pack_src.sh <out_dir>
set -e
OUT="$1"; [ -n "$OUT" ] || { echo "usage: $0 <out_dir>"; exit 1; }
mkdir -p "$OUT"; git archive HEAD | tar -x -C "$OUT"
T="$OUT/third_party"; mkdir -p "$T/Vulkan-Headers/include"
cp -r third_party/Vulkan-Headers/include/vulkan third_party/Vulkan-Headers/include/vk_video "$T/Vulkan-Headers/include/"
cp third_party/Vulkan-Headers/LICENSE.md "$T/Vulkan-Headers/" 2>/dev/null || true
(cd third_party && tar -c --exclude=.git --exclude=Test --exclude=gtests --exclude=External glslang) | tar -x -C "$T"
(cd third_party && tar -c --exclude=.git --exclude='shaders*' --exclude=reference --exclude=tests-other --exclude=samples SPIRV-Cross) | tar -x -C "$T"
du -sh "$OUT" "$T"
