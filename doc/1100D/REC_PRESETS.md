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

LLM-written (Claude), only active on the 1100D 1.0.5 (`is_camera`).
The first version listed whole modes by size; on 2026-12-13 the user
asked for an aspect ratio and a mode (3x3 / 1x1) setting instead, with
the resolution, crop factor and data rate shown, and a cropped live
view per aspect in 3x3.  After T3-M99: every bit depth and both
compressions, full-width 1x1 aspects, and text-only info rows.

```
1100D recording          1424x950, 25 fps
   Mode           Normal (3x3) | Crop (1x1)
   Aspect ratio   4:3 | 3:2 | 16:9 | 2.39:1 | 2.76:1 | (1x1) Full 3:1 | Wide 3.5:1
   Format         14 / 12 / 10-bit, lossless or uncompressed
   Records        1424x950 10bit lossless      (text)
   Crop factor    1.62x                        (text)
   Data rate      about 21.1 MB/s              (text)
   Settings       applied
```

A choice applies by itself (the x5 zoom once the menu is closed);
"Settings" reads "press SET to apply" after a change in the RAW video or
Crop mode menus.  Saved as `rec1100.sensor`, `rec1100.ratio`,
`rec1100.depth`.

| aspect | 3x3 | crop | 1x1 | crop |
|---|---|---|---|---|
| 4:3 | 1264x948 | 1.75x | 960x716 | 6.95x |
| 3:2 | 1424x950 | 1.62x | 1072x716 | 6.45x |
| 16:9 | 1424x800 | 1.70x | 1280x716 | 5.67x |
| 2.39:1 | 1424x596 | 1.79x | 1712x716 | 4.48x |
| 2.76:1 | 1424x516 | 1.83x | 1976x716 | 3.96x |
| Full 3:1 | | | 2160x716 | 3.65x |
| Wide 3.5:1 | | | 2536x716 | 3.15x |

Crop factor: diagonal of a 36x24 mm frame over the diagonal of the
sensor area recorded (pixel pitch 22.2 mm / 4272).  Data rate:
uncompressed exactly; lossless "about", at 9 / 7 / 5 bits per pixel for
14 / 12 / 10-bit.

What each choice sets:

| | Normal (3x3) | Crop (1x1) |
|---|---|---|
| RAW video > Data format | the chosen one | the chosen one |
| RAW video > Resolution | "1600" (clamped to the window) | the width: preset + `raw.res_x_fine` |
| RAW video > Aspect ratio | 1:1 (taller than every window) | 1:1 (all 716 lines) |
| RAW video > Preview | Real-time (Canon's live view) | Framing |
| Movie > Crop mode | OFF | x5 at movie FPS, Exact frame rate ON |
| Crop mode > Live picture aspect | the aspect | OFF |
| Movie > FPS override | OFF | OFF |

- **3x3**: crop_rec cuts Canon's raw window ("Live picture aspect",
  doc/1100D/LIVEVIEW_PREVIEW.md), so Canon's live view shows exactly the
  recorded picture, lossless and uncompressed.
- **1x1**: Canon's x5 readout, columns cut by mlv_lite.
- **29.97 fps** (NTSC): 3x3 is not cut in the raw window, so no live
  view while recording: the 3:2 and 4:3 cut windows show a wrapped
  picture there and recording a 16:9 one crashed once (T3-M102, cause
  not known), so crop_rec refuses them.  mlv_lite cuts Canon's whole
  window instead, with its framing preview, grey and moving (3:2
  clean, T3-M103).  Some recordings stop at once: no picture reaches
  the encoder; switch off, battery out if need be (T3-M102, M103;
  cause not known).
  There is no 2.76:1 among mlv_lite's ratios: it records 2.67:1.
  Uncompressed 3x3 4:3 and 3:2 record lossless (over 45 MB/s;
  1424x948 uncompressed ended in Canon's Evf assert, M09-1316); uncompressed 3x3 16:9 records 1280x720 of Canon's own
  window.  Wide records Full.  When the video system changes, also
  across a restart, the module applies the choice again.
- **Wide 3.5:1**: x5 wide crop mode, lossless only, black screen while
  recording, exposures of 1/250 or longer (M10-1536).
- **Narrow 1x1**: under 1712 columns (16:9 and squarer) mlv_lite shows
  its framing preview while recording instead of Canon's x5 view (frozen
  at 960 and 1280, T3-M99, T3-M100).  "Keep framing preview" (saved as
  `rec1100.framing`) does so at any width.

How it sets the other modules: the calls Lua's `menu.set` / `menu.get`
use (`menu_set_value_from_script`, `menu_set_str_value_from_script`,
`menu_get_value_from_script`, exported by the core), and
`set_config_var` for `raw.res_x_fine`, which has no menu entry.  The
setters take `menu_sem` (FPS override has a select function and is
cycled), so they run in the module's own task, after the menu closes.

"11...8-bit lossless" is always 10-bit on the 1100D (`live_bpp`: the
encoder drops the low bits itself), hence "10bit lossless".

## Results behind the sizes

| size, format | 25 fps | 29.97 fps |
|---|---|---|
| 2160x716 lossless (x5) | continuous (T3-M69, M09-1448) | continuous (T3-M69, T3-M70) |
| 1424x950 lossless, live view (full window) | continuous, live view good (T3-M97, M13-1430/1431) | not run |
| 1424x948 uncompressed | 147 frames, 5.9 s (M09-1446) | Canon's Evf assert twice (M09-1316, M09-1452) |
| 1424x800 uncompressed (mlv_lite's crop) | 341 frames, no gaps, 35.6 MB/s (M09-1514) | not run (42.7 MB/s) |
| 1280x720 uncompressed | 150 frames (M09-1445) | 374 and 85 frames (M09-1450, 1451) |
| 2536x716 lossless (x5 wide) | 364 frames at 38 MB/s; buffer full after 183 at 43 MB/s (M10-1353, 1354) | picture broken at 1/250 (M10-1536, T3-M81) |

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
  module sets and reads it as a config variable.
