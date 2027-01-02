#!/bin/bash
# XPan code that can be checked without a camera (called by build_xpan.sh).
#   build_tools/xpan_host_tests.sh            -> run the checks
#   build_tools/xpan_host_tests.sh OUT_DIR    -> also write HUD screens (.ppm)
set -euo pipefail
cd "$(dirname "$0")/.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
C="gcc -std=gnu99 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-sign-compare -Wno-format-extra-args"
# Values used by the tests below
{ grep -hE '^#define (SHOOTMODE_(P|TV|AV|M|BULB)|WB_[A-Z]+|PICQ_RAW_JPG_LARGE_FINE|DRIVE_SINGLE|DRIVE_SELFTIMER_(REMOTE|CONTINUOUS)) ' src/property.h
  echo '#define DRIVE_SELFTIMER_2SEC 0x11'; echo '#define DRIVE_CONTINUOUS 1'; } > "$T/xpan_sim_defs.inc"
# Halation pixel code (src/xpan-halation.inc)
halation() {
  gcc -std=gnu99 -O2 -fno-strict-aliasing -Wall -Werror -o "$T/halation" build_tools/xpan_halation_test.c -lm
  "$T/halation" selftest
}
# Film grain pixel code (src/xpan-film-pixels.inc)
grain() {
  gcc -std=gnu99 -O2 -fno-strict-aliasing -Wall -Werror -o "$T/grain" build_tools/xpan_grain_test.c
  "$T/grain"
}
# Both as the camera compiles them (ARM assembly), in an emulator
pixels_arm() {
  command -v arm-none-eabi-gcc >/dev/null || { echo "skipped: ARM $1 test (no arm-none-eabi-gcc)"; return 0; }
  local name=$1; shift
  arm-none-eabi-gcc -std=gnu99 -Os -march=armv5te -marm -mfloat-abi=soft -fno-strict-aliasing -fomit-frame-pointer \
    -Wall -Werror -static --specs=nosys.specs -Wl,--no-warnings -Wl,-Ttext=0x10000 -o "$T/$name.elf" "$@" -lm
  python3 -I build_tools/xpan_halation_arm_test.py "$T/$name.elf" "$name"
}
# Setting steps, AF box, kept Canon settings
ui() {
  $C -Werror -I"$T" -o "$T/ui" build_tools/xpan_ui_test.c
  "$T/ui"
}
# LUT file reader: the fast path against the general one
cube() {
  gcc -std=gnu99 -O2 -Wall -Werror -o "$T/cube" build_tools/xpan_cube_test.c
  "$T/cube" data/XPAN/*.cube data/XPAN/LUTS/*.cube extras/LUT_tools/film/*.cube
}
# HUD controls against a simulated Canon
controls() {
  { sed -n '/^static volatile int pending_field/,/^}/p; /^static void set_wb_mode/,/^\/\* While the XPan HUD owns/p' src/xpan-hud-controls.c | sed '$d'
    sed -n '/^#define MPU_DIALS/,/^static volatile int mpu_btn13_ms/p; /^static int dial_camera_value/,/^static int mpu_recv_hook/p' src/xpan-hud-controls.c | sed '$d'
    sed -n '/^static void dial_resync/,/^}/p; /^static void take_blocked_clicks/,/^}/p; /^static void handle_values/,/^}/p' src/xpan-hud-controls.c; } > "$T/xpan_controls_cut.inc"
  $C -Werror -I"$T" -Isrc -o "$T/controls" build_tools/xpan_controls_test.c
  "$T/controls"
}
# The HUD itself, with the camera's own tables and geometry
hud() {
{
  for A in values_iso codes_iso values_shutter values_aperture codes_aperture; do
    sed -n "/^const uint[0-9]*_t $A\[/,/}/p" src/lens.c
  done
  echo 'static int raw2index(const uint8_t *c, int n, int raw) { for (int i=0;i<n;i++) if (c[i]>=raw) return i; return 0; }'
  echo '#define RAW2VALUE(p,raw) ((int)values_##p[raw2index(codes_##p,COUNT(codes_##p),raw)])'
  grep -hE '^ *#define (SHUTTER_BULB|EOSM_XPAN_[A-Z_]*WIDTH)' src/*.h src/*.c | sort -u
  sed -n '/^const char \* lens_format_shutter(/,/^}/p' src/lens.c
  sed -n '/^static int xpan_photo_get_lens_equivalents/,/^}/p' src/flexinfo.c
  sed -n '/^int xpan_photo_get_preview_rect/,/^int xpan_photo_get_monitor_rect/p' src/cropmarks.c | sed '$d'
} > "$T/xpan_sim_cut.inc"
sed -i 's/\[[A-Z]*_ARRAY_LEN\]/[]/' "$T/xpan_sim_cut.inc"
$C -DCONFIG_XPAN=1 -DCONFIG_EOSM=1 -I"$T" -Isrc -o "$T/hud" build_tools/xpan_hud_sim.c
"$T/hud" data/fonts ${1:+"$1"}
}
halation > "$T/1.log" 2>&1 & A=$!
ui       > "$T/2.log" 2>&1 & B=$!
controls > "$T/3.log" 2>&1 & D=$!
hud "$@" > "$T/4.log" 2>&1 & E=$!
pixels_arm halation build_tools/xpan_halation_test.c build_tools/xpan_pixels_plain.c > "$T/5.log" 2>&1 & F=$!
cube     > "$T/6.log" 2>&1 & G=$!
grain    > "$T/7.log" 2>&1 & H=$!
pixels_arm grain build_tools/xpan_grain_test.c > "$T/8.log" 2>&1 & I=$!
python3 -I build_tools/xpan_texts_test.py > "$T/9.log" 2>&1 & J=$!
RC=0
wait $A || RC=1
wait $B || RC=1
wait $D || RC=1
wait $E || RC=1
wait $F || RC=1
wait $G || RC=1
wait $H || RC=1
wait $I || RC=1
wait $J || RC=1
cat "$T"/[1-9].log
exit $RC
