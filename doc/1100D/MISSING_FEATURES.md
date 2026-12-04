# 1100D: what's missing, and why

Status on branch `lvgl_ui` (2026-12-04).  How this was made:

- the effective feature set of each cam was taken from the preprocessor
  (`config-defines.h` -> `internals.h` + `features.h` + `all_features.h`,
  `arm-none-eabi-gcc -E -dM`), not from reading `features.h`;
- compared against EOS M 2.0.2 (Digic 5), and against 550D 1.0.9 and
  600D 1.0.2, which are Digic 4 like the 1100D and share most of its
  firmware, so they are the better reference for what is portable;
- every module was built and its imports checked against
  `t3_105.sym` from the same build.

Nothing here was tested on the camera.


## 0. The constraint: memory for the core

The 1100D loads ML into memory taken from Canon's AllocateMemory pool
(`src/boot-d45-am.c`): `RESTARTSTART = 0xC80100`, pool end moved from
0xD00000 to 0xC80000, so 512 kB for ML (code + data + bss).

Current build (`arm-none-eabi-size platform/1100D.105/build/magiclantern`):
text 394 kB + data 49 kB + bss 54 kB = 498 kB, ending at 0xCF9A00.
**About 26 kB free.**  That is why `features.h` disables a block of
features "because autoexec.bin gets too big and does not boot".

550D and 600D reserve 576 kB: `RESTARTSTART = 0xC70100`, pool end
0xC70000 (the `CONFIG_550D || CONFIG_600D` branch in
`boot-d45-am.c`).  Giving the 1100D the same (+64 kB) is likely the
first step for anything below; the cost is 64 kB less in Canon's
AllocateMemory pool, which on this cam is already small.  Needs a
camera test (boot, LiveView, movie recording, photo burst).

Other `CONFIG_LOW_MEM_CAM` limits (independent of the above):

| limit | 1100D | others | where |
|---|---|---|---|
| modules loaded | 16 | 64 | `src/module.h` `MODULE_COUNT_MAX` |
| patches / function hooks | 16 / 16 | 32 / 32 | `src/patch.h` |
| My Menu entries | fewer | full | `src/menu.c` (`MY_MENU_ENTRY`) |


## 1. Disabled only for size

Code that already works on other cams (550D and 600D are DIGIC 4 like
the 1100D; EOS M is DIGIC 5, see doc/CAMERAS_DIGIC.md), turned off in
`platform/1100D.105/features.h` to fit the 512 kB.  Nothing to reverse
engineer; each needs room (section 0) and a quick test.

| feature | what the user gets | other cams |
|---|---|---|
| `FEATURE_STICKY_HALFSHUTTER` | half-shutter latch (Shoot / Prefs) | EOS M, 550D, 600D |
| `FEATURE_JUNKIE_MENU` | compact "junkie" menu mode | all |
| `FEATURE_FLEXINFO` | configurable info bars | EOS M, 550D |
| `FEATURE_SHOW_SHUTTER_COUNT` | shutter count (Debug) | EOS M, 550D, 600D |
| `FEATURE_SHOW_CMOS_TEMPERATURE` | sensor temperature | EOS M, 550D, 600D |
| `FEATURE_SHOW_FREE_MEMORY` | free memory dialog | EOS M, 550D, 600D |
| `FEATURE_SHOW_TASKS`, `FEATURE_SHOW_CPU_USAGE` + `CONFIG_TSKMON` | task list, CPU usage; also needed by the lvgl_ui profiling build | EOS M, 550D, 600D |
| `FEATURE_SHOW_GUI_EVENTS` | key event viewer (useful for porting!) | EOS M, 550D, 600D |
| `FEATURE_SHOW_IMAGE_BUFFERS_INFO` | image buffer info | EOS M, 550D |
| `FEATURE_SHOW_EDMAC_INFO` | EDMAC channel info | EOS M, 550D |

Most are debug tools; for porting work the cheap wins are
`SHOW_GUI_EVENTS`, `SHOW_FREE_MEMORY` and `CONFIG_TSKMON`.


## 2. Needs reverse engineering on the 1100D

The cam lacks a `CONFIG_*` capability in `internals.h`, so the features
built on it are off.  These need finding addresses / registers / how
Canon does it on this firmware.

| missing capability | features it unlocks | notes |
|---|---|---|
| `CONFIG_EXPSIM` ("We can't change ExpSim from ML") | `FEATURE_EXPSIM`, `FEATURE_LV_ZOOM_AUTO_EXPOSURE` | 550D and EOS M have it; find how the 1100D sets ExpSim (property, or LV app state) |
| `CONFIG_FRAME_SHUTTER_OVERRIDE` | `FEATURE_SHUTTER_FINE_TUNING` | `FRAME_SHUTTER_TIMER` in `consts.h` is marked "not sure"; 600D and EOS M have it |
| `CONFIG_EDMAC_MEMCPY` comment says unknown | - | already enabled further down in `internals.h` (the comment is stale) |
| `CONFIG_MLU` ("no mirror lockup feature") | `FEATURE_MLU`, `FEATURE_MLU_HANDHELD` | Canon has no MLU menu on 1100D; would need driving the mirror via MPU messages, high risk |

