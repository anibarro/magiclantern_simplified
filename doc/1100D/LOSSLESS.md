# Lossless RAW video on the 1100D (investigation, 2026-12-05)

## Short answer

Probably yes.  The 1100D ROM has the same hardware path ML uses for
lossless RAW video on DIGIC 5 (`modules/silent/lossless.c`, used by
`mlv_lite` for the "14-bit lossless" / "12-bit lossless" formats):
Canon's `TwoInTwoOutJpegPath`, which compresses the CR2 raw data with
the JPCORE lossless JPEG encoder.  Its argument struct has the same
layout as the one `lossless.c` fills.  So this is a port: about seven
function addresses, a resource list and one or two slice registers.
It is not new reverse engineering.  No camera test yet.

Why it matters: 1280x720 14-bit at 25 fps is 40 MB/s, and the card
sustains ~36 MB/s with 8 MB chunks (T3-M14).  Canon's CR2 compression
typically halves raw data, so lossless would make 1280x720 (and
probably larger crops) continuous.  The encoder is fast enough: the
camera compresses 3 full 12 MP raws per second in burst (~64 MB/s of
14-bit input); 25 LiveView frames are 40 MB/s.

## What is in the ROM (1.0.5)

Strings: "ProcessTwoInTwoOutJpegPath(R) Start(%d)",
"sdsMem1ToRawCompression", "[JPCORE] SetEncodeLosslessType %d",
"[TTJ] RegisterTwoInTwoOutJpegPathCompleteCBR", "JpCoreCompleteCBR".
This is the "TTJ" variant, as on the 700D / 650D / EOS M / 100D (the
5D3 / 6D / 70D call it TwoInTwoOutLosslessPath).

| `lossless.c` name | 700D 1.1.5 | 1100D 1.0.5 | notes |
|---|---|---|---|
| TTL_SetArgs | FF35F510 | FF208120 | fills the args by PictureSize (0 = RAW; "Unknown PictureSize(Mem1ToRaw)") |
| TTL_Prepare | FF424BA4 | FF2FE5B8 | takes only the args (no ResLock argument); registers the JPCORE CBRs, sets the lossless type (`FF1D5624(1)` for RAW), sets up the EDMAC channels |
| TTL_RegisterCBR | FF423B88 | FF2FDF80 | same (id 0/1/4/5) |
| TTL_SetFlags | FF36B2D8 | not found yet | may not be needed |
| TTL_Start | FF424C4C | FF2FE2E0 | "Start JPCORE", starts the EDMACs |
| TTL_Stop | FF423DD4 | FF2FE1CC | |
| TTL_Finish | FF424CBC | FF2FE074 | unlocks the engine resources; output size is at path state +0x34 |

The whole Canon sequence for one raw is `FF2FEC38`, called from
`FF092B54` (sdfExecuteMem1ToRawPath) after "ProcessTwoInTwoOutJpegPath(R)
Start".  It is: lock resources (`FF2FEBEC` -> LockEngineResources
`FF1D7DBC`), Prepare, Start, wait for the JPCORE event, Stop, Finish.
Path state: `MEM(0xFF2FE0D0)`.

Args struct, as `FF2FE5B8` reads it (matches `struct
TwoInTwoOutLosslessPath_args` in `lossless.c`): +0x38 LuckyEnable,
+0x3A xRes, +0x3C yRes, +0x40 picture type (0 JPEG, 0xE RAW, 0xF SRAW,
0x10 MRAW), +0x48 RD1 channel / +0x50 flags / +0x54 connection /
+0x58 address, +0x60 RD2, +0x78 WR1 (+0x88 memsuite), +0x90 WR2.

## To do for a port (T18)

1. The resource list: read the ResLock that `FF092B54` passes to
   `FF2FEC38` (where it is created, CreateResLockEntry, and its list).
2. Adapt `lossless.c`: 1100D addresses; LockEngineResources ourselves
   before `TTL_Prepare(args)`; EDMAC channels from `edmac_memcpy` (as on
   D5); find whether a SetFlags step exists.
3. Slice size registers: D5 writes 0xC0F375B4 / 0xC0F13068 for a slice
   = width x height/2.  Find the DIGIC 4 equivalents from a register log
   of a CR2 compression (QEMU io_log, or the registers `FF2FE5B8` writes).
4. Check in QEMU as far as it emulates JPCORE (probably not), then
   on the camera: one frame first (silent picture DNG), then `mlv_lite`
   "14-bit lossless".
