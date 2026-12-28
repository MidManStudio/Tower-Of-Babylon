#!/bin/bash
# Brought to u by MidManStudio
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/testing.md, section "tools/run_tests.sh"
# ============================================================================
# Builds and runs every headless C test using the build line in its own file header, from the project root (or the folder
# given as the first argument), then the Node and Python tests that can run here. Needs gcc, and for the optional ones
# node 18+, and python3 with numpy plus Mesa's EGL/GLES2 libraries (those are skipped, with a message, when missing).
#   bash tools/run_tests.sh
# Builds and runs every headless test using the build line in its own file header.
cd "${1:-$(dirname "$0")/..}" || exit 1
fail=0
for f in tests/*_headless.c; do
  line=$(grep -m1 -E '^//   cc ' "$f" | sed 's|^//   ||')
  [ -z "$line" ] && { echo "NO BUILD LINE: $f"; fail=1; continue; }
  out=/tmp/t_$(basename "$f" .c)
  line=${line//-o */-o $out}
  if ! eval "$line" 2>/tmp/build_err.txt; then echo "BUILD FAIL: $f"; head -5 /tmp/build_err.txt; fail=1; continue; fi
  if "$out" > /tmp/run_out.txt 2>&1; then echo "PASS  $f  ($(grep -c '^  ok\|ok:' /tmp/run_out.txt) ok lines)"; else echo "FAIL  $f"; tail -5 /tmp/run_out.txt; fail=1; fi
done
bash tests/server_smoke.sh >/tmp/smoke_out.txt 2>&1; src=$?
if [ $src -eq 77 ]; then echo "SKIP  tests/server_smoke.sh ($(head -1 /tmp/smoke_out.txt))"
elif [ $src -eq 0 ]; then echo "PASS  tests/server_smoke.sh  (the server and two bots as separate programs over real UDP, 10% packet loss each way, through mid-net's driver)"
else echo "FAIL  tests/server_smoke.sh"; tail -8 /tmp/smoke_out.txt; fail=1; fi
bash tests/net_session_check.sh >/tmp/net_session_out.txt 2>&1; nrc=$?
if [ $nrc -eq 77 ]; then echo "SKIP  tests/net_session_check.sh ($(head -1 /tmp/net_session_out.txt))"
elif [ $nrc -eq 0 ]; then echo "PASS  tests/net_session_check.sh  (real games over real sockets through the driver: host, join, walk, a link that goes quiet, a full game, leaving, the host leaving; sanitizers, no leaks)"
else echo "FAIL  tests/net_session_check.sh"; tail -8 /tmp/net_session_out.txt; fail=1; fi
bash tests/gvex_check.sh >/tmp/gvex_out.txt 2>&1; grc=$?
if [ $grc -eq 77 ]; then echo "SKIP  tests/gvex_check.sh ($(head -1 /tmp/gvex_out.txt))"
elif [ $grc -eq 0 ]; then echo "PASS  tests/gvex_check.sh  (the creatures of a session on Flecs: spawns, senses, walking, two worlds in one process, hurting; two clients over a bad link shown the same creatures; sanitizers, no leaks)"
else echo "FAIL  tests/gvex_check.sh"; tail -8 /tmp/gvex_out.txt; fail=1; fi
bash tests/server_smoke_quic.sh >/tmp/smoke_quic_out.txt 2>&1; qrc=$?
if [ $qrc -eq 77 ]; then echo "SKIP  tests/server_smoke_quic.sh ($(head -1 /tmp/smoke_quic_out.txt))"
elif [ $qrc -eq 0 ]; then echo "PASS  tests/server_smoke_quic.sh  (the server and bots over mid-net's QUIC, with discovery)"
else echo "FAIL  tests/server_smoke_quic.sh"; tail -8 /tmp/smoke_quic_out.txt; fail=1; fi
bash tests/net_driver_check.sh >/tmp/net_driver_out.txt 2>&1; drc=$?
if [ $drc -eq 77 ]; then echo "SKIP  tests/net_driver_check.sh ($(head -1 /tmp/net_driver_out.txt))"
elif [ $drc -eq 0 ]; then echo "PASS  tests/net_driver_check.sh  (the game's server and client over mid-net's driver: NO SIGNAL, a 6 s outage survived, a dead link ended at 10 s, hostile bytes, a full server, a reliable burst; under the sanitizers)"
else echo "FAIL  tests/net_driver_check.sh"; tail -8 /tmp/net_driver_out.txt; fail=1; fi
bash tests/floorgen_wasm_check.sh >/tmp/floorgen_wasm_out.txt 2>&1; wrc=$?
if [ $wrc -eq 77 ]; then echo "SKIP  tests/floorgen_wasm_check.sh ($(head -1 /tmp/floorgen_wasm_out.txt))"
elif [ $wrc -eq 0 ]; then echo "PASS  tests/floorgen_wasm_check.sh  ($(head -1 /tmp/floorgen_wasm_out.txt | sed 's/^floorgen_wasm_check: //'))"
else echo "FAIL  tests/floorgen_wasm_check.sh"; tail -8 /tmp/floorgen_wasm_out.txt; fail=1; fi
if bash tests/platform_check.sh >/tmp/platform_out.txt 2>&1; then echo "PASS  tests/platform_check.sh  (web, android and desktop all compile and agree with platform.h)"; else echo "FAIL  tests/platform_check.sh"; tail -8 /tmp/platform_out.txt; fail=1; fi
if bash tests/android_script_check.sh >/tmp/android_script_out.txt 2>&1; then echo "PASS  tests/android_script_check.sh  (the Android build script against a fake NDK and cargo: QUIC stage, fallback, link checks)"; else echo "FAIL  tests/android_script_check.sh"; grep FAIL /tmp/android_script_out.txt | head -8; fail=1; fi
if command -v node >/dev/null 2>&1; then
  if node tests/mdix_bridge_test.mjs 2>&1 | grep -v "^\[mdix\]" | tail -1 | grep -q "all passed"; then echo "PASS  tests/mdix_bridge_test.mjs"; else echo "FAIL  tests/mdix_bridge_test.mjs"; fail=1; fi
  if node tools/mdix_bake.mjs --check >/dev/null 2>&1; then echo "PASS  tools/mdix_bake.mjs --check (the baked config is up to date)"; else echo "FAIL  tools/mdix_bake.mjs --check: run node tools/mdix_bake.mjs"; fail=1; fi
  if node tools/floorgen_bake.mjs --check >/dev/null 2>&1; then echo "PASS  tools/floorgen_bake.mjs --check (the floor generator's baked data is up to date)"; else echo "FAIL  tools/floorgen_bake.mjs --check: run node tools/floorgen_bake.mjs"; fail=1; fi
