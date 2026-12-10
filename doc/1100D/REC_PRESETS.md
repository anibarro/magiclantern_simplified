# 1100D: the working recording modes in one menu (`rec1100`, prototype)

Problem (user, 2026-12-09): too many option combinations, many of them
not working (white lossless clips, x5 wide failing, crashes), and no way
to tell a working one from the rest.

What the user asked for:

- Uncompressed RAW stays: it is the only mode with an accurate
  real-time preview, and probably the most usable one in practice.
- mlv_lite's and crop_rec's menus stay as they are (ML: one codebase,
  modules for every camera).  An extra 1100D module holds the modes
  that work, in plain words, and sets the other modules' options.
- In an x5 mode LiveView goes to x5 by itself; x10 is allowed for
  focusing, and recording always starts in x5.
- Select and record, nothing else: no warnings, no restart messages.
  One **Mode** list, named by size and format, applied by itself; an
  **Apply** entry only to set it again after a hand change; Canon's
  frame rate shown read-only.

## The module: `modules/rec1100/`

LLM-written (Claude), builds without warnings, every import in
`platform/1100D.105/build/t3_105.sym`.  First version run in T3-M71;
this menu not run yet.  Only active on the 1100D 1.0.5 (`is_camera`).

Movie menu:

```
1100D recording              25 fps
   Mode     2160x716 / 10bit lossless
   Apply
```

- The **1100D recording** line shows Canon's frame rate (Setup >
  Video system: PAL 25 fps, NTSC 29.97 fps).  It only opens the
  submenu; the rate is changed in Canon's menu.
- **Mode** lists only the modes that work at that rate.  A change is
  applied when the menu closes (changed several times: applied once).
- **Apply** sets the chosen mode again; it reads "settings changed"
  when RAW video or Crop mode no longer match it.
- If Canon's rate changes to one where the active mode does not work,
  the module switches to that mode's fallback by itself (1424x948 or
  1424x800 uncompressed -> 1280x720 uncompressed).

How it sets the other modules: the calls Lua's `menu.set` / `menu.get`
use (`menu_set_value_from_script`, `menu_set_str_value_from_script`,
`menu_get_value_from_script`, exported by the core).  The setters take
`menu_sem` (FPS override has a select function and is cycled), so they
run in the module's own task, after the menu closes.

| entry set | how |
|---|---|
| Movie > RAW video | 1 |
| RAW video > Data format, Aspect ratio, Preview | index |
| RAW video > Resolution | by name ("1280", "1600", "2240"); mlv_lite clamps to the frame (1424 in 1x, 2160 in x5) |
| Movie > FPS override | "OFF" |
| Movie > Crop mode | index (1100D list: OFF, x5 at movie FPS, x5 wide) |
| Crop mode > Exact frame rate | 1 in the x5 mode |

"11...8-bit lossless" is always 10-bit on the 1100D (`live_bpp`: the
encoder drops the low bits itself), hence "10bit lossless".

## The modes

| mode | sets | 25 fps | 29.97 fps |
|---|---|---|---|
| 2160x716 / 10bit lossless | lossless, 2240, 16:9, Framing, Crop "x5 at movie FPS", Exact ON | listed: continuous (T3-M69, M09-1448) | listed: continuous (T3-M69, T3-M70) |
| 1424x950 / 10bit lossless | lossless, 1600, 3:2, Framing, Crop OFF | listed: good (M09-1447) | listed: good (M09-1313..1315) |
| 1424x948 / 10bit | 10-bit, 1600, 3:2, Real-time, Crop OFF | listed: 147 frames, 5.9 s (M09-1446) | **not listed**: Canon's Evf assert twice (M09-1316, M09-1452) |
| 1424x800 / 10bit | 10-bit, 1600 (1424), 16:9, Real-time, Crop OFF | listed: 341 frames, no gaps, 35.6 MB/s (M09-1514, user: "works well") | **not listed**: 42.7 MB/s, not tried |
| 1280x720 / 10bit | 10-bit, 1280, 16:9, Real-time, Crop OFF | listed: 150 frames (M09-1445) | listed: 374 and 85 frames (M09-1450, 1451) |
| 2536x716 / 10bit lossless | lossless, 2560, 16:9, Framing, Crop "x5 wide" | listed: 364 frames at 38 MB/s; buffer full after 183 at 43 MB/s (M10-1353, 1354) | listed, **not tested** as a mode; short shutters failed before, see below |