5. `mlv_lite` already handles the formats (`OUTPUT_14BIT_LOSSLESS`
   etc.) once `lossless_init()` returns 1 on the 1100D.

Risks: JPCORE is also Canon's H.264 encoder (only in use while Canon
records H.264, not in RAW mode); a wrong resource list or register can
hang the engine (battery pull), not the card.

## Port status (T3-M16)

Done offline, see `doc/1100D/tests/T3-M16.md`: resource list found
(Canon builds it from the args: `FF2FDF20(args)` = CreateResLockEntry
on args[0..1]; RAW list at RAM 0x7628), no SetFlags step on this path,
slicing understood (input EDMAC order from the register list; JPCORE
gets width/4 x height, 4 components), size register 0xC0F13068.
Canon's caller `FF092B54` also passes a per-shot register list
(VARIABLE_DATA object) as engio_cmd_2 and the RAW_OBWB table; we pass
neither, as on DIGIC 5.

T3-M16 hung before compressing: `LockEngineResources` blocks forever
on a resource that is already locked, and LiveView holds part of
Canon's RAW list (Canon compresses CR2s only after LiveView stops).
The port now checks the resource table first and returns -5 instead.
T3-M17 logs which resources LiveView holds and which lock entries hold
them; the resource list (or the routing) is chosen from that.

## T3-M17: LiveView uses the CR2 route's front blocks (blocked)

LiveView holds 5000f, 5001a and 80000 in both modes (and 130003-5 in
photo mode).  These are not idle reservations: 80000 is the C0F0D
block and the 0x5xxxx pair the C0F08 0x070 / 0x540 sub-blocks, and
LiveView's register lists program C0F08 0x540 and C0F0D with the
LiveView frame size (1496x968) and run them every frame.  Canon's raw
encoder route (read connection 0 -> C0F08 -> C0F0D -> JPCORE) cannot
run while LiveView streams.  Details in `tests/T3-M17.md`.

Ways forward, none of them a port any more:

1. Find another way into JPCORE for raw pixels (for example a YUV
   input path in lossless mode, 4 components): new reverse
   engineering of the JPCORE input modules (0x6xxxx, 0x13xxxx), with
   one LiveView conflict (60009) already known.
2. Share C0F0D / C0F08 0x540 with LiveView between frames: save
   LiveView's settings, compress in the gap, restore.  Needs the
   frame timing and enough idle time per frame (1280x720 at ~64 MB/s
   is ~25 ms of a 40 ms frame); fragile.
3. Park T18.  The lossless code stays uncommitted (it now fails at once
   with -5 instead of hanging); `mlv_lite` keeps uncompressed formats
   only.

## Other ways into JPCORE (offline, after T3-M17)

Register map from Canon's own setter library (FF40E9C4 onward, each
logs "[ENG] <name>"): C0F08 selectors CCDSEL 100, DS_SEL 104, OBWB_ISEL
108, **PROC24_ISEL 10C**, DPCME_ISEL 110, PACK32_ISEL 114, PACK16_ISEL
2D0, WDMAC32_ISEL 2D4, WDMAC16_ISEL 2D8, OBINTG_ISEL 2DC, AFFINE_ISEL
2E0, OBWB/PROC24/PACK32/PACK16_ISEL2 390-39C, TAIWAN_ISEL 3A0 (the
PACK/WDMAC ones match ML's raw_twk).

The CR2 route, block by block (Canon list FF6E55C0 = RAM 0x7628):

| step | registers | resource | LiveView |
|---|---|---|---|
| read EDMAC, read connection 0 | C0F04xxx | 3xxxx 30000 | free |
| unpacker | C0F08070-78 | 50003 | free |
| 0x540 block | C0F08540-5A0 | 5000f or 5001a | used, LiveView frame size |
| PROC24 mux | C0F0810C = 7 (LiveView: 0xe) | 5001a or 5000f | used |
| OPE ("DarkOperationPath", [OPE] strings at FF3D4A20) | C0F0D | 80000 | used |
| crossbar | C0F0300C/10/14 = 0x800B0000/2/4 | - | not in LiveView lists |
| slicer (sizes in pixels and in 8x8 blocks; 2 x 1440 + 1472) | C0F12 | ? | free |
| JPCORE | C0F13 / registers at 0xC0E00000 | 90000 a0000 160000 13000x | free in movie mode |

80000 = OPE is confirmed by Canon's dark-subtraction lock list
(`10002 10003 30000 30001 50002 50003 50006 80000 20001 3`: two reads,
one write).  Canon's sRAW/mRAW lists use the same route.

JPCORE's lossless setup (FF1D564C, from TTJ Prepare with
SetEncodeLosslessType 1/2/3) has three modes: raw (FF1D6A54: 4
components, precision field 0x0E), YUV422 (FF1D6B2C: 3 components,
0x0F) and YUV420 (FF1D6C98).  The second JPCORE input, C0F11 (3C0
encode side, 400 decode side), feeds it in Canon's JPEG lists that sit
among the LiveView lists (FF628DB4: 848x568 YUV422 read by EDMAC 0x4A00
-> C0F11 -> JPCORE) and in H.264 recording; those run next to
LiveView.  Candidate route: our EDMAC -> C0F11 -> JPCORE in a lossless
mode, the raw samples presented as 15/16-bit components.  What is
missing is how C0F11 and the crossbar are wired at run time (not in
the ROM lists): T3-M18 dumps Canon's register shadow in LiveView and
while recording H.264, and runs our port with LiveView off as a
baseline for the JPCORE side.  Decoder: `1100D_extras\tools\shdec.py`.

