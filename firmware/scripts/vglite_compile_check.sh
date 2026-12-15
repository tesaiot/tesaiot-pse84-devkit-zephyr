#!/bin/bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# Object-level compile check for the BENTO VG-Lite module (modules/vglite).
#
# Compiles the VGLite core sources (from hal_infineon) and the Zephyr glue
# against the flag set of an existing Zephyr build directory, without
# needing a full application build that enables CONFIG_BENTO_VGLITE.
#
# Usage:
#   scripts/vglite_compile_check.sh [ZEPHYR_BUILD_DIR]
#
# Default build dir search order:
#   ~/zephyr-pse84/builds/cm55-display   (preferred: CM55 context)
#   ~/zephyr-pse84/builds/blinky-m33     (fallback: CM33 context)
#
# Exit code 0 = all objects compiled.

set -u

FW="$(cd "$(dirname "$0")/.." && pwd)"
WEST_TOP="${WEST_TOP:-$HOME/zephyr-pse84}"
GCNANO="$WEST_TOP/modules/hal/infineon/mtb-dsl-pse8xxgp/pdl/drivers/third_party/COMPONENT_GFXSS/vsi/gcnano"

BUILD_DIR="${1:-}"
if [ -z "$BUILD_DIR" ]; then
    for cand in "$WEST_TOP/builds/cm55-display" "$WEST_TOP/builds/plat-cm55-check" \
                "$WEST_TOP/builds/blinky-m33"; do
        if [ -f "$cand/compile_commands.json" ]; then
            BUILD_DIR="$cand"
            break
        fi
    done
fi
if [ -z "$BUILD_DIR" ] || [ ! -f "$BUILD_DIR/compile_commands.json" ]; then
    echo "ERROR: no Zephyr build dir with compile_commands.json found" >&2
    exit 2
fi
echo "== Using flags from: $BUILD_DIR"

OUT="${TMPDIR:-/tmp}/bento_vglite_cc.$$"
mkdir -p "$OUT"
trap 'rm -rf "$OUT"' EXIT

# Extract the compiler + flags used for kernel/init.c, minus -o/-c/deps.
BASE_CMD=$(python3 - "$BUILD_DIR/compile_commands.json" <<'EOF'
import json, shlex, sys
db = json.load(open(sys.argv[1]))
entry = next(e for e in db if e["file"].endswith("kernel/init.c"))
toks = shlex.split(entry["command"])
out, skip = [], False
for t in toks:
    if skip:
        skip = False
        continue
    if t in ("-o", "-c", "-MF", "-MT"):
        skip = True
        continue
    if t in ("-MD",) or t.endswith("init.c"):
        continue
    out.append(t)
print(shlex.join(out))
EOF
)

# Detect CM55 vs CM33 context from the flags.
case "$BASE_CMD" in
    *cortex-m55*) CORE_DEFS="-DCOMPONENT_CM55 -DCORE_NAME_CM55_0" ;;
    *)            CORE_DEFS="-DCOMPONENT_CM33 -DCORE_NAME_CM33_0" ;;
esac
# Secure CM33 blinky context needs the secure device header variant.
case "$BASE_CMD" in
    *COMPONENT_SECURE_DEVICE*) CORE_DEFS="$CORE_DEFS -DCOMPONENT_SECURE_DEVICE" ;;
esac

VGLITE_DEFS="-DPSE846GPS2DBZC4A \
  -DCONFIG_BENTO_VGLITE_LOG_LEVEL=3 \
  -DCONFIG_BENTO_VGLITE_REG_BASE=0x44800800 \
  -DCONFIG_BENTO_VGLITE_IRQ_NUM=139 \
  -DCONFIG_BENTO_VGLITE_IRQ_PRIO=2 \
  -DCONFIG_BENTO_VGLITE_HEAP_SIZE=0x200000 \
  -DCONFIG_BENTO_VGLITE_HEAP_ADDR=0x26200000 \
  -DCONFIG_BENTO_VGLITE_GPU_MEM_BASE=0x0"

INCS="-I$GCNANO/inc -I$GCNANO/VGLite -I$GCNANO/VGLiteKernel -I$GCNANO/VGLiteKernel/rtos -I$FW/modules/vglite/include"

THIRD_PARTY_W="-Wno-unused-variable -Wno-unused-but-set-variable -Wno-unused-function -Wno-sign-compare"

SOURCES_CORE="
$GCNANO/VGLite/vg_lite.c
$GCNANO/VGLite/vg_lite_image.c
$GCNANO/VGLite/vg_lite_matrix.c
$GCNANO/VGLite/vg_lite_path.c
$GCNANO/VGLite/vg_lite_stroke.c
$GCNANO/VGLiteKernel/vg_lite_kernel.c
"
SOURCES_GLUE="
$FW/modules/vglite/src/vg_lite_hal_zephyr.c
$FW/modules/vglite/src/bento_vglite.c
"

FAIL=0
for src in $SOURCES_CORE; do
    obj="$OUT/$(basename "$src" .c).o"
    echo "-- CC (core) $(basename "$src")"
    if ! eval "$BASE_CMD $CORE_DEFS $VGLITE_DEFS $INCS $THIRD_PARTY_W -c '$src' -o '$obj'"; then
        FAIL=1
    fi
done
for src in $SOURCES_GLUE; do
    obj="$OUT/$(basename "$src" .c).o"
    echo "-- CC (glue) $(basename "$src")"
    if ! eval "$BASE_CMD $CORE_DEFS $VGLITE_DEFS $INCS -c '$src' -o '$obj'"; then
        FAIL=1
    fi
done

if [ "$FAIL" -eq 0 ]; then
    echo "== VG-Lite compile check PASSED ($(ls "$OUT" | wc -l | tr -d ' ') objects)"
else
    echo "== VG-Lite compile check FAILED" >&2
fi
exit $FAIL
