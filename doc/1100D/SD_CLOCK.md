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
