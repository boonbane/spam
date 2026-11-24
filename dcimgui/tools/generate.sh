#!/bin/sh

# This is identical to the C program next to it, except it doesn't handle
# Windows differently and it doesn't swallow progress output.
#
# If you balk at writing glue and tools in your project's language, this
# exists to show what a more "traditional" prebuild tool would look like

set -eu

cd "$(dirname "$0")/.."

export PYTHONDONTWRITEBYTECODE=1

imgui=$(spn path imgui)
script=$(spn path --tool-dep dear_bindings)/dear_bindings.py
python=build/generate/venv/bin/python
out=build/generate/out

rm -rf build/generate
mkdir -p "$out"

python3 -m venv build/generate/venv
"$python" -m pip -q install ply==3.11

"$python" "$script" --generateunformattedfunctions \
  -o "$out/dcimgui" \
  "$imgui/imgui.h"

"$python" "$script" --generateunformattedfunctions \
  -o "$out/dcimgui_internal" \
  --include "$imgui/imgui.h" \
  "$imgui/imgui_internal.h"

for backend in sdl2 opengl3 sdl3 sdlgpu3; do
  "$python" "$script" --backend \
    --include "$imgui/imgui.h" \
    --imconfig-path "$imgui/imconfig.h" \
    -o "$out/dcimgui_impl_$backend" \
    "$imgui/backends/imgui_impl_$backend.h"
done

rm -rf gen
mkdir gen
cp "$out"/*.h "$out"/*.cpp gen

set -- gen/*
echo "regenerated $# files in gen"
