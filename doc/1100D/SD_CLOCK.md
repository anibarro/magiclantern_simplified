# SD card speed on the 1100D: `sd_clock` vs the EOS M options

Question (2026-12-05): `sd_clock` on the 1100D has one setting (SD
frequency 48 / 72 / 96 MHz) while on the EOS M it has SD Frequency
(160 / 192 / 240 MHz), Access Mode (SDR50 / SDR104) and "Show CID
info".  Can the 1100D get those?

## What the module does on each camera

- DIGIC 5 (EOS M, 100D, 650D, 700D, 6D, 70D, 5D3): the cards run in
  UHS-I mode.  The module hooks Canon's SD driver (`sd_setup_mode`,
  `sd_set_function`, `sdWriteBlk` / `sdReadBlk`), forces SDR104 instead
  of SDR50, writes its own SD controller timing registers
  (0xC0400600...) and re-initialises the card with
  `SD_ReConfiguration`.  160-240 MHz are UHS-I SDR104 bus clocks.
- DIGIC 4 (1100D, 60D; `sd_pll.c`): no hooks.  It reprograms what is
  believed to be the SD clock divider at 0xC04000BC (stock 0x54FC8,
  48 MHz) to 72 or 96 MHz, at module load.

## The 1100D SD driver (ROM1, strings 0xFF4C4000-0xFF4CA0C4)

- Bus modes it knows: "Set Normal-Speed Mode( 24MHz )", "Set
  Hi-Speed Mode( 48MHz )", MMC 16/24/48 MHz.  High Speed is switched
  on with CMD6 (`sdSwitchFunction`, "Support Hi Speed Mode").
- No UHS-I: no CMD11 (1.8 V switch), no SDR50/SDR104/DDR50 strings, no
  tuning (CMD19), no `sd_setup_mode`-style mode table.  The D5 hooks
  have nothing to attach to, and UHS-I also needs 1.8 V signalling
  hardware that a 2011 DIGIC 4 body is not known to have (Canon lists
  the 1100D as SD/SDHC/SDXC, not UHS-I).
- So the EOS M's Access Mode and 160-240 MHz choices cannot exist on
  the 1100D.  Its card bus is 4-bit, 3.3 V, High Speed: 48 MHz stock
  = 24 MB/s theoretical; T3-M10 measured 20.49 MB/s.  72 MHz and
  96 MHz (36 / 48 MB/s theoretical) are already beyond the SD spec for
  that mode, which is what `sd_pll.c` offers.

Addresses (1100D 1.0.5), found from the driver's strings:

| function | address | notes |
|---|---|---|
| `SD_ReConfiguration` | 0xFF4C76E4 | takes the driver semaphore, soft reset + `sdIdentifyDrive`, gives it back; Canon calls it from `sdWriteBlk` / `sdReadBlk` / erase error recovery |
| internal reconfiguration | 0xFF4C7428 | |
| `sdIdentifyDrive` | 0xFF4C6EA0 | calls `sdSendCID` |
| `sdSendCID` | 0xFF4C6200 | body continues at 0xFF4C6388 |
| SD clock select | 0xFF4CB144 | (dev, mode): mode 1/2/3 = 16/24/48 MHz bits 0x03000000 of 0xC0400004, gate bit 0x10000000 of 0xC0400008 |

- Canon's clock select never writes 0xC04000BC (no literal of it in
  ROM1), so a 72/96 MHz setting survives Canon's own error recovery
  (`SD_ReConfiguration`).  That also means Canon's retries run at the
  overclocked speed: a card that fails at 96 MHz keeps failing.

## What can be added on the 1100D

