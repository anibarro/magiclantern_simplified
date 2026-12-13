# 1100D: Canon's LiveView picture while compressing (T18, research)

Goal: Canon's own real-time LiveView picture (full quality, colour,
every frame, no CPU cost) while the encoder compresses every frame,
instead of ML's grey preview drawn from the raw copy.

## Why the EOS M method does not apply

On the EOS M (crop_rec, bilalfakhouri/magiclantern_hg_02,
crop_rec_4k_mlv_snd, commit d4e31d0 "Real-Time preview for 3K 1:1
preset (not perfect)"), Canon's LiveView path still receives the
sensor data in the crop modes; only its window and scaling registers
(`C0F380A4`, `C0F38024`, `C0F383D4`, `C0F383DC`, `C0F38934`,
`C0F38960`, `C0F389A4`) were set for another frame size.  Retuning them
fixes the picture.

On the 1100D the LiveView path gets **no data** while the encoder takes
the stream: a frame compressed by RABBIT route 0x12 comes out as a
uniform pink LiveView frame (T3-M23: constant input), although ML's raw
copy of the same frame (PACK32_ISEL 5) is complete and correct (T3-M21).
We write only RABBIT's registers (C0F13xxx).  So the conflict is in the
hardware routing inside or after PREPRO (C0F08), not in a setting Canon
resets.

## What the ROM says (offline, 2026-12-06)

**Handshake signals.**  A name/bit table (FF6E9B30-FF6E9FD8, names at
FF6DC000-FF6DF400, used by Canon's factory test shell next to
`CUPrintTSMonitor`) lists the image path's "valid" and "stop" signals,
grouped by register ID (`VALA_REGID0-5`, `STOPA_REGID0-7`,
`VALB_REGID0-5`, `STOPB_REGID0-7` = 0-27).  PREPRO's outputs each have
their own valid bit:

| bit | signal |
|---|---|
| 0x008 / 0x010 | PREPRO_VAL_WDMAC32 / WDMAC16 (raw write DMAs: ML's copy) |
| 0x020 / 0x040 | PREPRO_VAL_FSTPAS / SNDPAS (LiveView's first and second pass) |
| 0x080 / 0x100 | PREPRO_VAL_AF / OBINT |
| 0x200 | PREPRO_VAL_RABBIT_ENC (the encoder) |
| 0x400 | PREPRO_VAL_TAIWAN |
| 0x100000 | PREPRO_VAL_OHYEAR |

So the encoder and the LiveView passes are separate PREPRO outputs.
The register that shows these bits is not found yet (no code refers to
the table directly); if readable, it would show on the camera whether
PREPRO_VAL_FSTPAS stays active while the encoder runs.

**LiveView's path.**  `[PATH] LVx1_*`, `LVx5_*`, `LVx10_*` (FF49C000-
FF4A2xxx): the picture is built in passes through memory (second pass
written by its own EDMAC, `LVx1_StartSndpasOutEdmac`; a defect
correction stage read back by `ReadEDmacDefCorre*`).

**PREPRO's selectors in LiveView** (register lists FF622388,
FF62CD88, FF633524, FF639C3C, FF6729B8, FF6B7104, 1496x968):
OBWB_ISEL 3, PROC24_ISEL 0xE, PACK32_ISEL 0xB (5 in FF62CD88),
WDMAC32_ISEL 0, OBINTG_ISEL 4, AFFINE_ISEL 5, every *_ISEL2 0.  Each has
an x5 partner (FF625E30, FF629588, FF63012C, FF636B68; 2232x766) that
leaves PROC24_ISEL out and sets **PROC24_ISEL2 = 2**, plus C0F08510-
C0F08520 (another block's window).  Canon's CR2 encode route sets
PROC24_ISEL 7 (from the read DMA) and feeds RABBIT through OPE (C0F0D).
So PREPRO has two PROC24 chains and Canon chooses one per mode; no ROM
list runs both at once.

## LiveView's path, mapped (ROM, 2026-12-06)

Canon's path code (`[PATH] LVx1_SetPreproPath`, `SetVramPath`,
`SetYuvPath`, `SetQuarkPath`, `SetFencingPath`, and the same for x5 /
x10, FF49C000-FF4A2xxx) programs each stage from a table of entries
{lock list, count, register list, start list, stop list, ...}.  The
running mode's table pointer is at 0x135D4 + 8 (RAM; FF621DC8 for x1
in the dump).  `SetVramPath` (FF49C6A0): CreateResLockEntry,
LockEngineResources, `engio_write(list)`, `ConnectWriteEDmac(3, 4)`,
RegisterEDmacCompleteCBR(3, FF49B9FC): **no read DMA**.

