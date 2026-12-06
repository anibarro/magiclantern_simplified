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

## Hypothesis

The encoder's tap (RABBIT_ENC) and LiveView's first pass (FSTPAS) both
take the output of the active PROC24 chain, and route 0x12 claims it
(the uncorrected data RABBIT gets, T3-M20, is what PROC24 passes on).
If so, a picture could survive if LiveView's pass took the other
chain, fed from the same sensor input, while the encoder keeps the
first one.  Not shown yet: which register selects FSTPAS's chain, and
whether two chains can run from one input at once.

## Next (offline first)

1. The LVx1 / LVx5 path functions: what they program for FSTPAS /
   SNDPAS and the C0F08510 block, and how x5 differs from 1x.
2. The register behind `VALA/STOPA_REGIDn` (a select-then-read monitor
   is likely): find the code of the test shell command that prints it.
3. Only then a diagnostic camera run (lltest, RAW video off, x5):
   during continuous compression, read the monitor and test a selector
   setting at a time, logging whether the LiveView buffer is pink
   (T3-M27 test) and whether the compressed frames stay valid.