## T3-M18 and a direct route into the encoder (T3-M19)

T3-M18 (LiveView off): JPCORE compresses through our port; the stream
is valid (SOF3 14-bit, w/4 x h, 4 components), but the samples are
Canon's processed data, not ours, and -2 came from waiting for WR1
instead of JPCORE (Canon waits for JpCoreCompleteCBR `FF2FE524`, size
at state +0x34, or JpCoreErrorCBR `FF2FE574`, +0x38).  The register
dumps show the H.264 route (read 10 -> read connection 3 -> C0F11 ->
RABBIT / JPCORE -> write connection 5 -> write 4).  Details in
`tests/T3-M18.md`.

RABBIT (C0F13) sits between the data paths and JPCORE.  Its inputs, from
Canon's hardware handshake signal table (ROM ~FF6DC000-FF6DF400):
`PREPRO_VAL_RABBIT_ENC` (the CR2 route), `RES_VAL_RABBIT` (resizer:
JPEG, H.264) and `RDMAC_VAL_RAB` (the read DMA itself); output
`RABBIT_VAL_WDMAC`.

Registers, from Canon's RABBIT driver (FF34164C-FF341A60) and lists:

| register | meaning |
|---|---|
| C0F13000-20 | resizer side (JPEG / H.264): reset, format, sizes |
| C0F13048 / 4C | start: 3 / 0 to encode (FF341940, CR2 and JPEG encode), 0x30 / 1 to decode (FF341978, FF341A14) |
| C0F13050 | route: 0x10 raw decode (to PREPRO), 0x14 raw encode (from PREPRO), 0x1A JPEG, 0x12 (FF3418D8 / FF34187C, no caller), 0 / 1 resizer side |
| C0F13060 | raw side reset (0x80000000) / run (0) |
| C0F13064 | mode: bit 4 decode, bit 3 lossless (raw), bits 0-1 JPEG, bits 8-11 precision: CR2 encode 0xE08, raw decode 0xE18, JPEG 0x03 / 0x13 |
| C0F13068 | size (w-1, h-1) in pixels |

Canon's raw decoder (`DecodeLosslessRawPath`, register list FF5BCCE8,
lock list FF5BCCCC = `10002 3 30005 20000 5001b a0000 90000`) reads the
compressed stream with the read DMA on **read connection 5**
(`FF3025B4`) straight into RABBIT, route 0x10.  The unused setter
FF3418D8 programs route 0x12 with an encode mode (0x008); route 0x12 is
the one combination left: read DMA in, write DMA out.  A
memory-to-memory lossless encoder would take our raw data with no
PREPRO block at all, and everything it needs (our EDMACs, read and write
connection 5, 90000, a0000) is free in LiveView.

T3-M19 tests it (variants 2-4 in `lossless.c`): route 0x12 with mode
0xE08 / 0x008, and read flags 0 as the decoder.  The input sample
format is unknown (the PREPRO route unpacks ML's 14-bit packing before
RABBIT); the test feeds 16-bit words and logs how far the read DMA got,
so the bytes per pixel RABBIT takes and the decoded output tell the
format.

### T3-M19 result: route 0x12 compresses the LiveView stream

