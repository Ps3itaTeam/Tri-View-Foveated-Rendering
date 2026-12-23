#!/bin/bash
# scope_picture_test.sh <d3dcompiler_47.dll>   (Linux: g++-mingw-w64-x86-64, wine, a Vulkan driver)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/../../../src/mods/vr/d3d12
OUT=${OUT:-$HERE/out}
mkdir -p "$OUT"
x86_64-w64-mingw32-g++ -std=c++20 -O1 -w -I "$HERE/stub" -I "$SRC" -I "$HERE/../../../shared" -o "$OUT/scope_picture_test.exe" "$HERE/scope_picture_test.cpp" "$SRC/SuperTAA.cpp" "$SRC/FoveaComposite.cpp" \
  -ld3d12 -ldxgi -ld3dcompiler -ldxguid -static -static-libgcc -static-libstdc++
cp "$1" "$OUT/d3dcompiler_47.dll"
cd "$OUT" && ${RUN:-xvfb-run -a wine} ./scope_picture_test.exe "${@:2}"
