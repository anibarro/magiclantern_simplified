# 1100D: tested recording setups in one menu (`rec1100`, prototype)

Problem (user, 2026-12-09): too many option combinations, many of them
not working (white lossless clips, x5 wide failing, crashes), and no way
to tell a tested setup from an untested one.

Constraints from the user:

- Uncompressed RAW stays: it is the only mode with an accurate
  real-time preview, and probably the most usable one in practice.
- mlv_lite's and crop_rec's menus stay as they are (ML: one codebase,
  modules for every camera).  An extra 1100D module holds the setups
  that work, in plain words, and sets the other modules' options.
- In an x5 setup LiveView goes to x5 by itself; x10 is allowed for
  focusing, and recording always starts in x5.

## The module: `modules/rec1100/`

LLM-written (Claude), builds without warnings, every import in
`platform/1100D.105/build/t3_105.sym`; **not tested on the camera**.
Only active on the 1100D 1.0.5 (`is_camera`); elsewhere it adds nothing.

Movie menu, **1100D recording**: shows the active setup, or "custom"
with a warning when the settings were changed by hand.  Submenu:

- **Frame rate**: Canon's, read only.
- **Setup**: one of the setups below, with its result at that rate.
- **Apply**: sets them (when the menu closes), then the zoom.

How it sets the other modules: the calls Lua's `menu.set` / `menu.get`
use (`menu_set_value_from_script`, `menu_set_str_value_from_script`,
`menu_get_value_from_script`, exported by the core).  The setters take
`menu_sem` (FPS override has a select function and is cycled), so they
run in the module's own task, never in a menu callback.  The status
line reads indexes only (no `menu_sem`).

| entry set | how |
|---|---|
| Movie > RAW video | 1 |
| RAW video > Data format, Aspect ratio, Preview | index |
| RAW video > Resolution | by name ("1280", "1600", "2240"); mlv_lite clamps to the frame (1424 in 1x, 2160 in x5) |
| Movie > FPS override | "OFF" (crop_rec's x5 modes set the timers themselves; "Timers changed by something else") |
| Movie > Crop mode | index (1100D list: OFF, x5 at movie FPS, x5 wide) |
| Crop mode > Exact frame rate | 1 in x5 setups |
| Crop mode > Wide frame size | "Encoder" (1, as in T3-M69) in the wide setup |

## The setups

Named by the size they record, so no two share a name.  Each has a
result per frame rate; the menu shows the one for Canon's current rate
(`video_mode_fps`: Setup > Video system, PAL 25 / NTSC 29.97).  The
module reads the rate, it does not change it.

| setup | sets | 25 fps (PAL) | 29.97 fps (NTSC) |
|---|---|---|---|
| 1280x720 uncompressed | 10-bit, 1280, 16:9, Preview Real-time, Crop OFF | untested; 28.8 MB/s, card about 36 | untested; 34.5 MB/s; 8 s recorded (M09-1317) |
| 1424x948 uncompressed | 10-bit, 1600 (1424), 3:2, Real-time, Crop OFF | untested; 42 MB/s: seconds | short clips: 37 frames (M09-1316), 50 MB/s |
| 1424x950 lossless | 11...8-bit lossless, 1600, 3:2, Framing, Crop OFF | untested | tested OK (M09-1313..1315); Canon's view pink |
| 2160x716 lossless x5 | lossless, 2240 (2160), 16:9, Framing, Crop "x5 at movie FPS", Exact ON | tested OK (T3-M69) | tested OK (T3-M69, T3-M70) |
| 3056x716 lossless x5 (2536x716 at 29.97) | lossless, 3072, 16:9, Framing, Crop "x5 wide", Exact ON, Wide frame size "Encoder" | tested OK (T3-M69, M09-1227, black screen) | FAILS: every start, raw black check (2026-12-09) |

**Apply** refuses a setup marked FAILS at the current rate and says to
switch Video system.  x5 wide set by hand in crop_rec at 29.97 fps is
flagged on the status line too; crop_rec's own menu is unchanged.

Menu (Movie > **1100D recording**): the value is the active setup (or
"custom"), the right side Canon's frame rate.  Submenu: **Frame rate**
(read only, with Canon's movie size; a warning outside 1280x720 or in
Canon's movie crop, where nothing was tested), **Setup** (name, result
at this rate on the right, note below), **Apply**.

## x5 zoom handling

- **Into x5 by itself**: while crop_rec has an x5 mode, RAW video is on,
  the camera is idle in LiveView (no menu, not recording), half a second
  in 1x brings it to x5.  crop_rec applies its mode on that zoom change
  (`PROP_LV_DISPSIZE` -> `update_patch`), so no LiveView restart is
  needed.  Applying an x5 setup while in x5 goes through 1x once for the
  same reason.
- **x10 for focusing**: Canon's zoom key cycles 1x -> x5 -> x10 -> 1x.
  In an x5 setup the key in x10 is taken by the module and goes to x5.
- **Recording starts in x5**: mlv_lite treats x10 at the start as
  focusing and goes to **1x** (`mlv_lite.c`, "todo: detect x5 preset in
  crop_rec?"), which would leave the 1:1 crop.  The module registers
  `MLV_REC_EVENT_PREPARING` (weak import, as mlv_snd does): mlv_lite
  calls it before allocating buffers or touching LiveView, and before
  it marks the recording started (`set_lv_zoom` refuses while
  `RECORDING`).  In an x5 setup it goes to x5, waits until the zoom is
  5 (3 s at most) and 1 s more for crop_rec's x5 setup and raw.c's
  geometry; mlv_lite then sees x5 and does not touch the zoom.

## Known problems it only warns about

- **Uncompressed and lossless in one power-on**: on 2026-12-09 an
  uncompressed clip right after lossless ones ended in Canon's Evf
  assert (CRASH00.LOG, EvfState.c:1190), and after the restart, with an
  uncompressed clip first, every lossless clip (M09-1318..1323) was
  white.  One session, cause not known: when the format family changes
  within a power-on, the module shows "restart the camera if clips are
  white".  It does not block.
- **White lossless clips**: the encoder is busy at every frame, every
  other frame is recorded, and every pixel decodes to about half of full
  scale (the lossless predictor's start value: no input).  Seen after a
  restart that followed an abnormal stop (T3-M59, 2026-12-09).  Open.
- mlv_lite's fine width step (`raw.res_x_fine`) has no menu entry; the
  module cannot reset or see it.
- crop_rec unpatches its hooks on the next zoom or LiveView change; a
  1x setup applied while already in 1x leaves them installed until
  then (they only change Canon's x5 values).

## Camera tests needed

One session, logs read by Claude from the card:

1. **Apply each setup** in 1x, menu closed after each: the status line
   shows its name; the x5 one goes to x5 by itself.
2. **Zoom in the x5 setup**: key x5 -> x10 -> (key) back to x5, not
   1x; Canon's x5 picture and crop_rec's "x5 on" line in CROP_REC.LOG.
3. **Record from x10** in the x5 setup: the clip is 2160x716, x5
   (MLVLIVE.LOG "x5 view: 1").
4. **Record each setup marked untested** 20 s at its rate, restarting
   the camera between uncompressed and lossless: frames and continuity.
5. **Frame rate line**: switch Video system PAL / NTSC; the menu's rate
   and each setup's result follow; Apply refuses the wide setup at
   29.97.
6. **Hand change**: Data format changed after applying: status
   "custom".
