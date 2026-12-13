# Canon's lossless raw decoder on the 1100D

For MLV Play (and pic_view) to show lossless clips.  Found 2026-12-13
in ROM1 (1.0.5); not yet run on a camera (tests/T3-M83.md).

## The path

`RawDecodePath`, **FF2F9F74** (r0 = args): one blocking call.  It locks
its engine resources, programs them, starts the write EDMAC, RABBIT,
JPCORE and the read EDMAC, waits for the write to finish (1 s timeout),
stops, unlocks and returns 0 or the error flags.  No caller found in
ROM1: apparently unused by this camera's firmware.

args: `{ memSuite * src; void * dst; uint32_t size; uint8_t index; }`
(src read by the EDMAC; size of the compressed data, written to
C0E00024 for JPCORE (Canon's log beside another caller, FF305784:
"DEC add:0x%lX size:%ld"); index = table entry, 0 = full raw).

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

## Frame size

The main list is fixed: `C0F13068 = 0C9B12DF` (4832 x 3228) and write
EDMAC 3 as three vertical slices (xn 2, xa 2828, xb 2800, 8456 bytes a
line = 4832 x 14 / 8).  ML passes a RAM copy of the list with
C0F13068 = (h-1, w-1), C0F04310 = (h-1, w*14/8) and the other geometry
registers of channel 3 zero, by swapping the table's list pointer for
the call.  The read EDMAC registers are left as Canon's (longer than
any frame).

Output: 14-bit packed raw, the layout of an uncompressed MLV frame.

## Guesses, to be shown by the camera test

- Which JPCORE setup the path needs: the data's size, and C0E00008 = 2
  as in Canon's other user of this mode (FF302498, which gives no size).
  T3-M85 tries the combinations; C0E00008 goes in through a copy of the
  start list.
- Nothing in playback holds the lock list (a held resource would block
  in LockEngineResources: a hang; in LiveView the encoder test T3-M16
  hung that way).
- A stream with 4 components (our encoder's) and a SOF3 height below
  the coded lines (716 of 764) decodes.

## In ML

`modules/silent/lossless.c`, `rawdec_1100d`: checks SOF3 size and the
table, logs to `ML/LOGS/DECODE.LOG` (first 10 frames and any failure),
gives up until restart after one failure.

lossless.c is compiled into `silent.mo`, `mlv_lite.mo` and `lltest.mo`.
Modules load in alphabetical order and the first definition of a name
wins, so MLV Play and silent pictures run **mlv_lite's** copy when it is
loaded: rebuild and install both after any change (T3-M83 failed on an
old copy in mlv_lite).

Before the call ML checks the seven locks in Canon's resource table and
logs "resource taken" instead of waiting.

## Seen on the camera

- T3-M84, T3-M85: the path runs and returns cleanly; JPCORE gives error 4
  after 1-2 ms, with the data's address or its size as the third argument.
- After the call no JPCORE register may be read (Canon has switched it
  off): the camera hangs (T3-M85).
- The decoder's own messages (classes 0x16) are in Canon's DebugMsg
  buffer once `dm_set_store_level(0x16, 0)` is set; `call("dumpf")` saves
  it to the card.