Tables: x1 FF621DC8, x5 FF6259BC (also FF629114, FF62C8DC, FF62FC80,
FF633198, FF6366E8, FF6395B8, FF6722E4, FF6B6D0C for the other modes).
Entries of x1:

| entry | locks | blocks | role |
|---|---|---|---|
| 0 | 17: 50xxx (PREPRO), 30008 3000f 20000 10001 10000 9 | C0F08 | PREPRO, raw to memory (ML's copy) |
| 1 | 60005 6000c 6000f 20003 5 | C0F11 0x340-0x410, write EDMAC C0F04500 (576 B x 256) | small output (statistics?) |
| 2 | 1d0000 7 20019 | C0F2A, C0F26 (C0F11 0x128) | small output |
| 3, 4 | **80000 (OPE)** d0000 e0000 60003 6000b 60007 60009 60010 60013 20004 3 | **C0F0D (OPE)**, C0F25, C0F11 (0x1C0, 0x2C0, 0x300, 0x440, 0x580, ...), crossbar C0F03048 / 050, **write EDMAC 3, 1440 B/line (720 px UYVY)** | **the display picture** |

Entry 3's lock list is exactly what LiveView held in T3-M18's dump
(holder a84aac).  So the picture is made in hardware: PREPRO -> OPE
(C0F0D) -> C0F25 -> C0F11 -> write EDMAC 3, no memory read.  OPE (80000)
is also the block before the encoder in Canon's CR2 route.  C0F11 has a
bank of small-valued registers at 0x080-0x150 (LiveView: 0x8C 4, 0x94 3,
0xC0 7, 0xC4 1, 0x100 9, 0x108 5, 0x10C 3, 0x110 1, 0x114 B, 0x118 4,
0x128 A, 0x130 D, 0x140 A, 0x144 7): most likely its own input selectors.

**x5 differs:** PREPRO's picture chain is PROC24 chain 2
(`PROC24_ISEL2` 2 instead of `PROC24_ISEL` 0xE); a PREPRO block at
C0F08510 is turned on and off by the *display* entries (510 = 1 at
start, 0x80000000 at stop; 518 = 2FD08B7 = 766 x 2232, 51C = DC02E0,
520 = 39006F8); C0F11 uses a window sub-block at 0x240 and its selector
0xC4 is 0xA (x1: 1).  So the display takes its input from another
PREPRO point in x5.  That fits the different symptoms: uniform pink in
x1 (T3-M23, no data), striped pink in x5 (T3-M42, data, disturbed).

**OPE in every mode.**  All mode tables (FF629114, FF62C8DC, FF6722E4,
FF6B6D0C dumped) have the same five entries; entries 3 and 4 are two
display outputs (write EDMAC 3 with different sizes, e.g. 1440 B and
1280 B lines), and **both** program and enable OPE: C0F0D000 = 1 in
their start lists, 0x80000000 in their stop lists.  OPE's register list
has no input selector (0x08 = 77772222, 0x14 / 0x18 / 0x40 / 0x44 the
frame and window sizes, which differ per mode); its input is fixed or
set elsewhere (C0F11 / the C0F03 crossbar).  Only FF62C8DC (the list
with PACK32_ISEL 5) adds lock 150000, unknown.  So one OPE serves the
display; if Canon's encode route also needs OPE in front of RABBIT,
the display and the encoder cannot both have it.  Our route 0x12 does
not program OPE (T3-M20: RABBIT gets PROC24's uncorrected data), so
what route 0x12 takes from the display is still not shown: the next
offline step is RABBIT's input side in route 0x12's register list.

The signal monitor (`VALA/STOPA_REGIDn`) is named only in a
debugger-style constant dictionary; no code uses it, and its register
is not found.

## RABBIT's input in route 0x12 (ROM, 2026-12-06)

**Who feeds whom.**  The handshake table's stop signals (`X_STP_TO_Y`:
X tells its source Y to wait) give the wiring:

| consumer | its sources |
|---|---|
| RABBIT | PREPRO (`RABBIT_STP_TO_PREPRO`), read DMA (`_RDMAC`), resizer (`_RES`), POST (`_POST`) |
| PREPRO | RABBIT's decoder output (`PREPRO_STP_TO_RABBIT_DEC`), read DMA (dark frame) |
| LiveView first pass (FSTPAS) | PREPRO (`FSTPAS_STP_TO_PREPRO`) |
| WB | FSTPAS (`WB_STP_TO_FSTPAS`) |
| second pass (SNDPAS) | WBTHM, MICROU, resizer |
| write DMA | RABBIT (`WDMAC_STP_TO_RABBIT`) |

So RABBIT and LiveView's first pass both take PREPRO's output, and both
can hold PREPRO back.

**Route values.**  Canon's RABBIT driver writes only route 0x12
(FF34187C with decode mode 0x18, FF3418D8 with encode mode 0x08, no
callers) and 0x10 (raw decode, FF3419FC); its lists use 0x14 (CR2
encode, list FF6E55C0) and 0x1A (JPEG, from the resizer).  Route 0x14's
list programs PREPRO's unpacker (C0F08070), the 0x540 block, PROC24_ISEL 7,
OPE (C0F0D) and the slicer C0F12: RABBIT then takes the processed
stream after OPE.  Route 0x12 needs no register outside RABBIT and gets
the sensor data before Canon's defect marking (T3-M21: equal to
PACK32_ISEL sources 0, 1, 7, 11).  So route 0x12 is RABBIT's direct
PREPRO port, the one `PREPRO_VAL_RABBIT_ENC` and `RABBIT_STP_TO_PREPRO`
name; nothing of ours selects it.