1. "Show CID info" (card maker, name, revision, serial, date): the
   1100D `sdSendCID` holds the CID in r4-r7 exactly as the D5
   `GetCID()` hook expects (r5 = MID/OID/PNM1, r4 = PNM2, r6 = PRV/PSN,
   r7 = PSN/MDT/CRC; same bit decode as Canon's own debug print).
   Hook point 0xFF4C63D8 (`lsr r9, r5, #24`, not PC-relative; the
   debug call just before it keeps r4-r7).  The CID is read only at
   card init, before ML runs, so the D5 code calls `SD_ReConfiguration`
   after installing the hook; on the 1100D that would be 0xFF4C76E4.
   Cost: one camera test.  Benefit: identifies the card, nothing more.
2. Show the clock actually in use (read back 0xC04000BC and the 0xC0400004
   select bits) next to the setting.
3. More clock steps.  The divider theory in `sd_pll.c` (bits 15:12 of
   0xC04000BC, 288 MHz / n) gives 57.6 MHz (0x50FC8) between 48 and 72;
   144 MHz (0x44FC8) is reported not to work.  Untested guesses: each
   needs card tests.
4. Measuring: the `bench` module ships on the 1100D (Debug >
   Benchmarks > card benchmark).  Running it at 48, 72 and 96 MHz on
   the user's card would show what the clock buys for `mlv_lite`
   (720p needs 21.4 MB/s, just above the 20.5 MB/s measured at 48 MHz).

Not done yet: none of 1-3 is implemented; they wait for a decision
(card safety is the user's call: overclocking carries a small risk of
lost data).

## Write path and speed (2026-12-05)

`sdWriteBlk` (0xFF4C8830) splits every write into chunks of at most
0x1000 blocks (2 MB) and sends each with `sdDMAWriteBlk` (0xFF4C8540).
Per chunk:
- SD clock gate on (0xC0400008 |= 0x10000008), card LED on;
- DMA set up (byte count = blocks * 512, a 32-bit register), CMD25
  (multi-block write) with the block count in controller register
  +0x7C;
- wait for the transfer on a semaphore, 5 s timeout (driver settings
  +0x18 = 0x1388 ms);
- CMD13 polled until the card is ready for data again (`sdSendStatus`
  0xFF4C4B04, i.e. until it has finished programming);
- clock gate off, LED off.
No pre-erase (no ACMD23 in the driver), no UHS, 4-bit bus.

The two measurements so far fit a fixed cost per 2 MB chunk that does
not depend on the bus clock:

| clock | bus rate | measured | transfer of 2 MiB | time per chunk | fixed part |
|---|---|---|---|---|---|
| 48 MHz | 24.0 MB/s | 20.49 MB/s (T3-M10) | 87 ms | 98 ms | ~10 ms |
| 96 MHz | 48.0 MB/s | 35.99 MB/s (T3-M11) | 44 ms | 56 ms | ~12 ms |

(MB/s as `mlv_lite` prints it, 2^20 bytes.)  The fixed part is mostly
the card finishing its programming after each CMD25, plus command
overhead.  Larger chunks would spread it: with 8 MB chunks the model
gives ~43 MB/s at 96 MHz (now 36) and ~22 MB/s at 48 MHz (now 20.5).

The cap is two instructions: 0xFF4C891C `cmp r5, #0x1000` (e3550a01)
and 0xFF4C8924 `movge r6, #0x1000` (a3a06a01); 8 MB would be e3550901
and a3a06901, patchable with ML's cache patches (`apply_patches`).
Reads (`sdReadBlk` 0xFF4C8A1C, DMA read 0xFF4C773C) have the same cap.

Not done, because of the risk: nothing in the ROM shows that the
controller's block count register (+0x7C) holds more than 0x1000.  If
it were 13 bits wide, 0x4000 would become 0, which on many SD
controllers means an open-ended transfer: blocks written past the end
of the file, i.e. a damaged file system.  A safe test needs a spare
card (or a full backup), a scratch file written in one call with a
known pattern, read back and compared, at 2 MB and 8 MB chunks.

Card name: `sdSendCID` keeps only the product name (5 characters at
0x155B0, "LX128" on the user's card); shown in sd_clock since T3-M13.

### Measured (T3-M13, 96 MHz, LX128 card)

Write chunk test, 64 MB in four 16 MB `FIO_WriteFile` calls: Canon's
2 MB chunks 30.5 MB/s, 8 MB chunks (patched cap) 37.1 MB/s, +21%; both
read back with 0 bad words.  The saving is ~16.5 ms per chunk avoided,
a bit more than the ~10-12 ms estimate.  The test code (patch, write,
read-back) is kept outside the tree in `1100D_extras\T3-M13\sd_pll.full.c`.

### Write chunk option (T3-M14)

Prefs > SD frequency > Q > "Write chunk": 2 MB (Canon) or 8 MB, applied
at start-up only (the cap is two instructions; patching them while a
write runs could pair the old compare with the new size).  1280x720
14-bit RAW at 25 fps: 215 frames before the buffer filled with 2 MB
chunks, 533 with 8 MB (~36.4 MB/s sustained).  Canon's MOV and CR2/JPG
written with 8 MB chunks are intact.

## Above 96 MHz? (2026-12-10)

Not tried on this camera.  From the author of the method (wavesoft,
github.com/reticulatedpines/magiclantern_simplified/pull/291):

- 0xC04000BC = 0x3CFC8 + k * 0x1000, clock = 1152 / k MHz.  Used: k = 24
  (48), 16 (72), 12 (96), 8 (144).
- 144 MHz hung the SD driver with the author's card (600D) and failed for
  a second tester (T3i, Lexar Silver Plus 256 GB).  Both were good at 96.
- "Off-grid words can hard-hang the camera"; which ones were tried is not
  said.  sd_pll.c's other reading of the bits has no steps between 96 and
  144 at all.

If the formula holds between the tested values, for 8 MB chunks, with the
time per chunk that is not bus transfer (41 ms, T3-M13) unchanged:

| k | word | MHz | MB/s (2^20), estimate |
|---|---|---|---|
| 12 | 0x48FC8 | 96 | 37.1 (measured) |
| 11 | 0x47FC8 | 104.7 | 39.9 |
| 10 | 0x46FC8 | 115.2 | 42.8 |
| 9 | 0x45FC8 | 128 | 46.5 |
| 8 | 0x44FC8 | 144 | 50.8 (reported to fail) |

The rated speed of a UHS-I card needs 1.8 V signalling, which Canon's
driver here cannot switch to; at 3.3 V the card is only specified to
50 MHz, so a faster card does not mean a higher limit.

A test needs a spare card with nothing on it, the clock tried for one
power-on only (never stored, so a hang ends with the battery out), and
large files written and read back, also at 48 MHz, before any use.