x5 wide was first 3056x716 at 25 fps and not listed: in T3-M71 it
recorded 327 frames of garbage (most values below the black level, rows
uneven).  Since T3-M74 it is 2536x716 at 25 fps too.  Its thin horizontal
lines are gone (T3-M79).  At 29.97 the timing has not changed since every
start at 3.5 ms failed on raw.c's black check (2026-12-09; 11 ms was good,
T3-M57..59): listed, but still to be tested there.

## x5 zoom handling

- **Into x5 by itself**: while crop_rec has an x5 mode, RAW video is on,
  the camera is idle in LiveView (no menu, not recording), half a second
  in 1x brings it to x5.  crop_rec applies its mode on that zoom change
  (`PROP_LV_DISPSIZE` -> `update_patch`), so no LiveView restart is
  needed.  Applying an x5 mode while in x5 goes through 1x once for the
  same reason.
- **x10 for focusing**: in an x5 mode the zoom key in x10 is taken by
  the module and goes to x5 (Canon would go to 1x).
- **Recording starts in x5**: mlv_lite treats x10 at the start as
  focusing and goes to **1x** (`mlv_lite.c`, "todo: detect x5 preset in
  crop_rec?").  The module registers `MLV_REC_EVENT_PREPARING` (weak
  import, as mlv_snd does): mlv_lite calls it before allocating buffers
  or touching LiveView, and before it marks the recording started
  (`set_lv_zoom` refuses while `RECORDING`).  In an x5 mode it goes to
  x5, waits until the zoom is 5 (3 s at most) and 1 s more; mlv_lite
  then sees x5 and does not touch the zoom.

After T3-M71 (T3-M71b, 15:08-15:13, `1100D_extras\T3-M71b\card`):
1424x950 and 2160x716 lossless at 29.97 good again with no crash before
them (M09-1510, 1511), as were 14-bit and 12-bit lossless 1424x950 at
25 set by hand (M09-1512, 1513).

## Open problems (not shown to the user)

- **Broken lossless after the Evf assert**: after 1424x948
  uncompressed at 29.97 crashed Canon's Evf (EvfState.c:1190), every
  later lossless clip had the encoder busy at every frame, every other
  frame recorded, and pixels at or above half of full scale (M09-1318..
  1323, M09-1453..1455).  At 25 fps, uncompressed then lossless without
  a crash was fine (M09-1445..1447).  So the crash is the cause, not
  mixing formats; listing 1424x948 at 25 fps only avoids it.
- **x5 wide fails with a short shutter, not by frame rate.**  crop_rec's
  log gives the exposure in lines (Canon's -> rescaled for the longer
  line).  Good: T3-M69 25 fps "669 -> 457" (20 ms, 1/50 s); T3-M57..59
  29.97 "369 -> 302" (11 ms).  Bad: T3-M71 25 fps "119 -> 81" and the
  29.97 failures "119 -> 97" (both 3.5 ms, about 1/280 s).  The
  2160-wide x5 mode (timer A 956) is fine at 119 lines (M09-1448), so
  only the wide timing (timer A 1400 / 1168) is hit.  The fault is in
  the sensor readout, not the recording: raw.c's own copy fails its
  black check (29.97) or reads black 54 instead of 127 (25 fps), and
  M09-1449 is the same fixed pattern in every frame (rows 0-180 near
  black, 190-640 at 10-15, below black, the rest 265), no picture.
  Which readout setting goes wrong at short exposures is not known;
  the shutter threshold lies between 3.5 and 11 ms.
- mlv_lite's fine width step (`raw.res_x_fine`) has no menu entry; the
  module cannot reset or see it.