**What this says about the pink frame.**  It is not a stall: a held
PREPRO would cut ML's raw copy too, and that copy is complete (T3-M21).
It is not a register we write (route 0x12 writes only C0F13xxx).  What
is left is inside PREPRO: its port to RABBIT and its port to the first
pass are not independent, and while RABBIT takes a frame the first pass
gets a constant.  The ROM has no list that sets both ports for one
frame, so this cannot be settled offline.  Canon's other encode route
(0x14) needs OPE, which the display chain holds in every mode.

**Left to try (camera, cheap, diagnostic only):** the route values the
driver never uses (0x11, 0x13, 0x15-0x19, 0x1B-0x1F) with the encode
mode, in LiveView: which give a valid frame, from which data (stream or
our read DMA), and whether the LiveView frame stays a picture.  A
memory-to-memory route (RABBIT reading ML's raw copy from the read DMA)
would leave PREPRO alone and keep Canon's picture, at the cost of a
whole-frame memory read per frame (about 63 MB/s at 25 fps in 1x).  To
be batched with the next diagnostic run, not a test of its own.
T3-M44 (`tests/T3-M44.md`): no route reads the read DMA.  Valid
streams only from 0x12 (raw, 1496 per line), 0x13 and 0x14 (the whole
1x view, 1416 per line; 0x14 processed, Canon's CR2 tap after OPE),
0x19 (1280x720 processed luma, Canon's HD LiveView image) and 0x1D (no
picture); the rest time out.  So the route value picks a tap along
Canon's pipeline, and a memory-to-memory encode that would leave
LiveView alone does not exist among 0x11-0x1F.

## Hypothesis

The encoder's tap (RABBIT_ENC) and LiveView's first pass (FSTPAS) both
take the output of the active PROC24 chain, and route 0x12 claims it
(the uncorrected data RABBIT gets, T3-M20, is what PROC24 passes on).
If so, a picture could survive if LiveView's pass took the other
chain, fed from the same sensor input, while the encoder keeps the
first one.  Not shown yet: which register selects FSTPAS's chain, and
whether two chains can run from one input at once.

## Next

Offline, still open: what OPE (C0F0D) and C0F08510 take as input (a
selector of their own, or fixed); the meaning of C0F11's selectors.

A diagnostic camera run, when the offline part is done (lltest, RAW
video off, x1 and x5): during continuous compression, sweep ML's raw
copy selector PACK32_ISEL over its sources (ML already changes it; raw
copy only), to see which PREPRO stages stay live while the encoder
runs, and log whether the LiveView buffer is pink.  If the stage OPE
reads stays live, the cause is the handshake at the tap, not the data.

Older plan:

1. The LVx1 / LVx5 path functions: what they program for FSTPAS /
   SNDPAS and the C0F08510 block, and how x5 differs from 1x.
2. The register behind `VALA/STOPA_REGIDn` (a select-then-read monitor
   is likely): find the code of the test shell command that prints it.
3. Only then a diagnostic camera run (lltest, RAW video off, x5):
   during continuous compression, read the monitor and test a selector
   setting at a time, logging whether the LiveView buffer is pink
   (T3-M27 test) and whether the compressed frames stay valid.

## 1x colour: the display's crop window (ROM, 2026-12-13)

- C0F11240-264, in every mode whose C0F110C4 is 0xA (x5, FF6395B8,
  FF6722E4): 24C input size, 250 offset (line, column; 20004 in the
  filter modes, C0F11248 = 3), 254 output size; started by 240 = 0,
  244 = 1.  T3-M65 selected 0xA in 1x without setting this block up.
- The stream after OPE (route 0x14, T3-M44) is not a Bayer mosaic any
  more, so the one-column shift enters at or before OPE.
- T3-M89 sweeps every register of the 1x path lists with the encoder
  running and idle.

## Solved for 1x: PROC24_ISEL = 0xC (T3-M90)

While the encoder takes PREPRO's stream Canon's 1x picture is magenta
(off by one Bayer position).  `C0F0810C` (PROC24_ISEL) = 0xC, held
while encoding, gives true colour, live, and the compressed frame stays
as without it.  Canon writes 3, 6, 7 and 0xE to it (LiveView 0xE),
never 0xC: **why 0xC works is not known**.

The display is live only with Canon's whole raw window (any crop
freezes it, T3-M61), so mlv_lite records the whole 1496x966 frame for
this (Preview "Real-time", T3-M91).  Live view with a cropped recording
would need the display path (OPE, C0F11, C0F25 sizes) set up for the
crop: not done.

Cropped recording with a live view (done later, below): every size (and
scaling) register of the 1x chain set for the crop together, best in
Canon's mode-entry lists (crop_rec's engio_write hook, as for x5 wide).
Tried: the raw window alone (frozen, T3-M61), window plus OPE's window
for 1424x950 (every other frame, T3-M63).  Canon's mode tables hold
other input sizes (919x623, 1887x719, 1951x1047), none 1280x720.

