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
