# Canon's lossless raw decoder on the 1100D

MLV Play and pic_view show lossless clips with it (`modules/silent/
lossless.c`, `rawdec_1100d`).  Found in ROM1 (1.0.5); seen working on the
camera in T3-M86: every one of 1352800 pixels of a 1424x950 frame equal
to a decode on a computer, about 15 ms a frame.

## The path

`RawDecodePath`, **FF2F9F74** (r0 = args): one blocking call.  It locks
its engine resources, programs them, starts the write EDMAC, RABBIT,
JPCORE and the read EDMAC, waits for the write to finish (1 s timeout),
stops, unlocks and returns 0, or JPCORE's error.  No caller found in
ROM1: apparently unused by this camera's firmware.

args: `{ memSuite * src; void * dst; uint32_t size; uint8_t index; }`
(src read by the EDMAC; size of the compressed data, to C0E00024, as
Canon's log beside another caller says, FF305784: "DEC add:0x%lX
size:%ld"; index = table entry, 0 = full raw).

Table at RAM 0x766D4, 20 bytes per entry, filled by `sdsActivate`
(FF0946F0..) through FF2F9E54 from FF209314's lists: +0 main list, +4
start list, +8 (empty), +C stop list, +0x10 resource lock.

| | entry 0 |
|---|---|
| lock list FF5BCCCC (7) | 10002 3 30005 20000 5001b a0000 90000 |
| main list | FF5BCCE8 |
| start / stop lists | FF5BCDF8 / FF5BCE20 |
| read EDMAC | channel 0xA (C0F04A00), connection 5 |
| write EDMAC | channel 3 (C0F04300), connection 0 |

## What ML changes

ML passes RAM copies of two lists by swapping the table's pointers for
the call:

- main list: the frame size is fixed, `C0F13068 = 0C9B12DF` (4832 x
  3228), written by EDMAC 3 as three vertical slices (8456 bytes a line).
  ML sets C0F13068 = (h-1, w-1), C0F04310 = (h-1, w*14/8) and the other
  geometry registers of channel 3 to zero.
- start list: `C0E00008 = 2` added.  Canon's other user of this JPCORE
  mode (FF302498) writes it; this path does not, and JPCORE then ends
  with error 4 after 1 ms (T3-M84..M86).

Output: 14-bit packed raw, the layout of an uncompressed MLV frame.

## Traps

- After the call no JPCORE register may be read (Canon has switched it
  off): the camera hangs (T3-M85).
- LockEngineResources waits forever for a held resource, so ML reads
  Canon's resource table first and gives up instead.
- lossless.c is compiled into `silent.mo`, `mlv_lite.mo` and
  `lltest.mo`.  Modules load in alphabetical order and the first
  definition of a name wins, so MLV Play and pic_view run **mlv_lite's**
  copy when it is loaded: rebuild and install both (T3-M83 failed on an
  old copy).
- The decoder reports through DebugMsg class 0x16, filtered by default:
  `dm_set_store_level(0x16, 0)` before, `call("dumpf")` after.