## The 1x chain's sizes (ROM, T3-M92)

Raw window: C0F06084 = line | column / 2, C0F06088 = first + D | first +
W / 2 (Canon: lines 2..969, 1496 columns, D = 967).  From W, D, OPE's
margins (Canon: left 75, right 5, top 22, bottom 2) and the lines written
to the LiveView buffer (L = 214, decimation k = 4), with OPE's output
wo = W - ml - mr, ho = D + 1 - mt - mb:

| block | registers | value |
|---|---|---|
| PREPRO | 80B0, 8548, 8B64 | D \| W-1 |
| PREPRO | 8184; 8188, 8194, 8198 | D; W-1 |
| statistics (8B50) | 8B68, 8B6C; EDMAC 04910 | W-6 \| 74; D-3 \| 20; D \| 8 |
| OPE | D014, D018, D040, D044 | D \| W; W+81; mt \| 81+ml; mt+ho \| 81+ml+wo |
| C0F25 | 2500C, 25054 | wo-1 |
| display, H | 112D4, 112C8 | ho-1 \| wo; scaler 720 / wo |
| display, V | 11314, 11308, 11310, 11588 | ho-1 \| 719; scaler L*k / ho; L*k-1 \| 0; k-1 |
| output | 11590, 11450, 04310 | L-1 \| 719; L-1 \| 1440 |
| small output (384 x 256) | 11348, 11388, 11354, 11394 | scaler 384 / wo; scaler 256 / ho (no top field); 255 \| wo; ho-1 \| wo-1 |

(`a | b` = a << 16 | b.)  Scaler: out / in = num / den, num and den up
to 255, written (256 / num) << 16 | num << 8 | den.  The formulas give
Canon's values for 1x, and for x5's display and small outputs
(872 x 575 in, 856 x 572 out of OPE): `modules/lltest/crop_chain.h`,
PC check `1100D_extras\T3-M92\src\cc.c`.

Not covered: the other small output (C0F2A, C0F26), the optical black a
cropped window loses (black level: unknown effect).

