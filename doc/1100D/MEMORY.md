# T1: more RAM for the ML core on the 1100D

Goal: room for a larger `autoexec.bin` (code + data + bss), today
limited to 512 kB with 26 kB left (MISSING_FEATURES.md section 0).

Status of each fact: **ROM** (read from ROM1.BIN code or Canon's own
debug printouts), **dump** (read from RAM4.BIN), **hypothesis**.

Sources: `..\1100D_extras\ROM1.BIN` (main firmware, mapped at
0xFF000000), `RAM4.BIN` (128 MB physical RAM, mirrored twice in the
256 MB file), and our 1100D build of `lvgl_ui` (`magiclantern` ELF,
whose symbols match the dump).

Dump conditions (from ML's variables in the dump): `lv` = 0,
`shooting_mode` = 3 (M).  The LiveView buffers still hold power-on
contents, so **LiveView had not run since power-on**: boot, ML menu,
dump.  ML had `lvgl_ui` loaded (its allocations are in the dump).


## 1. RAM map (physical addresses)

| range | size | what | status |
|---|---|---|---|
| 0x00001900-0x000164D0 | 84 kB | DryOS data | ROM (debug print at FF015600) |
| 0x000164D0-0x0007E474 | 416 kB | DryOS bss | ROM |
| 0x0007E474-0x00103958 | 533 kB | DryOS heap (`malloc`) | ROM |
| 0x00103958-0x0010AC00 | 29 kB | DryOS system objects | ROM |
| 0x0010AC00-0x0020EC00 | 1040 kB | DryOS system memory (task stacks etc.) | ROM |
| 0x0020EC00-0x00210000 | 5 kB | error / exception stacks | ROM |
| 0x00210000-0x00212000 | 8 kB | file system cache: 2 x 8 sector buffers of 512 bytes | ROM (FF1F24FC), dump |
| 0x00212000-0x00218000 | 24 kB | gap (no reference found) | ROM, dump |
| 0x00218000-0x00318000 | 1 MB | file system cache: 2 x 8 cluster buffers of 64 kB | ROM (FF1F24FC), dump |
| **0x00318000-0x00350000** | **224 kB** | **no user found: free** | ROM, dump; to confirm on camera (T3-M01) |
| 0x00350000-0x003D0000 | 512 kB | DbgMgr log buffer (Canon's debug message ring buffer): FF06C6B8(0x1F, 0x350000, 0x80000, 0x40000) in CreateTaskMain, FF06C6B8 asserts with "DbgMgr\DbgMgr.c"; header "KUWA" | ROM, dump |
| 0x003D0000-0x00C80000 | 8.7 MB | AllocateMemory pool (Canon's end 0xD00000, ML moves it to 0xC80000) | ROM (FF0123E4) |
| 0x00C80100-0x00D00000 | 512 kB | ML core (`RESTARTSTART`), ends 0xCF9A00 today | build |
| 0x00D00000-... | | RscMgr "Common" map, packed with no gaps: | ROM (debug print at FF0D85E0) |
| 0x00D00000-0x00EF7000 | 2012 kB | FILE_HEADER (Canon heap "PackHeap") | ROM, dump |
| 0x00EF7000-0x00FF7000 | 1 MB | BMPVRAM1, BMPVRAM2 | ROM |
| 0x00FF7000-0x01290580 | 2.6 MB | ENGINE_MIRROR, DEVELOP_WORK, VSHADING_COMP_WORK, FENCING_WORK, DARKCUR_COMP_WORK, CAPTURE_WORK1/2, LV_WB, LV_HIST, LV_ANGEL, LV_FENCING, LV_MARGE_PDEFDATA1/2, LV_MARGE_CROP/ZOOM, DCFNO, LV_FACEYUV | ROM |
| 0x012C1650-0x01EF1650 | 12.2 MB | IMGVRAM1-3 (LiveView YUV buffers: 0x412C8E50 etc. in consts.h) | ROM |
| 0x01EF1650-0x02AF1650 | 12 MB | IMGPLAY_WORK, IMGPLAY_WORK2 | ROM |
| 0x02AF1650-0x02E00000 | 3 MB | EXMEM3-2_AREA | ROM |
| 0x02E00000-0x05E00000 | 48 MB | MEMORY_MGR (exmem: ML's `shoot_malloc`; NR / DP modes reuse it) | ROM |
| 0x05E00000-... | | EXMEM3_AREA, AVERAGE_WORK_TOP / BOTTOM | ROM |

### Canon's AllocateMemory pool in the dump

Pool header at 0x3D0000 (allocator FF07096C; `[0x24]` size, `[0x28]`
free + 0x10, `[0x2C]` largest free block).  Walked block by block:

- 8.7 MB total, 444 kB free in 294 blocks, largest free 142 kB;
- ML's own share (ML's `memcheck_entries` table in the dump):
  **one 506 kB block, `zebra.c:1058` = the BMP VRAM mirror
  (`bvram_mirror_init`)**.  Modules went to `shoot_malloc` (170 kB),
  small things to `malloc` (70 kB);
- so Canon held about 7.8 MB, with ~950 kB free if ML's mirror is not
  counted.  The pool keeps no low-water mark: Canon's peak in LiveView,
  movie recording, burst or playback is unknown.

### FILE_HEADER / PackHeap (0xD00000)

Same allocator format as AllocateMemory.  In the dump: 2012 kB, 16 kB
used, largest free 2008 kB.  Name and purpose suggest headers (EXIF,
thumbnail) of files being written; peak during a burst unknown.


## 2. "Untouched since power-on" detector

Never-written DRAM on this camera has a fixed signature: at 1 kB
granularity, each aligned 16 kB block reads 4 kB nearly zero, 8 kB
noise, 4 kB nearly zero.  Checked on high RAM (0x7F00000) and on a free
block inside Canon's pool.  Any write breaks the signature, so a dump
shows which RAM was never used since power-on.  A boot-only dump
under-reports use: caches and buffers look untouched until needed.

Untouched in this dump, low 13 MB:

| range | size | where |
|---|---|---|
| 0x00198000-0x0020C000 | 464 kB | DryOS system memory (unused part now) |
| 0x00210000-0x00298000 | 544 kB | file system cache buffers not used yet: **not free** |
| **0x00318000-0x00350000** | **224 kB** | **free (section 3)** |
| 0x0037C000-0x003D0000 | 320 kB | DbgMgr log buffer, not filled yet |
| 0x00CFC000-0x00EF4000 | 2016 kB | end of ML's area (expected) + FILE_HEADER |

Tool: scratch scripts `untouched.py`, `map2.py` (to move into
`tools/1100d/` when they stabilise).


## 3. Who uses 0x210000-0x3D0000

DryOS stops at 0x210000; the rest is used at fixed addresses.
Ghidra script `tools/1100d/ghidra_scripts/RefsInRange.java` lists every
ROM constant in a range (outputs in `..H0D_ghidra
efs_*.txt`).
Almost all hits are not addresses (16-bit event code pairs, ASCII,
float constants, sizes).  The real users:

- **File system cache**, FF1F24FC: loops twice, each time 8 sector
  buffers of 0x200 from the address in DryOS data 0x1A5C (0x40210000,
  +0x1000 per loop) and 8 cluster buffers of 0x10000 from 0x1A60
  (0x40218000, +0x80000 per loop).  Counts and sizes are constants:
  the cache always ends at **0x318000**.  Descriptors (0x44 bytes) in
  DryOS bss from 0x2CBC4.  The dump confirms: 0x298000 holds the card's
  volume label "EOS_DIGITAL" (directory data).
- **DbgMgr**, CreateTaskMain: `FF06C6B8(0x1F, 0x350000, 0x80000,
  0x40000)`; base `mov r1, #0x350000` at FF01246C, size `mov r2,
  #0x80000` at FF012468, split `mov r3, #0x40000` at FF012464.  The
  buffer starts with a header (magic "KUWA" 0x4157554B, FF1EC430) that
  stores the sizes; FF1ECFE0 re-attaches to an existing buffer only if
  magic and sizes match (the log survives a warm restart, as a crash
  log).  So DbgMgr works from its arguments; a new size just starts a
  fresh log.  No other ROM code uses an address in 0x350000-0x3D0000
  (the 0x370000 at FF0127B8 / FF01ABD4 is a size: "Tune" data copy).
- **Bootloader** (0xFFFF5F6C) uses 0x300000-0x3A0000 values; it runs
  before the main firmware and before ML copies itself, so it doesn't
  matter after boot.

0x318000-0x350000: no ROM constant, no pointer into it anywhere in RAM
(the few hits are a fixed-point table at 0x5C74, image data, ASCII),
never written since power-on.


## 4. Candidates

| | where | gain | risk / unknown |
|---|---|---|---|
| **E** | **0x318000-0x350000 free + DbgMgr moved to the top and shrunk** (e.g. base 0x3B0000, size 0x20000, split 0x10000) | **608 kB contiguous, 0x318000-0x3B0000**, outside every Canon pool | two more instruction patches in CreateTaskMain, which `boot-d45-am.c` already relocates and patches; Canon's debug log shrinks from 512 to 128 kB; 0x318000-0x350000 still to confirm after full use (T3-M01) |
| B | FILE_HEADER 2 MB, 16 kB used | large | it has a purpose; shrinking it means patching the RscMgr layout, Canon's peak use (burst) unknown |
| C | AllocateMemory end 0xC80000 -> 0xC70000, as 550D / 600D | +64 kB, code exists | Canon's peak unknown |

With E, two layouts:

1. ML core at `RESTARTSTART = 0x318100` (up to ~600 kB for code + data
   + bss, today 498 kB), AllocateMemory back to Canon's own end
   0xD00000 (Canon +512 kB).
2. Core stays at 0xC80100 (512 kB), and E holds ML's BMP mirror
   (506 kB, today taken from Canon's pool, `zebra.c:1058`): Canon's
   pool gets 506 kB back, the core keeps 26 kB.

Layout 1 solves T1 (room for the disabled features) and gives Canon
more memory than today.


## 5. T3-M01 result (2026-12-04)

Second dump (`1100D_extrasfter`), same ML build, after LiveView,
captures, movie, playback.  ROM1 differs only at 0xFFA26000-0xFFA29000
(Canon's settings in flash).  The power-on pattern differed this time:
4 kB zero, 8 kB 0xFF, 4 kB zero (DRAM power-on contents vary between
power cycles); `tools/1100d/untouched.py` accepts both.

- **0x318000-0x350000 still never written.**  Gate passed.
- LiveView buffers and 784 kB of FILE_HEADER (0xD00000-0xDC4000) were
  written: the session did exercise capture and LiveView.  FILE_HEADER
  (candidate B) does get used.
- The DbgMgr buffer is now fully written (a log, as expected).
- The file system cache's 64 kB buffers 0x218000-0x298000 still look
  unused: the card driver probably only uses the first set for SD.
  Not a candidate: the ROM sets them up and could use them.


## 5b. T3-M02 run 1 (2026-12-04): DbgMgr not moved

`1100D_extras\T3-M02\RAMGUARD.LOG`: "DbgMgr at 3B0000: NO", the header
still at 0x350000 with the original sizes ([3] = 0x3FF80 = 0x80000 -
0x40000 - 0x80).  So ramguard guarded only 0x318000-0x350000 (224 kB,
every block still never written at start-up), and 0 pages changed in
3 minutes of LiveView, photos and a change to CA mode.

Cause: `init_task_patched` runs the relocated CreateTaskMain only up to
the AllocateMemory init (FF0123EC) and then branches back to the ROM.
The DbgMgr movs (FF012464) come after that, so the patched copy was
never run.  Fix: when the DbgMgr patch applies, go back to the ROM at
the DbgMgr call (FF012474, `ROM_DBGMGR_INIT`) instead.  The extra
relocated stretch FF0123EC-FF012470 is BLs (fixed up by reloc), movs, a
strd and four pc-relative loads from FF012608-FF012618; reloc() leaves
those literals as they are (simulated on ROM1: the only words it
rewrites in the pool are strings at FF012554, FF0125E8, FF0125F0 and
FF0126A8, which the relocated stretch does not read).  2 of the 16
fixup slots are used, as before.

Err 01 (lens communication) appeared once, at 19:58:58, on the first
shot in CA mode with the flash: Canon's `log000.log` (same folder) has
`[SHTC] iso:0x60,tv:0x68,av:0x0,tp:157,po:0` for that capture (the
previous shot had `av:0x30, po:153`): the camera already had no lens
aperture before the exposure.  Canon raised the error 2 s after the
capture ended.  Nothing ML-related appears in the log; the only ML
difference from T3-M01 was ramguard writing 0x318000-0x350000, RAM the
dumps show the firmware never uses.  Not attributed to ML; recheck if
it comes back (Canon writes `log000.log` to the card on every error).

## 5c. T3-M02 run 2 (2026-12-04, logs in `1100D_extras\T3-M03\`): passed

- `RAMGUARD.LOG`: "DbgMgr at 3B0000: yes" (magic KUWA, [3] = 0xFF80,
  [0x12] = 0x10000), nothing at 0x350000; 608 kB guarded, 0 pages
  skipped, **0 pages changed** in 6 min 12 s: LiveView, photos, modes
  0/3/12/13/19/20, Canon menus, a movie recording, movie playback.
- The RAM dump taken at the end agrees on its own: every word of
  0x318000-0x3B0000 still holds the pattern; the new DbgMgr buffer
  holds 1558 log lines; the AllocateMemory header at 0x3D0000 is
  intact (size 0x8B0000 = the patched 0x3D0000-0xC80000).
- No Err 01 (no new `log000.log`).
- Early boot: in the first dump (no ML there), the only written blocks
  in 0x350000-0x3D0000 were the start of each half of the DbgMgr
  buffer (0x350000-0x37A000, 0x390000); everything else was still in
  its power-on state.  So nothing but DbgMgr writes there, from power-on
  on: ML can be copied there at autoexec time, before Canon's start-up.

## 5d. T3-M04 (2026-12-04, dumps in `1100D_extras\T3-M04\`): layout 1 passed

The camera booted with the core at 0x318100 and was used as in T3-M01;
dump at the end:
- the core's text + rodata in RAM (0x318100-0x378610, 394 kB) match
  `build\magiclantern.bin` byte for byte: nothing wrote over ML;
- AllocateMemory header at 0x3D0000: size 0x930000 (Canon's own
  0x3D0000-0xD00000), 723 kB free, largest free block 110 kB (T3-M01:
  444 kB free in a 0x8B0000 pool);
- DbgMgr header at 0x3B0000 (KUWA, 0xFF80, 0x10000);
- 0x394000-0x3B0000, above the core's bss, still in its power-on state.

T1 is done: the core has 0x97F00 bytes (608 kB) instead of 512 kB, and
123 kB of it free.

## 6. Next

1. Done (5d).  Layout 1: `RESTARTSTART = 0x318100`
   (platform Makefile), `ML_RESERVED_END = 0x3B0000` (consts.h);
   `boot-d45-am.c` leaves AllocateMemory at Canon's 0x3D0000-0xD00000
   and sets `ml_reserved_mem = 0x97F00`, and refuses to boot if the
   DbgMgr move can't be applied (ML would sit in Canon's log buffer).
   The core takes 0x318100-0x391B00 (487 kB): 123 kB free for T3/T4.
   `ramguard` refuses to start when the core is in its range.
   Pass: boots, ML and Canon work after full use, and the dump shows
   the core's text/rodata identical to `magiclantern.bin`, pool size
   0x930000, DbgMgr at 0x3B0000.
2. Then T1b (BMP mirror) and T3/T4 with the freed room.