In LiveView, route 0x12 completes in about 40 ms and writes a valid
14-bit lossless JPEG, but of LiveView's own raw stream (row period
1496 = LiveView raw width, the real scene, black ~2050), not of our
read-DMA data; with LiveView off it stalls after the header.  Mode
bits 8-11 select the precision (0xE08: 14-bit; 0x008: 12-bit, values
>> 2).  This is an inline tap: lossless RAW video can come from the
LiveView stream itself, no copy, nothing LiveView owns reprogrammed.
To do: frame alignment (start at the frame start, size = the full
LiveView raw frame), check against the raw buffer of the same frame,
then per-frame operation for `mlv_lite`.  Details in `tests/T3-M19.md`.

### T3-M20 result: frame-aligned, but an earlier pipeline stage

Releasing RABBIT (C0F13060 = 0) from a CBR_VSYNC hook compresses
exactly one LiveView frame from its first pixel (1496x967 in 40 ms, 66%
of 14-bit packed, LiveView unaffected).  Compared with ML's raw copy of
the same frame (PACK32_ISEL 5): aligned, but the stream is x1.15
brighter above black, has a fixed per-pixel dark pattern (std ~24 vs
6.6) and uncorrected defect pixels: RABBIT taps the stream before
Canon's corrections (probably LiveView's PROC24 path).  Open: which
selector picks RABBIT's input.  Details in `tests/T3-M20.md`.

### T3-M21 result: the stream is the raw sensor data, defects marked 0

RABBIT's stream is bit-exact with ML's raw copy taken from PACK32_ISEL
sources 0, 1, 7 or 11 (every pixel of 1496x967 equal).  That stage is
the sensor data before two Canon steps: 352 defect pixels set to 0
(same positions in every frame; T3-M20's "dark pattern, std 24" was
only these zeros: robust dark noise is 7.4) and, in source 5 (ML's
default copy), a scale of about 1/1.15 above black.  Source 4 is the
stream with the defects interpolated, sources 6 and 9 the scaled data
with the defects still 0.  The stream clips at 16383 where source 5
reaches about 14500 (so about 0.1 EV less highlight range than ML's
current raw).  Sources 2, 3, 8, 10, 12-15 give no copy.  Setting
OBWB/PROC24/PACK32/PACK16_ISEL2 or TAIWAN_ISEL for a frame did not
change the stream.

So the stream is usable for RAW video as is: the defects are marked
with 0 and sit at fixed positions (ML or post can interpolate them;
MLV tools already fix bad pixels), white level 16383, black 2048.
Next: per-frame operation (sustained frame rate) for `mlv_lite`.
Details in `tests/T3-M21.md`.

### T3-M22/M23 results: every second frame; LiveView loses the compressed frame

Back to back, one Canon Prepare / Start / Stop per frame, the encoder
takes every second LiveView frame (25 fps LiveView: 12.5 fps), 100 of
100 frames complete and valid.  JPCORE has always completed by the
next vsync, so the encoder itself keeps up with the sensor; the
per-call overhead (lock, Prepare, Start, Stop, unlock, and the vsync
needed to release) is what costs the other frame.

Every compressed frame's LiveView image comes out as a uniform pink
frame (T3-M23, 99 of 100, the frame shown right after the compressed
one).  Not changed by resetting RABBIT at completion, by the read DMA
source, or by PACK32_ISEL.  Canon's RABBIT driver (FF34164C-FF341A60,
including its own unused route 0x12 setups FF34187C / FF3418D8) only
writes C0F13xxx, so nothing we write touches LiveView's path: while
RABBIT encodes from PREPRO's direct port, PREPRO's output is not
available to LiveView's image path for that frame (hardware behaviour;
ML's raw copy of the same frame is unaffected, T3-M21).  During
recording this means Canon's LiveView preview is lost for compressed
frames; `mlv_lite` already has ML-drawn previews from the raw data
("Framing"), which do not use Canon's image path.
Details in `tests/T3-M22.md`, `tests/T3-M23.md`.

### T3-M24: lossless RAW video in mlv_lite works (12.5 fps), LiveView flashes pink

`mlv_lite` "14-bit lossless" on the 1100D records the whole 1496x966
LiveView raw frame, every second frame (12.5 fps), 64-70% of 14-bit,
valid LJ92 in MLV (3 clips, no missing frames).  Canon's LiveView shows
each compressed frame as pink, also with ML's preview selected.
Details in `tests/T3-M24.md`.

