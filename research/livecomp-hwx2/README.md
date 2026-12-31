# Hardware-merge lab (LCX8 to LCX18)

Test builds for the EOS M 2.0.2. LCX8 (labs A, B) has run on the camera: results in
`tests/livecomp/LCX8-camera`, LCX9 (lab C) in `LCX9-camera`. LCX10 (lab D)
in `LCX10-camera`, LCX11 in `LCX11-camera`,
LCX12 in `LCX12-camera`, LCX13 in `LCX13-camera`, LCX14 in
`LCX14-camera`, LCX15 in `LCX15-camera`, LCX16 in
`LCX16-camera`, LCX17 in `LCX17-camera`. LCX18 in `LCX18-camera`: it works, and is in the product since LCM72 (`hw-merge.h`).
Background: `modules/livecomp/HARDWARE-MERGE.md` (section 5d summarises this).

## What the old engine job really is

ML's QEMU sources (`contrib/qemu/eos/engine.c`, `prepro_reg_name`) name most
registers of the 43-entry job list LCM30 logged:

| Registers in the job | Name | Role |
| --- | --- | --- |
| C0F08070/74/78 (+260) | UNPACK24 | image a from memory (read connection 0) |
| C0F08060/64 (+274) | DSUNPACK | image b from memory (read connection 1) |
| C0F08000/14/18 (+2A0/2A4) | DARK | combines a and b (dark-frame stage) |
| C0F08104, 0810C, 08394 | DS_SEL, PROC24_ISEL, PROC24_ISEL2 | input selectors |
| C0F0D000-0D0AC | PROC24 and its own packer (0D034/0D038) - our reading | processes the result, output on write connection 1 |

In Live View both inputs are consumed (34 ms instead of 57 ms per band) and
nothing comes out: the input half runs, the output half drops the data. So
the route to change is the *output* half, not Live View's state.

## Route A: DARK -> PACK16 -> write connection 16

There is a second output half. ML's `raw_twk.c` uses it (DSUNPACK -> DEF ->
PACK16 -> connection 16), and a DIGIC 4 dark-frame routine on the ML forum
(topic behind message 130421) uses UNPACK24 + DSUNPACK -> DARK -> PACK16 ->
connection 16: out = a - b + offset. The LCM39 registry shows that Live View
locks none of these parts on the EOS M (0x5001d, 0x5001f, 0x20010).

If DARK gives `clip(a - b + S, 0, L)`, a maximum needs two passes and no
third buffer (K = 16383):

    P   = clip(acc - frame + K, 0, K)   written over the frame
    acc = clip(acc - P + K, 0, K)       = max(acc, frame), exact for all 14-bit values

Live Bulb needs one pass with an inverted accumulator N = K - acc:
`N = N - frame + black`. Dark-frame subtraction is one pass as it is.

