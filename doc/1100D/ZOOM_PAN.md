# 1100D: panning the x5 window during RAW recording (research, prototype)

Request (2026-12-06): a module that pans the 1:1 (x5) crop during RAW
recording, from point A to point B in x seconds, smoothly or in steps,
with an optional ease-in / ease-out.

Status: offline research done, prototype module `modules/zoompan/`
(LLM-written, builds without warnings, **untested on the camera**).
Nothing here is committed code; the module stays out of `ML_MODULES`.

## Summary

| way to move | step | cost per step | during lossless (`mlv_lite`, crop) |
|---|---|---|---|
| Canon's zoom box (`move_lv_afframe`) | coarse: about 265 px across, about 78 px down (estimate) | Canon redoes its whole x5 sensor setup: 1-2 frames lost, timer B reset | **stops the recording** (Canon writes its raw window back) |
| raw window offset inside the x5 readout | 2 px across, 2 lines down | none expected (one register pair, latched per frame) | needs a `lossless.c` change; free range only 2160 - width, 765 - height |
| `mlv_lite` software panning ("Panning" framing) | 8 px / 2 px per frame | none | not available in lossless (window fixed per clip) |

So "A to B in x seconds" can only be **stepped** with Canon's box, and
each step costs frames.  A smooth pan works only inside the x5 readout
(a short range).  A long smooth pan would combine the two: box steps
with the window shifted the other way to hide each jump.  That needs
the step sizes measured on the camera (below).

## How Canon moves the box (ROM and T3-M44)

`move_lv_afframe(dx, dy)` (src/shoot.c) changes `PROP_LV_AFFRAME`: the
box's top-left corner, in sensor pixels (4272 x 2848 on the 1100D).
It returns at once unless the display is idle (no menu,
`liveview_display_idle`); in AF mode it waits up to 300 ms for Canon's
answer and corrects an AF offset.

**A box move is a full x5 mode change for the sensor.**  T3-M44's
`SENSOR.BIN` (every ADTG / CMOS list Canon sent, by vsync) shows the
same lists, in the same order, when x5 is entered (vsync 793) and at
each box move (842, 885, 929):

- `FF3C5F38`, `FF3C5F48`, `FF3C615C` (802C, 8047, 8079, 8170-8179,
  82B6), `FF3C61B4`, `FF3C6374` (the DFE window 88C4-88D2), `FF3C63EC`,
  `FF3C6410`, `FF3C6420`, then CMOS with the new CMOS[3] / [4]: the TG
  state **LV_TGSTATE_DUMMY_READOUT** (FF3C6CD4 -> FF3C5EF8);
- `FF3C6D20`: **SR_1ST_FRAME**; then the per-frame lists (SR_2ND_FRAME,
  FF3C5BC8) as before.

The TG state machine (FF3C6C18, cases 0-13, names from its log
strings) is driven by the sensor driver's `SDRV_SetDeviceParameter`
(FF274018), one call per sensor frame: call 0 = DUMMY_READOUT, call 1 =
SR_1ST, then SR_2ND.  The call counter (MEM(0x8B28 + 4)) goes back to 0
in only three places:

| writer | what else it does |
|---|---|
| FF273EA8 (no name string; the mode change) | FF3C7594: Canon's **raw window list** (RAM 0xE938: C0F06008, 600C, 6010, **6084, 6088**, 6000 = 1) from the mode's table (RAM 0xE970; x5 = 0x202FA / 0x2FF0756); FF3C7CF0: **timer B** (C0F06014) list |
| FF2742A8 (`SDRV_SleepDevice`) | sensor off |
| FF2742F4 (`SDRV_ShutdownDevice`) | sensor off |

LiveView keeps running through a box move (the vsyncs continue), so the
move goes through FF273EA8.  So at every box move Canon writes:

1. its x5 raw window, C0F06084 / 088 = 0x202FA / 0x2FF0756, applied
   with C0F06000 = 1 (the next frame);
2. its timer B (x5: 0x45B, 30 fps);
3. the whole x5 ADTG / DFE / CMOS setup, with the new CMOS[3] / [4].

