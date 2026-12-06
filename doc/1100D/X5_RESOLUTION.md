# 1100D: a taller x5 (1:1) frame, crop_rec style (T18, research)

Question (2026-12-06): can the 1100D get more resolution in x5, as
crop_rec does on the EOS M (bilalfakhouri/magiclantern_hg_02,
crop_rec_4k_mlv_snd)?

## How crop_rec does it

crop_rec (`modules/crop_rec/crop_rec.c`) changes the sensor's readout,
not the image path:

- **CMOS registers** (hook on Canon's CMOS writer): which lines and
  columns the sensor reads, and line skipping / binning.
- **ADTG registers** (hook on Canon's ADTG writer): the readout timing,
  e.g. 8172 / 8178 / 8179 (lines) and the shutter blanking.
- **Engio registers** (hook on Canon's register writer): the FPS timers
  C0F06008 / C0F06014 (line period, lines per frame), the HEAD timers
  C0F0713C / C0F07150 and the raw window C0F06800 / C0F06804 (DIGIC 5).
- Then ML's raw buffer size follows, and Canon's preview is fixed up
  separately (the bilalfakhouri commits).

The frame can only grow where the sensor has unused time: more lines
need line periods that the frame does not already use.

## The 1100D's time budget in x5 (ROM and RAM dump)

Canon's sensor timing table (`SENSOR_TIMING_TABLE`, MEM(0xCE98), in
`src/fps-engio.c`; values from `RAM4.BIN`):

| mode | lines per frame (timer B) | lines read |
|---|---|---|
| 1x (fps mode 1, as ML reads it) | 1112 | 968 |
| x5 | 1116 | 766 |

So x5 reads 766 of its 1116 line periods: 31% of the frame is idle.
At 25 fps (ML's FPS override raises timer B to about 1339 for the same
line period) more than 40% is idle.  Keeping the 1x mode's 144 blank
lines, the sensor's time allows about **970 lines at 30 fps and about
1190 at 25 fps**, at x5's full width.

Width does not grow: x5's line period is at ML's minimum for zoom
(`FPS_TIMER_A_MIN` 940), so 2232 columns (2160 picture) is what one line
period holds.  A wider frame needs a longer line period and so fewer
lines.

The pipeline already handles taller frames: the movie-mode sensor lists
read up to 1182 lines (below).

## The 1100D's registers (ROM)

- **ADTG writer** `FF2DBB28(cs, list)`: list of `reg << 16 | value`
  words, ended by 0xFFFFFFFF and an "Excel tab" word (Canon's debug log
  "[REG] @@@ Start ADTG[CS:%lx]").  Same shape as on the EOS M, so the
  same kind of hook works.
- **CMOS writer** `FF2DBD1C(list)`: halfwords `reg << 12 | value`, ended
  by 0xFFFF ("[REG] ### Start CMOS").  CMOS registers 0-6; the gain
  table (FFA91CF2, stride 0x1C) only changes CMOS[0].  The register that
  sets x5's first line (the zoom box position) is not identified yet.
- **TG register lists** in ROM FFA90450-FFA91F90, copied to RAM at boot
  (RAM = ROM - 0xFF34C900; `pTg` at 0x57E0, LiveView state at 0xE160).
  The LiveView lists (tab 0x0502) differ between 1x and x5 only in the
  window of chip-select 0x88's registers:

| register | 1x (FFA91644) | x5 (FFA916B0) | movie (FFA9171C / 17A0 / 183C) |
|---|---|---|---|
| 88C4 / 88CC (first line) | 0x18 / 0x16 | 0x18 / 0x16 | 0x1F / 0x1D |
| 88C6 / 88CE (last line) | 0x3C9 (969) | **0x2FD (765)** | 0x49E (1182) / 0x452 / 0x234 |
| 88C8 / 88D0 (first column) | 0x95 | 0x95 | 0xC7 |
| 88CA / 88D2 (last column) | 0x35B | 0x4C9 | 0x425 / 0x5AE / 0x243 |

  x5's last line, 765, is exactly x5's raw height (766 lines), and 1x's
  969 is the last line of Canon's 1x raw window (C0F06088 = 0x3C905E8).
  The column pairs, x 2, give 1420 and 2152, close to the picture widths
  (1424, 2160).  So 0x88C4-0x88D2 are the timing generator's line and
  column window, the 1100D's counterpart of the registers crop_rec
  changes.
- ADTG 8172 / 8173 / 8178 / 8179 and 82B6: written by FF3C5EF8,
  LiveView's sensor setup (state DUMMY_READOUT), into the list at
  TG + 0x574 (`dwSrFstAdtg`), NRZI-encoded (FF2DE2C8:
  `(v & 0x80000000) | ((v ^ (v << 1)) >> 1)`):
  - 8172 / 8178: power save ON (the line after which the sensor rests),
    8173 / 8179: power save OFF;
  - 82B6: the last line read, NRZI(765) = 0x383 in x5, NRZI(969) =
    0x22D in 1x.
  The same function picks the DFE list (DFE + 0xF0 for 1x, DFE + 0x15C,
  "dwArkDfeMode2Magnify", for x5) and sets CMOS[3] = 0x3400 | f8 |
  f0C << 5 and CMOS[4] = 0x4800 | f10 from the zoom box's sensor
  parameters (+8, +0xC, +0x10).  So CMOS[3] / [4] carry the zoom
  position; which field is the first line is not known yet.
- Power save timing, FF3C7428 (`PowerSaveTiming`): x5 ON 768 and line
  period (timer A) 956; 1x ON 970 and 960 (1000 in one branch).  OFF =
  lines per frame - 48000 / line period - 1.  So x5's timers are A 956,
  B 1116: 32 MHz / (956 x 1116) = 29.99 fps; 1x A 960, B 1112 (T3-M18).
- Raw window C0F06084 / C0F06088 + C0F06000 = 1: known and in use
  (T3-M34).
- FPS timer B (C0F06014): ML's FPS override already sets it.

## What a taller x5 would take

1. Hook the ADTG writer, and in the x5 list set 88C6 / 88CE to the new
   last line (e.g. 0x2FD + 400).
2. Timer B to the frame rate (25 fps: about 1339).
3. Raw window C0F06088 to the new last line.
4. Raw buffer: `raw.c`'s x5 height and the raw copy EDMAC size;
   `mlv_lite` crop sizes.
5. Canon's x5 path (PREPRO 2232x766, C0F08518 and the other sizes) stays
   at 766 lines.  Canon's display may then show engine errors and
   freeze, as with T3-M34's crop.  In x5 `mlv_lite` already shows its
   own picture, so that is acceptable.

Unknown, and only the camera can tell: whether the sensor really reads
the extra lines when only the timing generator's window is longer, or
whether a CMOS register limits it too (on the EOS M both are changed).
The first test would be a diagnostic only: extend 88C6 / 88CE, timer B
and the raw window in x5 for a few frames, and log the raw copy's
height and the rows' content (picture or black).

## The limit is the card, not the sensor

10-bit lossless in x5 takes 0.64 B/pixel on a clean scene (T3-M40:
2160x694, 0.96 MB/frame) and about 0.95 B/pixel at ISO 1600 (T3-M43:
2160x718, 35 MB/s at 25 fps).  The card writes 32.5-36 MB/s, so 25 fps
continuous allows about:

| scene | MB/frame | pixels per frame | e.g. |
|---|---|---|---|
| clean, low ISO | 1.4 | about 2.2 M | 1920x1080, 2160x1000 |
| noisy, ISO 1600 | 1.4 | about 1.4 M | 2160x650, 1600x880 |

So a taller x5 is mostly a choice of **shape**: today's 2160x718 (3:1)
could become 1920x1080 (16:9) or 2160x900 (2.4:1) at about the same
data rate on clean scenes.  Frames larger than that would record only
for a few seconds (the 48 MB buffer fills at the excess rate).

## Camera data (T3-M44)

Canon's lists, logged in 1x and x5 (`tests/T3-M44.md`), confirm every
value above: x5 = raw window 2232 x 765 (rows 2-767), last line 765,
power save ON 768 / OFF 1065, timers A 956 / B 1116 (x5 runs at 30 fps
also in 25 fps movie mode).  The zoom box position is CMOS[3] (first
and last column block, 5 apart) and CMOS[4] (first row block, 0-20);
no CMOS register holds the height, so the timing generator's values
are the ones to change.

## Camera data (T3-M45)

The timing generator, the raw copy and Canon's pipeline take a taller
x5 frame: 957 lines at 30 fps and 1149 lines at 25 fps (timer B 1339)
ran without trouble.  But the extra rows are clipped white in every
column, optical black included: the sensor itself still stops after
x5's usual rows.  Its row count is set elsewhere: the sensor mode
Canon sends on entering x5 (ADTG 8000 = 5, 8300 = 1; 1x: 6 / 2) or a
CMOS bit that the still-capture list (FFA90D98) clears (CMOS[2] bit 2,
CMOS[3] bit 10, CMOS[4] bits 6 / 11, CMOS[5] 0x80A).
(`tests/T3-M45.md`)

## The sensor modes (ROM, LvTgDriver, FF3C6C80 state switch)

The TG struct (RAM 0x744660, from ROM FFA90F60) holds one ADTG list per
sensor mode; the driver's states send them:

| state (Canon's log name) | lists sent | sensor mode |
|---|---|---|
| LV_TGSTATE_RESET_ACCUMULATE | CMOS, TG + 0x17C | 8000 = 3 |
| LV_TGSTATE_DUMMY_READOUT (FF3C5EF8, LiveView) | TG + 0x19C / + 0x1BC (x5), + 0x528 (1x) | 8000 = 5, 8300 = 1 (x5); 8000 = 6, 8300 = 2 (1x) |
| LV_TGSTATE_SR_1ST_FRAME | TG + 0x54C | |
| LV_TGSTATE_SR_FINAL_FRAME | TG + 0x1DC, + 0x1FC, + 0x21C | 8000 = 0, 8300 = 0 (still readout) |
| (init, FF3C6A80) | TG + 0x118: 8300 = 0 and the 83xx block | |

So 8000 is the sensor's readout mode: 0 = full still readout, 5 = x5
window, 6 = 1x (line skipping), 3 = reset.  T3-M45 says mode 5 reads a
fixed number of rows from CMOS[4]'s position, whatever the timing
generator asks for.

## Result: x5 stays at 766 rows (T3-M46)

The sensor's x5 mode (ADTG 8000 = 5) reads exactly 766 rows from the
zoom box's row position; more line periods only add rows without
pixels (white, or black with CMOS[4] bit 11 cleared).  The still
readout mode gives no data in LiveView; CMOS[5] changes nothing.  So
the timing generator alone (crop_rec's method) does not make x5 taller.
The last candidates Canon's ROM has: ADTG 802C / 8047 / 8079, which
x5's and 1x's setups set differently (x5 0 / 0x550 / 0x101, 1x 0x110 /
0x440 / 0; TG lists + 0x550 and + 0x578).  If none of them moves the
last row, the 766 rows are fixed inside the sensor.

What is left for more resolution in x5:
- **Width**: CMOS[3]'s last column block is always first + 5 in
  Canon's lists; a longer line period (timer A) with a later last block
  and a wider DFE column window (88C8-88D2) could give wider lines, at
  the cost of frame rate (A x B x fps = 32 MHz: at 25 fps and 900 line
  periods, A can be about 1420, 1.5 x today's).  Untested; 2880 x 766
  is about 2.2 Mpx, at the card's limit (see above), and a very wide
  shape (3.8:1).
- **Shape inside 2160 x 716**, as today.
- **1x** (1424 x 950, whole view) for a taller frame.

## Result: a wider x5 at 25 fps (T3-M47)

- **Height stays 766 rows.**  The last candidates, ADTG 802C / 8047 /
  8079, run x5's readout (1x's values give no image); none sets the row
  count.  Every value Canon sets differently for x5 has been tried.
- **Width grows with the line period.**  At 25 fps, timer A 1400 and B
  914 (766 rows + 148 blank), with DFE 88CA / 88D2 and the raw window
  896 columns further, x5 is **3128 x 765** (picture about 3056 x 716)
  with real picture in every column.  Nothing else changes: CMOS[3]
  stays Canon's (changing it spoils the black level), power save OFF
  follows Canon's formula.
- **x5 at 25 fps** with Canon's width (timer B 1339) is clean.

How wide: x5 reads 2232 columns in 956 clocks; at that rate A 1400
holds about 3270, the most at 25 fps with 148 blank lines.  The sensor
is 4272 wide, so a box at the right side runs out of sensor first.
Data: 3056 x 716 = 2.2 Mpx per frame, at the card's limit for 25 fps
continuous on clean scenes (above).

## Next: a wide x5 recording mode (T3-M48, sheet)

The prototype is in `crop_rec` (Movie, Crop mode, 1100D only): "x5 at
movie FPS" and "x5 wide", with the frame rate from Canon's movie mode,
like the 5D3's centred x5 preset.  mlv_lite's resolution menu picks
the recorded part.  Widths after `raw.c`'s skip: 3176 at 24 fps, 3056
at 25, 2536 at 30, all 716 rows.

Found offline on the way:

- **Centring.**  Canon's lists are the same at every box position
  except CMOS[3] (column blocks) and CMOS[4] (row block; about 104
  rows a block, block 10 = row 1040, as measured in T3-M47's frames).
  The wide read starts at CMOS[3]'s first block and extends right; at
  the centre box T3-M47's 3128 columns reach about sensor column 4460
  of 4488.  Moving both CMOS[3] fields left centres it.  The block
  width is not known (130 to 300 columns from the logs); T3-M48
  measures it.
- **Raw buffer.**  `consts.h` let ML copy frames up to 8 MB into
  Canon's LiveView raw buffer, a guess.  RAM dumps show Canon's two
  buffers 2.6 MB apart, with LiveView image data after them.  The
  limit is now the largest frame copied there so far (x5, 3.0 MB, not
  verified either); wider frames get a 4.7 MB buffer of their own.

Open for T3-M48: the block width, the columns a line period reads
(3384 at A 1400?), shorter blanking, the 24 / 30 fps timings, the box
at the right edge, Canon's display, the encoder at about 3K, and
crop_rec's mode in a recording.

## Result: the wide mode is set up, not yet recorded (T3-M48)

crop_rec's "x5 wide" set the sensor as intended (3128 x 765 at
25 fps, the read moved two blocks left), but no clip was recorded in
it (the recording ran at 1x, cause not found yet), Canon's display
shows pink stripes in it, and lltest's frames were not saved (a raw
buffer check, fixed).  The frame rates were up to 780 ppm off.

## Next: exact frame rates and the retakes (T3-M49, sheet)

The frame rates are now exact on average: crop_rec writes timer B at
every frame, B or B + 1, from an integer accumulator, so the frame
periods add up to exactly 1 / 23.976, 1 / 25 or 1 / 29.97 s (no single
timer pair does at these widths).  MLV headers get the nominal rate.
crop_rec's log records every change (zoom, menu, recording, window,
timers) with its time, and Canon's own 1x timers per movie mode.
lltest repeats T3-M48's frames.
