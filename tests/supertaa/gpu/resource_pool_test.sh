#!/bin/bash
# resource_pool_test.sh   (Linux: g++-mingw-w64-x86-64, wine, a Vulkan driver)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-$HERE/out}
mkdir -p "$OUT"
x86_64-w64-mingw32-g++ -std=c++20 -O1 -w -I "$HERE/stub" -I "$HERE/../../../src/mods/vr/d3d12" -o "$OUT/resource_pool_test.exe" "$HERE/resource_pool_test.cpp" -ld3d12 -ldxgi -ldxguid -static -static-libgcc -static-libstdc++
cd "$OUT" && rm -f pool_test.bin && ${RUN:-xvfb-run -a wine} ./resource_pool_test.exe && ${RUN:-xvfb-run -a wine} ./resource_pool_test.exe second