The engine shadow before and after T3-M44's moves holds the same window
(Canon's own value both times), so the log cannot show the write
itself; the ROM path is the evidence.  No caller of FF273EA8 was found
(no BL, literal or ADR in ROM1, ROM0 or RAM4 points to it), so this
rests on the counter argument above: camera test Z1 confirms it.

**Frames lost per move.**  Between marks T3-M44 slept 1.5 s, which is
45 frames at 29.97 fps; ML's vsync count rose by 43, 44 and 43 across
the three moves (msleep can only oversleep).  So each move costs 1-2
frames.  Within one counted vsync the log holds DUMMY_READOUT, SR_1ST
and the first SR_2ND lists: the dummy readout frame never reaches
Canon's Evf.  Whether the frame after it is good picture is not known
(Z1 records it).

**Step size.**  CMOS[3] holds the first / last column block (always 5
apart), CMOS[4] the first row block (0-20).  T3-M44's three positions:

| box centre (sensor px) | CMOS[3] first | CMOS[4] |
|---|---|---|
| 927, 783 | 3 | 0 |
| 2136, 1352 | 7 | 10 |
| 3840, 2338 | 14 | 20 |

So one column block is 243-302 box pixels (about 265 on average) and one
row block 57-99 (about 78).  These are box units (the 12 MP picture);
how far the x5 picture really shifts per block is not known yet: Z1
measures it.  The DFE window (88C4-88D2) and the FF3C615C list do not change with
the box (identical at x5 entry and at all three moves), so the sensor alone places
the readout, in blocks.  A box move smaller than a block may still
cost the whole re-setup (Canon resends on any PROP_LV_AFFRAME change);
Z1 tells.

## Recording: `mlv_lite`

- **Uncompressed / non-live paths.**  `mlv_lite` stops when
  `raw_lv_settings_still_valid()` fails, i.e. the raw size changes.  A
  box move keeps 2232 x 765, so recording should go on, with 1-2 frames
  missing per step.  raw.c refreshes its zoom offsets when the box moves
  (`focus_box_get_raw_crop_offset`, src/raw.c); `mlv_lite`'s crop stays
  where it is in the raw frame.
- **Lossless (`LIVE_LOSSLESS`).**  `lossless.c` crops at the sensor
  interface by writing its own raw window (`d4_set_window`, always: the
  recorded picture area is never the full 2232 x 765).  `mlv_lite`
  stops the clip when `lossless_live_window_ok()` sees another window
  ("a LiveView mode change").  A box move writes Canon's window back
  (above), so **the first step ends a lossless clip**.  The module
  checks the window before a run (1100D only) and skips the pan when it
  is not Canon's.
- **Timer B.**  The move writes Canon's 30 fps timer B.  ML's FPS
  override (`fps_task`, every 10 ms while recording on the 1100D,
  `CONFIG_FPS_AGGRESSIVE_UPDATE`) writes its own back: at 25 fps about
  one frame comes at 30 fps timing.  Z1 logs C0F06014 at each vsync.
- The lossless encoder restarts at every vsync (`d4_restart`); what it
  does with the frames lost in the re-setup is not known.

### What lossless would need (not done; `lossless.c` is shared)

In `lossless_live_window_ok()`'s caller, or a new
`lossless_live_window_reapply()`: when the shadow shows exactly
`d4_win_canon` again (Canon's own x5 window, not a mode change), write
`d4_win_ours` and C0F06000 = 1 again instead of stopping.  A real mode
change shows another window (1x: 0x202FC / 0x3C905E8) and still stops.
The frame or two after a step would then carry Canon's full window and
must be dropped by the encoder path (their size differs).  To be
designed with whoever owns `lossless.c`, after Z1 and Z2.

## Smaller steps

1. **Raw window offset inside the x5 readout** (C0F06084 / 088, 2 px /
   2 lines, latched with C0F06000 = 1, tested as a fixed crop in
   T3-M34).  The x5 raw frame is 2232 x 765 (2160 picture columns); with a
   1920 x 720 recording that leaves about 240 px across and about 40
   lines down.
   Moving the window costs nothing in ROM terms (no sensor
   re-setup), but it is untested *while recording*.  In lossless it
   needs a `lossless.c` entry (the window is checked each vsync); in
   uncompressed `mlv_lite` it is the existing software "Panning".
2. **DFE window 88C4-88D2** (the timing generator's first / last line and
   column).  These are hooked in T3-M45 for a taller frame.  Shifting the
   first column or line within the selected sensor blocks would move the
   picture without a re-setup, but every ADTG list resend (each box
   step) overwrites them, and whether the sensor delivers columns
   outside its 5 selected blocks is unknown: it is a T3-M45 kind of
   question, not tried here.
3. **Hybrid smooth pan**: window offset for the motion, a box step when
   the offset reaches the end of its range, with the offset jumping back
   by one block in the same frame.  The step and the window change
   cannot be put in the same frame from ML (Canon's re-setup runs in its
   own time), so 1-2 frames per block are still lost, and with
   horizontal blocks of about 265 px against 240 px of free range it
   only just fits across.  After Z1 and Z2.

## The prototype: `modules/zoompan/`

LLM-written (Claude), about 470 lines, untested.  Movie menu, **Zoom
pan**:

- *Zoom to x5*: `set_lv_zoom(5)`.
- *Set A here* / *Set B here*: store the box centre
  (`get_afframe_pos` in sensor pixels, `get_afframe_sensor_res`).
- *Go to A* / *Go to B*: move the box there once the menu is closed.
- *Duration* (1-120 s), *Steps* (1-64), *Easing*: Linear, Ease in
  (p^2), Ease out (1 - (1 - p)^2), Ease in-out (smoothstep,
  3p^2 - 2p^3); integer maths, p in 1/1024.
- When RAW recording starts (`RECORDING_RAW`) in x5 with Zoom pan on:
  step k (of n) goes to A + (B - A) * k / n when the eased progress
  passes (k - 1/2) / n.  The steps are equal in distance; the easing
  spaces them in time.  One `move_lv_afframe` per step, then a wait (up
  to 500 ms) for Canon's new position.  Ends at B, or when recording
  stops or x5 is left.
- 1100D 1.0.5: if the raw window is not Canon's x5 one (a lossless
  crop), the pan is skipped with a message (it would end the clip).
- Log `ML/LOGS/ZOOMPAN.LOG`, written when recording stops: settings,
  each step (time, vsync, target, Canon's new position, answer time) and
  the vsyncs (time in us, C0F06014 / 6084 / 6088): the first 12 of the
  run, 12 after each step, and any vsync where one of them changed.

Build: `make` in `modules/zoompan` (WSL toolchain), no warnings.  Its
`.dep` (28 symbols) is all in `platform/1100D.105/build/t3_105.sym`, so
it loads on the current core without a core update.

## Camera tests needed

Batched in one card session; RAW video ON, uncompressed first.

- **Z1 (box steps, no recording risk)**: 25 fps movie mode, FPS
  override 25, x5, MF.  Set A at the left edge and B at the right edge
  on the same row, Steps 8, Duration 8 s, Linear; record ~12 s
  **uncompressed** RAW (`mlv_lite`, no lossless).  Then the same with
  A / B on one column (vertical).  The log and MLV tell: frames lost
  per step (vsync times; MLV frame numbers / timestamps), whether the
  frame after a step is picture, timer B after a step (Canon's 0x45B,
  then ML's 25 fps value), the window registers, and the picture shift
  per block (matching the MLV frames across a step).
- **Z2 (lossless, expected to stop)**: the same with lossless and a
  crop.  Expected: "skipped (lossless crop)" and an unbroken clip,
  log line "raw window ... is not Canon's x5".  Confirms the check.
  Only if Z1 shows the window really written at a step is it worth
  forcing the pan in lossless (build switch) to see the clip end.
- **Z3 (easing)**: Steps 16, Duration 8 s, Ease in-out, uncompressed:
  the step times in the log follow the curve (dense in the middle).

After those: the `lossless.c` re-apply change, and the window-offset fine
pan (its own test: the window moved by 2 px per frame during an
uncompressed or lossless clip).