Expected time (an estimate from the max job's 57 ms per half frame):
~115 ms per pass, ~230 ms per composite frame, against 1.5 s on the CPU.
With the ~150 ms readout that would allow shutters down to about 0.5 s.

## Route B: the max job on other output channels

LCM9-LCX7 tried output channels 0, 3, 4, 5 and 6. ML's own memcpy channel
0x13 was rejected in LCM13 for a locking reason and never run, although it is
known to work at full speed in Live View (edmac_memcpy, lossless RAW video).
Lab B tries 0x13, 0x14, 0x15, 0x16 and 0x10.

## Running it

1. Copy the lab's `livecomp.mo` over the one in `ML/modules` (keep the old one).
2. Movie mode, fixed ISO, x1, ML FPS override off, Global Draw as you like.
   Point the camera at anything lit; a full battery.
3. Live Composite menu: enable, "HW merge lab" = A. Close the menu, SET.
   It enters x5, waits ~4 s, runs the tests with Live View on, leaves x5,
   repeats them with Live View paused and shows one line with the verdict.
4. The same with "HW merge lab" = B, after A has finished.
5. Copy `DCIM/LIVE/LVHWLAB1.*` and `LVHWLAB2.*` from the card.

If the screen says "reboot", or it hangs for more than 2 minutes, take the
battery out; the LOG up to that point is on the card. Lab B is the riskier
one: in LCM28 a stuck channel with Live View paused needed a reboot.

## Files on the card

- `LVHWLAB1.LOG`: per configuration the registers, result, time, bytes, the
  output where a = b (the offset really applied) and how many of the 21,120
  checked samples equal a-b+S, b-a+S, max, min, a, b, zero, a+b-S (permille;
  1000 = every one). Then the two-pass maximum on whole 32 MB frames.
- `LVHWLAB1.BNL` (Live View on), `.BNP` (paused): output rows 0, 8, 16 and 24
  of every configuration in order, 4 x 9240 bytes each, packed RAW14. The
  inputs are `hwl_value()` in hwx-lab.h.

## Build

    make -C modules/livecomp LC_HWX=1 build/module_complete
    python3 build_tools/test_livecomp_hwlab.py     # simulated pipeline

Clean `modules/livecomp/build` and `modules/build` when switching between this and the product.
`native-max.c` is the copy from `../livecomp-hwx` with the extra channels.

## Lab C (LCX9)

LCX8 answered labs A and B (HARDWARE-MERGE.md 5d); lab C took
about one minute with Live View on and a few seconds paused. Files in
`DCIM/LIVE`: `LVHWLAB3.LOG`, `.BNL` (Live View on), `.BNP` (paused).

LOG columns: `test op` (0 = max, 1 = a+b-2048, 2 = a-b+2048), the start sequence
(`struct hwl_sync` in hwx-lab.h: vds, delay, late, noreset, ccdsel, apply,
quiet, drvlv, mask, slurp, rawtype), `rc us`, bytes written before the reads /
after 5 ms / at the end, `done state aborts vsyncs`, then `dirty` (512-byte
steps that changed, of 578) and `wrong` samples of 21,120. `EXACT` marks a
start that works. BNL/BNP: for every test that wrote something, 8 bytes
("HWBC", test number) and the first two output rows.

## Lab D (LCX10)

HARDWARE-MERGE.md 5f. Its code is in git commit 493bc22, removed since. Everything
is in `DCIM/LIVE/LVHWLAB4.LOG`, including the last screen line, whether Live View
still runs at the end, and the reason if the lab could not start.

- `== Pause 1 ==` etc.: runs of equal results, `from-to jobs rc done ok bytes
  vsync` (us since the watch began; the action starts at ~100000 for a pause,
  ~50000 for a resume, at once for leaving x5), then the changes:
  `us id=value`, id `f.....` = register 0xC0F....., smaller = resource lock.
- `Reg` / `Group` lines: registers at their paused value during one job. Single
  registers are listed only if something was written; `WORKS` = correct output.

## Lab E (LCX11)

Ran as HARDWARE-MERGE.md 5g (code: commit 1882a49). Everything
is in `DCIM/LIVE/LVHWLAB5.LOG`. One line per candidate:
`name (was value): jobs, ok, first ok us, held us, frame ms then next ms`, with
`OPEN` = the route worked while held, `DEAD` = no vsyncs afterwards (then the
next line shows which write revived them). The name is written to the card
before the candidate is tried, so after a freeze the last name is the culprit.

## Lab F (LCX12)

Ran as HARDWARE-MERGE.md 5h (code: commit 539d6b0), log
`DCIM/LIVE/LVHWLAB6.LOG`. Candidate lines are as in lab E. `[7xxx: ok bytes]` =
that word at 0 let something out; `us:bytes` = output at that hold time, `!` =
correct output.

## Lab G (LCX13)

Ran as HARDWARE-MERGE.md 5i (code: commit 9420614), log
`DCIM/LIVE/LVHWLAB7.LOG`. One line per hold, empty = no effect; `[7000=0: ...
OPEN]` = the route worked after that hold while the frame was held.

## Lab H (LCX14)

Ran as HARDWARE-MERGE.md 5i (code: commit 966eee4), log
`DCIM/LIVE/LVHWLAB8.LOG`. `GOOD` = all bytes and row means within 1/6 of the
reference; the lines to look for are `merges exact` and `frames merged with a
good capture`.

## Lab I (LCX15)

Ran as HARDWARE-MERGE.md 5i (code: commit bc5bbb2), log
`DCIM/LIVE/LVHWLAB9.LOG` and the recorded writes in `DCIM/LIVE/LVHWREC.TXT`
(`us register value`). The recorder is `hwx-rec.h`.

## Lab J (LCX16)

Ran as HARDWARE-MERGE.md 5i (code: commit eea4687), log
`DCIM/LIVE/LVHWLA10.LOG`. The line to look for: `100 of 100 frames merged with a
good capture, 100 vsyncs in all`.

## Lab K (LCX17)

Ran (code: commit 5e38d95), log `DCIM/LIVE/LVHWLA11.LOG`. In `LVHWREC.TXT` register 3F000+4*channel = SetEDmac
(value: address), 3F200+4*channel = StartEDmac.

## Lab L (LCX18)

The menu now runs lab L only (HARDWARE-MERGE.md 5i), 3 to 5 minutes, log
`DCIM/LIVE/LVHWLA12.LOG`. In `LVHWREC.TXT` the value of 3F000+4*channel is now the number of the
setup. Lines to look for: `37000 after a reset, open with`, `Pairs in a normal frame`,
`100 of 100 frames merged with a good capture, 100 vsyncs in all`. The composite after the lab
(commit 950c07d) never ran and was replaced by the product code. Simulation:
`build_tools/test_livecomp_hwlab.py`.