`FEATURE_ARROW_SHORTCUTS` is disabled with "No DISP button", yet
`platform/1100D.105/gui.h` defines `BGMT_PRESS_DISP` / `BGMT_UNPRESS_DISP`
(and `BGMT_INFO`).  It may only need a toggle key (`ARROW_MODE_TOGGLE_KEY`
and the press handling in `handle_arrow_keys()`); check the codes with
`SHOW_GUI_EVENTS`.  The 1100D's arrow keys are also Canon's ISO / AF /
drive / WB shortcuts, so the toggle must not break those.


## 3. Not possible / not applicable (hardware)

| feature | why |
|---|---|
| `CONFIG_AUDIO_CONTROLS`: analog / digital gain, AGC, input source, mic power, wind filter, headphone monitoring / volume, `FEATURE_AUDIO_REMOTE_SHOT` | built-in mono mic only, no mic or headphone jack; ML's audio controls drive an audio chip setup the 1100D doesn't have.  `AUDIO_REMOTE_SHOT` (clap to shoot) could be revisited if the level meter works |
| `FEATURE_WAV_RECORDING`, `FEATURE_FPS_WAV_RECORD`, `FEATURE_VOICE_TAGS` | disabled in `features.h` ("almost all audio stuff"); depend on audio |
| `FEATURE_IMAGE_ORIENTATION`, `FEATURE_AUTO_MIRRORING_HACK` | need a flip-out screen (`CONFIG_VARIANGLE_DISPLAY`) |
| `FEATURE_LCD_SENSOR_*` | no LCD proximity sensor |
| `FEATURE_CROP_MODE_HACK` (EOS M, 600D) | patches Canon's movie crop mode, which the 1100D firmware doesn't have |
| touchscreen, `CONFIG_ZOOM_X1`, etc. (EOS M) | EOS M hardware |
| `FEATURE_REC_NOTIFY_BEEP` (550D) | off by default in `all_features.h`, enabled only where tested; 1100D has `CONFIG_BEEP`, so this one could be tried |


## 4. Modules

Modules in the 1100D zip (`modules.included`): adv_int, arkanoid,
autoexpo, bench, deflick, dual_iso, ettr, file_man, img_name, lua,
mlv_play, mlv_snd, pic_view, sd_clock.

EOS M also ships: **mlv_lite, silent, crop_rec, edmac, selftest**.
550D / 600D also ship mlv_lite and silent.

Built against the 1100D's `t3_105.sym`:

| module | links on 1100D? | notes |
|---|---|---|
| `mlv_lite` (raw video) | yes, all imports present | `CONFIG_RAW_LIVEVIEW` + `CONFIG_EDMAC_RAW_SLURP` are set; untested; card write speed (see `sd_clock`) and memory will limit resolution |
| `mlv_rec`, `raw_vid`, `raw_vidx` | yes | |
| `silent` (silent pictures) | yes | also exports `lossless_decompress_raw`, see below |
| `raw_twk`, `bulb_nd`, `selftest`, `edmac` | yes | |
| `crop_rec` | links, but does nothing: `crop_rec.c` only has register tables for 5D3, EOS M, 700D/650D, 100D, 6D.  A 1100D port means finding its sensor / timing registers (adtg_gui). |
| `dot_tune` | no: AFMA functions | 1100D has no AF microadjustment |
| `adtg_gui`, `lv_rec` | don't build on this branch | |

**Problem in the current zip:** `pic_view` and `mlv_play` import
`lossless_decompress_raw`, which only `silent.mo` provides, and the
1100D zip doesn't carry `silent`.  `module.c` links all enabled modules
in one TCC pass, and one undefined symbol fails the whole link
("Linking failed"): enabling `pic_view` or `mlv_play` on the 1100D
would stop *every* module from loading, `lvgl_ui` included.  Fix:
ship `silent` (as 550D / 600D do), or move the decoder to the core.


## 5. Suggested order

1. Memory: 576 kB reservation like 550D / 600D (section 0).  Test boot,
   LV, movie, burst.
2. Ship `silent`; fixes `pic_view` / `mlv_play` linking (section 4).
3. Debug tools that help everything after: `SHOW_GUI_EVENTS`,
   `SHOW_FREE_MEMORY`, `CONFIG_TSKMON`.
4. `ARROW_SHORTCUTS` (DISP key), `STICKY_HALFSHUTTER`, `REC_NOTIFY_BEEP`.
5. `mlv_lite` raw video.
6. Reverse engineering: ExpSim, frame shutter override.
7. `crop_rec` port (largest).