T3-M92: with these set at LiveView start, a cropped window (down to
1280 x 720, centred) keeps a live view, idle and while compressing, and
records the exact crop.  Open: an engine error per frame from the
statistics paths (tests/T3-M92.md), and the unwritten lines below the
picture.

## Showing the cut window (T3-M96, T3-M97)

The chain alone leaves the screen frozen: Canon's WB statistics path
(PathWatch 0x20) never ends on a cut window, `evfReadOutDoneInterrupt`
then releases neither image buffer.  crop_rec tells it at FF0F8A70 that
there was no error.  T3-M92 measured buffers, so it did not show this.

## Aspect ratios ("Live picture aspect", 2026-12-13)

The same chain replacement with a cut window per aspect
(`live1x_cfgs` in crop_rec.c), centred in the 1424x950 picture:
1264x948 (4:3), 1424x950 (3:2), 1424x800, 1424x596, 1424x516.  Run on
the camera at 25 fps (T3-M99 to T3-M101); not at 29.97.

What the screen needs beyond the full picture:

- **Fewer lines** (16:9 and wider): the outputs write 179, 134 or 116
  lines of 720 pixels, the same scale as the full picture within 0.3%.
- **Shorter lines** (4:3): 640 pixels per line.  The screen registers
  take the width, and EDMAC 3's line skip `C0F04318` = 1440 - 1280, as
  Canon's own 640-pixel lists do.
- **Centring**: every screen path points EDMAC 3 at the buffer with
  Canon's SetEDmac (FF1D34CC; Canon's 640-pixel mode adds 0x50 bytes
  there).  A hook there, for channel 3 from the screen paths' code, adds
  the offset to the 720x214 picture area.  A first hook on
  `LVx1_StartVramPath` (FF49C878) did nothing on the camera (T3-M100):
  movie mode's live view is `Rec_720p_StartVramPath`'s (FF4A72F4), though
  the camera logs name the LVx1 path when it starts.  x5 is
  `LVx5_StartVramPath`'s.  (Callers of SetEDmac, T3-M101.)
- **Bars**: what Canon no longer writes keeps old pictures (magenta in
  the T3-M92 dumps), so the same hook checks the bars of every frame and
  blacks them.

Every register value for the five windows was computed with the
camera's header on the PC: no invalid scaler, no upscaling.

## The cut windows at 29.97 (offline, 2026-12-13)

A 29.97 frame is 1112 lines of 30 us (timer B, A 960), a 25 fps frame
1280 lines of 31.25 us.  What a window leaves until the next one starts:

| window lines | 29.97 | 25 | at 29.97 |
|---|---|---|---|
| 968, Canon's own | 4.3 ms | 9.8 ms | works |
| 952, 950 (3:2, 4:3 cuts) | 4.8 ms | 10.3 ms | pink, wrapped |
| 802 and less (16:9 and wider) | 9.3 ms or more | 14.9 ms | idle picture fine |

- M13-1747 (3:2): each frame starts about 104 lines, 3 ms, late.
- M13-1823 (3:2 cut, 25 fps, recording): the vsync callback, which runs
  at the end of Canon's evfReadOutDoneInterrupt, comes alternately about
  2.5 ms late (38.7 / 41.2 ms).  With no cut window it is steady.
- The handler (FF0F89E8) checks the image paths without waiting
  (FF26B23C, FF3A937C), stops the late ones (FF27315C), and only then
  sets up the next frame (FF26B290).

So, probably: with a cut window Canon's work between two frames is longer
than 4.8 ms, and fits in 9.3 ms.  **Not measured.**  What takes the time
is not known.  Canon's own window has less blanking than the 3:2 cut and
works, so the time goes into what the cut adds, not into the frame.

T3-M102's second round (no frames, then a crash on a 16:9 cut) fits the
start with no picture into the encoder (T3-M103), seen since on the
uncut window; a 16:9 cut has not been recorded at 29.97 otherwise.
crop_rec now refuses only windows over 802 lines at 29.97 (T3-M104).

**T3-M104: wrong.**  With the 802-line 16:9 window allowed at 29.97 the
camera crashed every time, before recording.  The time between frames
does not explain that (T3-M102 had shown the same window idle and fine,
reached from another one without a restart).  Cause not known; crop_rec
refuses all cut windows at 29.97 again.