Later (smaller files): ozcancelik's LJ92 Huffman table work on the 5D3
(forum "LJ92 lossless: optimized Huffman tables", Nov 2026, copy in
`1100D_extras\docs`): Canon's encoder copies a fixed Huffman table from
a RAM copy of its lossless parameter table before every frame; a table
built from the image itself (sampled while recording) gave -14% at
14-bit ISO 100 on the 5D3.  For the 1100D: find the RAM copy our
Prepare (FF2FE5B8, lossless type 0 -> FF1D5598) loads the DHT from.
T3-M28 (ROM): for RAW (SamplePrecision 0xE) Prepare calls FF1D5624(1)
and FF1D564C(xRes, yRes, 0x769F0) -> FF1D6A54, which writes JPCORE's
tables C0E00400 / C0E00440 (12 words each) from RAM 0x769F0 / 0x76A20:
the table to replace.

### Open for lossless RAW video (after T3-M24)

- Frame rate: 12.5 fps (every second frame) is temporary; target every
  frame.  The encoder finishes within the frame; the per-frame Canon
  Prepare / Start / Stop is what costs a frame.  Needs a restart
  between frames from the vsync callback (WR1 address, JPCORE restart,
  RABBIT reset / release), studied offline first.  25 fps needs about
  40-43 MB/s (card: 36 MB/s measured at 96 MHz).
  T3-M28: a restart from the vsync without Prepare: the next frame
  stalls; and every frame compressed trips Canon's Evf assert after 32
  frames ("32 frames continuous EngineError"), cleared per frame since
  T3-M29.  T3-M29 compares a full Stop / Prepare / Start per frame
  (without unlock / lock) with lighter restarts.
  T3-M31: **every frame works** (50 of 50 at 25 fps) when the restart
  includes unlock / lock: lock / unlock power-cycles RABBIT and JPCORE
  (Canon's power control clock-gates them; T3-M30 result), which
  nothing else resets.  About 0.8 ms per frame in the vsync callback.
  T3-M32: works the same without the read DMA (63 MB/s of memory
  reads saved; turned back on only if a first frame fails), one memory
  suite per run; `mlv_lite` records every frame this way (738 of 738
  frames at 25 fps, 30 s clip).
- Crop / resolution menu: ignored with lossless (user, T3-M24).  The
  encoder takes whole stream lines from the frame start: the height can
  be cut at the bottom (C0F13068), not yet the top or the width.  To
  find out: whether RABBIT can skip lines / columns of its input, or
  whether the stream itself can be made smaller (sensor readout window).
  T3-M33 (sheet): RABBIT cannot (size register only, counts pixels
  without line sync, T3-M19 data); the test shrinks Canon's raw window
  C0F06084 / C0F06088 instead (optical black off; centred 1280x720).
  T3-M34: the window crops the stream for the encoder and for ML's raw
  copy once `C0F06000 = 1` applies it (width a multiple of 8, start
  even; Canon's display freezes while cropped).  T3-M35 (sheet):
  `mlv_lite`'s resolution menu crops this way (up to 1424x926).
  T3-M35: works, every frame at 1280x720 and 1424x926, no optical
  black left; defect zeros at wrong places after a crop.
- LiveView at every frame: Canon's LiveView image of every compressed
  frame is pink (T3-M23, T3-M26), so the only preview is ML's, drawn
  from ML's raw copy (`mlv_lite` "Auto" / "Framing", a display filter:
  ML writes 0x2438 just before Canon's display update, DisplayState
  input 20; ROM in `tests/T3-M26.md`).  ML's preview never came on in
  T3-M24 / T3-M26 recordings: why is open.  Also open: whether ML's raw
  copy stays valid when every frame is compressed.  T3-M35: the cause is
  the display filter's 691 kB output buffer: it cannot be allocated
  while mlv_lite holds all shoot memory, so the draw is skipped.
  T3-M36: a low-priority mlv_lite task draws into the frozen shown
  buffer while cropped.  It draws (moving picture, no frame lost at
  1280x720), but squeezed 2x: `raw_force_aspect_ratio` compared scales
  per LiveView pixel, and the 1100D's are 1:2.  T3-M37: compared per
  screen pixel.  Confirmed: right proportions, about 4 colour draws a
  second (about 200 ms each, priority below the writers), every frame
  recorded.  (A hold of the
  previous buffer hides the pink at 12.5 fps only: dropped, T3-M27.)
- Modules share one `lossless.c`: ML's TCC loader resolves duplicate
  globals to the first module loaded (T3-M26).  `silent`, `mlv_lite`
  and `lltest` all link it; a test module's settings change
  `mlv_lite`'s.
- Smaller files: Huffman table from the image (see T3-M24 section).
- 10-bit (user: "very important"): a model of the encoder's scan size
  (`1100D_extras\tools\ljsize.py`, exact on real scans) gives 8.7 bpp
  now, 6.8 at 10-bit with Canon's table, 4.6 at 10-bit with a table made
  for it (-47%).  Precision is RABBIT's mode field (C0F13064 bits 8-11;
  which value is 10-bit is unknown), the table is RAM 0x769F0 (copied
  into JPCORE for every frame).  T3-M38 (sheet) finds the field and
  checks a patched table; then 10-bit goes into `mlv_lite`.
  T3-M38: field 0x2 is 10-bit (0x6 11, 0x0 / 0xA 12, 0x4 13; values
  truncated); with Canon's table 6.9 bpp against 9.1 at 14-bit.  Our
  tables made JPCORE refuse every frame (JpCoreErrorCBR).  T3-M39
  (sheet): which table property it refuses; `mlv_lite` records 12- and
  10-bit lossless with Canon's table meanwhile.
  T3-M39: JPCORE refuses only category 15 (error 0x41C001C); a table
  with categories 0..14 gives 10-bit at 5.12 bpp (-44% against 14-bit).
  mlv_lite 10-bit with Canon's table: every frame, black 127, white
  1023.  T3-M40 (sheet): mlv_lite with our 10 and 12-bit tables.
  T3-M40: every frame at 10 and 12-bit, x5 2160x694 at 10-bit
  continuous (29 MB/s); but lj92.c (MLV App, mlv_dump) uses only the
  first Huffman table for all components, so both slots must be the
  same.  T3-M41: clips open in MLV App; every frame decodes with
  lj92.c.  T3-M42 (sheet): crop placement to the line (to drop the
  24-line margin) and the preview draw cost (tables cached in raw.c).
  T3-M42: placement exact (to the line and column, down to the last
  line); grey preview draw 22 ms instead of 73; in x5 ML's preview never
  draws (Canon keeps flipping).  T3-M43 (sheet): no margin; in x5 ML's
  preview image is shown instead of Canon's (DisplayState hook).
  T3-M43: full height works (1424x950, 2160x718, every frame); in x5
  ML's grey preview is shown (user).  x5's last row is weak (44%):
  `raw.c` skips 2 rows there (2160x716), to be confirmed by a clip.
  T3-M44 (sheet, diagnostic): Canon's sensor lists logged, x5 + 192
  lines (`X5_RESOLUTION.md`), and the unused RABBIT routes for a
  preview (`LIVEVIEW_PREVIEW.md`).  T3-M44: sensor lists logged, every
  x5 readout value confirmed; the taller frames did not run (the check
  expected 766 rows, Canon's x5 window has 765); no RABBIT route reads
  memory (no preview that way).  T3-M45 (sheet): x5 + 192 lines at 30
  fps and + 384 at 25 fps.
  T3-M45: the timing side takes 957 lines at 30 fps and 1149 at 25 fps,
  but the extra rows are clipped white (no sensor data): the sensor's
  own mode / CMOS settings limit x5's rows.
  T3-M46 (sheet, diagnostic): the sensor mode and two CMOS bits, one at
  a time, toward the still readout.
  T3-M46: x5's sensor mode reads exactly 766 rows whatever the timing
  asks for; neither the mode nor CMOS[4] / [5] changes that.  Left to
  try: ADTG 802C / 8047 / 8079 (`X5_RESOLUTION.md`).
  T3-M47 (sheet, diagnostic): those three; Canon's x5 at 25 fps; a
  wider x5 at 25 fps (longer line period, 3128 columns).
  T3-M47: x5 cannot be taller (802C / 8047 / 8079 run the readout);
  **a wider x5 works**: 3128 x 765 at 25 fps with timer A 1400, B 914
  and wider column windows, picture in every column; x5 at 25 fps is
  clean (`X5_RESOLUTION.md`).
  T3-M48 (sheet): a wide x5 recording mode in crop_rec (3056 x 716 at
  25 fps), centred on the box; a 1100D raw buffer limit (Canon's buffer
  was assumed to hold 8 MB).
  T3-M48: the wide mode is set up as intended, but no clip was
  recorded in it (1x instead, cause unknown), Canon's display is pink
  in it, lltest's frames were lost (buffer check) and the rates were
  up to 780 ppm off.
  T3-M49 (sheet): exact rates (timer B stepped per frame), an event
  log, the T3-M48 retakes and an audio sync clip.
  T3-M49: the Sensor test frames are good; the centred wide read ends
  at the sensor's right edge (3128 fits), and CMOS[3] in Canon's lists
  barely moves it.  No x5 recording recorded a frame: wide fails raw
  detection, x5 at movie FPS stalls on its first frame.
  T3-M50 (sheet, diagnostic): fixed vs stepped timer B, and why raw
  detection fails.
  T3-M50: timer B and the apply bit written only on a change fixes the
  stall; Canon's 30 fps is exactly 29.97 by stepping B; wide fails on
  memory (raw buffer, audio buffers).
  T3-M51: exact 25 / 29.97 fps recorded; wide records, but each frame
  holds 2232 x 766 pixels of one sensor frame and the start of the
  next: Canon's x5 frame size in PREPRO cuts the encoder's input.
  T3-M52 (sheet): Canon's x5 PREPRO list given the wide columns
  (crop_rec, engio_write hook).
  T3-M52: wide frames whole at 25 and 29.97 fps; at 25 fps (3128 set) a
  dash at pixels 3072-3127 of every 3128 of the stream: a PREPRO block
  holds 3072 pixels per line.  T3-M53 (sheet): width capped at 3072.
  T3-M53: dashes gone; every other wide frame black, the others (and
  x5 at movie FPS) too bright: Canon's shutter value (ADTG 805F / 8061,
  in its own x5 lines) not converted to crop_rec's timers.  T3-M54
  (sheet): converted, exposure kept.
  T3-M54: exposure the same in 1x, x5 at movie FPS and wide; wide
  frame about 290 rows higher; wide still needs three presses, a wide
  clip without sound.  T3-M55 (sheet): mlv_lite gives the memory back
  for raw.c's 4 MB wide buffer and reallocates after a failed start;
  mlv_snd stops at once when audio never started; preview and CMOS[4]
  diagnostics.
  T3-M55: wide starts at the first press, sound in every clip, ML's
  grey preview seen while recording wide.  Wide frame 288 rows higher
  than x5 at movie FPS with the same CMOS[4] (open); frame-0 gap open.
  T3-M55 code committed (5c22e4209..563b1faa2).  Open: wide frame 288
  rows higher; 160 ms gap after frame 0.
  T3-M56 (sheet): frame 0 dropped, audio starts with frame 1; the
  wide frame's 288-row offset was crop_rec's CMOS[3] move (about 144
  rows up a block, T3-M47/M52/M55 frames): CMOS[3] left as Canon's.
  T3-M56: clips start at the first frame with the sound; wide on x5's
  rows.  New: the encoder busy past a frame loses a frame in the wide
  modes (1-2 per 10 s), numbers kept contiguous: picture early after.
  Correction (user): the frame before each gap is wrong: the encoder's
  input loses (29.97: 304 pixels, near column 1820) or repeats a run
  of pixels from row 105-133 on.  Committed (0ff3e7a29, b69ee1520).
  T3-M57 (sheet): not a late vsync callback (intervals before the bad
  frames normal); three 29.97 wide clips split the wide-only causes
  (ML preview, timer B stepping), with draw / write / busy times logged.
  T3-M57: the wrong wide frames come with mlv_lite's preview draws:
  Preview "Real-time" 0 in 1625 frames, "Framing" 4 and 3 in about
  1400 (Exact OFF too); each logged one during a draw; always 304
  pixels lost, rows 73-133.  Which draws do it is not known.
  T3-M58 (sheet): the preview drawn in slices, only in the blank lines
  between frames (stops 2.5 ms before the next frame's window).
  T3-M58: the sliced preview never drew past its first slice (a 212 ms
  first chunk stuck the time estimate above the budget).  A wrong
  frame (304 lost, row 175) with no draw running: draws make them about
  9 times more frequent, not the only cause.
  T3-M59 (sheet): estimate capped, gamma table built before slicing.
  T3-M59: sliced preview draws, but more than half of the wide slices
  run into the next frame, 4-8 frames per image; user: no usable
  preview in either x5 mode.  After a restart (following a stop on "no
  free slot"), every frame of 4 clips pure white (1023), every other
  frame recorded, in both x5 modes; the raw copy was fine.  Open.
  T3-M60 (sheet): is Canon's striped x5 picture while recording caused
  by our cropped raw window (narrower than its display block) or by the
  encoder's PREPRO port?  x5 at movie FPS recorded with Canon's whole
  frame (2232 x 764, window untouched) against cropped; Canon's shown
  buffer measured.
  T3-M60: x5 at movie FPS keeps Canon's live colour view while
  recording when the clip is Canon's whole raw frame (2232 x 764, window
  untouched): the cropped window froze it (Evf error every frame).  1x
  whole frame: live but pink-tinted.
  T3-M61 (sheet): in x5 at movie FPS, does the cropped width or height
  freeze Canon's view, and does Canon's display block (C0F08518) set to
  the cropped size keep it live?  1x: Canon's picture saved before and
  while encoding (whole and cropped windows).  x5 wide: a black screen.
  T3-M61: first run by mlv_lite's test runner (8 clips, no handling).
  x5: fewer rows freeze Canon's view (also with its display block
  resized), shorter lines give bands.  1x: any crop freezes, the whole
  window is live but pink: Canon's display chain gets the Bayer pattern
  one pixel or line off while the encoder runs.  x5 wide: black screen
  works.
  T3-M62 (sheet): x5 columns cropped with the display block's line
  length set; 1x whole window moved one line up / down (flips the
  phase).
  T3-M62: x5 at movie FPS with the columns cropped and Canon's display
  block told the line length: Canon's live colour view, cropped at the
  sides (2160 x 764 recorded).  1x: the encoder puts Canon's display
  one column off (a line move gives the diagonal phase).
  T3-M63 (sheet): 1x, Canon's display stage OPE (C0F0D) window moved
  one column; and OPE's input size set to a cropped recording.
  T3-M63: OPE's window one column off changes nothing (still pink);
  OPE's input size set to a 1x crop turns the frozen view into a choppy
  one (half the frames).  Route 0x13 (1416 wide) is not raw.
  T3-M64 (sheet): automatic: Canon's register shadow before / while
  encoding, and a sweep of candidate colour-phase registers measured
  from Canon's picture, idle and while recording.
  T3-M64: no candidate register sets the 1x display's phase; starting
  the encoder changes only RABBIT, C0F26900 and the stop of Canon's
  statistics output: the 1x one-column shift is the shared hardware.
  x5 at movie FPS cropped colour view confirmed (second run).
  User: keep looking for a 1x way.  T3-M65 (sheet): Canon's 1x display
  input selector (C0F110C4, x5 uses 0xA) swept with and without PREPRO's
  second chain, idle and recording; colour and motion measured.
  T3-M65: only selector inputs 1 (Canon's) and 3 move in 1x, and both
  turn pink while recording; the second chain alone freezes the 1x
  display.  Left for 1x: x5's whole display input (second chain plus
  the 8510 block) set up for 1x.
  User: clip with picture rows only, and Canon's view.  T3-M66 (sheet):
  x5's sensor has no rows past Canon's 766, so Canon's raw window keeps
  its line count but moves down to the first recorded line (empty lines
  at the bottom) and the encoder takes only the recorded rows.
  T3-M66: frozen in all three: the sensor stream ends at Canon's last
  line, so the moved window was 720 lines.  T3-M67 (sheet): the stream
  48 lines taller first (T3-M45's ADTG / HEAD values, with which Canon's
  x5 display ran), then the window moved into it.
  T3-M67: with the taller stream and the moved window Canon's x5 colour
  view runs, if the encoder takes all 764 window rows (716: frozen pink
  bands); the clip's frames then hold 720 picture rows and 44 empty
  ones.  T3-M68 (sheet): each frame's header set to 716 rows (lj92
  decodes exactly those), 2 x 30 s.
  T3-M68: both 30 s clips live in colour (user), 2160 x 716, every
  frame's header set, picture from the first row, no gaps: x5 at movie
  FPS at 25 fps records only picture rows with Canon's view.  The unread
  rows cost about 5.5 % of each frame.
  User: build it.  T3-M69 (sheet): product build, diagnostics and the
  runner removed; x5 at movie FPS sets this up by itself; clips at 25
  and 29.97 fps, and x5 wide's black screen, by hand.
  T3-M69: product build as expected (user): 25 and 29.97 fps with
  Canon's view, 2160 x 716 picture rows; x5 wide black.  Code
  committed.  Open: one broken frame (5376 pixels lost) in 937 at
  29.97.
  T3-M70 (sheet): the 29.97 break as memory traffic?  ML's raw copy
  (87 MB/s at 29.97, unread with the x5 view) paused while recording
  (raw_lv_pause_copy), 3-minute clips with and without.
  T3-M70: with ML's raw copy 9 broken frames in 5419 at 29.97, without
  it none in 5442: the copy's memory traffic is the cause.  The copy is
  paused while recording with the x5 view.
