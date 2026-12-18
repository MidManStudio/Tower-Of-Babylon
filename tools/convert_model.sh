#!/bin/sh
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/models.md, section "tools/convert_model.sh"
# ============================================================================
# Converts an .fbx model to a binary glTF (.glb), the format the game loads, with FBX2glTF (https://github.com/facebookincubator/FBX2glTF, an x86-64 Linux / macOS / Windows program:
# it does NOT run on an ARM phone, so on the phone, upload the .fbx to Claude and the .glb comes back).
#   tools/convert_model.sh art_src/guns/AK47.fbx assets/models/guns/ak47.glb
# FBX2glTF is looked for in $FBX2GLTF, then on the PATH as FBX2glTF. Skinning and animation clips come across; textures are embedded. A model made in centimetres (guns often are) comes out in
# odd units: the game scales each one to a length in metres from assets/config/ (docs/models.md), so the conversion does not try to fix the size.
set -e
if [ "$#" -ne 2 ]; then echo "usage: $0 in.fbx out.glb" >&2; exit 2; fi
in="$1"; out="$2"
case "$out" in *.glb) base="${out%.glb}" ;; *) echo "the output must end in .glb" >&2; exit 2 ;; esac
conv="${FBX2GLTF:-$(command -v FBX2glTF || true)}"
if [ -z "$conv" ] || [ ! -x "$conv" ]; then echo "FBX2glTF not found: set FBX2GLTF to its path or put it on the PATH" >&2; exit 3; fi
"$conv" --binary --input "$in" --output "$base"
ls -l "$out"
python3 "$(dirname "$0")/glb_info.py" "$out" 2>/dev/null || true