else echo "SKIP  node tests (node is not installed)"; fi
if command -v python3 >/dev/null 2>&1 && python3 -c "import numpy" >/dev/null 2>&1; then
  out=$(python3 tests/shader_gles_test.py 2>&1); rc=$?
  if echo "$out" | grep -q "^SKIP"; then echo "SKIP  tests/shader_gles_test.py ($(echo "$out" | grep '^SKIP' | head -1))"; elif [ $rc -eq 0 ]; then echo "PASS  tests/shader_gles_test.py"; else echo "FAIL  tests/shader_gles_test.py"; echo "$out" | tail -5; fail=1; fi
else echo "SKIP  tests/shader_gles_test.py (python3 with numpy is not installed)"; fi
if command -v python3 >/dev/null 2>&1; then
  if PYTHONDONTWRITEBYTECODE=1 python3 tests/glb_check_test.py >/dev/null 2>&1; then echo "PASS  tests/glb_check_test.py (tools/glb_check.py on small .glb files the test builds: a good character and one thing wrong at a time)"; else echo "FAIL  tests/glb_check_test.py (run it to see which check)"; fail=1; fi
else echo "SKIP  tests/glb_check_test.py (python3 is not installed)"; fi
if command -v python3 >/dev/null 2>&1; then
  if PYTHONDONTWRITEBYTECODE=1 python3 tests/glb_info_test.py >/dev/null 2>&1; then echo "PASS  tests/glb_info_test.py (tools/glb_info.py on the three models in assets/models and on small .glb files the test builds)"; else echo "FAIL  tests/glb_info_test.py (run it to see which check)"; fail=1; fi
else echo "SKIP  tests/glb_info_test.py (python3 is not installed)"; fi
if command -v python3 >/dev/null 2>&1; then
  if PYTHONDONTWRITEBYTECODE=1 python3 tests/glb_bake_test.py >/dev/null 2>&1; then echo "PASS  tests/glb_bake_test.py (tools/glb_bake.py on a box the way FBX2glTF leaves it and on the files it refuses)"; else echo "FAIL  tests/glb_bake_test.py"; fail=1; fi
else echo "SKIP  tests/glb_bake_test.py (python3 is not installed)"; fi
if command -v python3 >/dev/null 2>&1; then
  if PYTHONDONTWRITEBYTECODE=1 python3 tests/prop_bake_test.py >/dev/null 2>&1; then echo "PASS  tests/prop_bake_test.py (tools/prop_bake.py: the primitives, a spec, a .glb part, every refusal, and that src/dungeon/prop_data.h is what the spec bakes to)"; else echo "FAIL  tests/prop_bake_test.py (run it to see which check)"; fail=1; fi
else echo "SKIP  tests/prop_bake_test.py (python3 is not installed)"; fi
if command -v python3 >/dev/null 2>&1; then
  if PYTHONDONTWRITEBYTECODE=1 python3 tools/vm_bake.py --check >/dev/null 2>&1; then echo "PASS  tools/vm_bake.py --check (src/weapons/vm_data.h is what the arm and gun models bake to)"; else echo "FAIL  tools/vm_bake.py --check: run python3 tools/vm_bake.py"; fail=1; fi
else echo "SKIP  tools/vm_bake.py --check (python3 is not installed)"; fi
exit $fail
