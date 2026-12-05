# `edmac_cleanup` and the `mlv_lite` locking critique, for the 1100D

Reviewed 2026-12-05: upstream branch `edmac_cleanup` (18 commits on
top of 142472e95 "1300D: initial support", newest 562c69958) and
`mlv_lite` in this tree.

## How `mlv_lite` copies frames on the 1100D

DIGIC 4 has no lossless compression in ML, so `OUTPUT_COMPRESSION` is
0 and every frame goes through the EDMAC copy path
(`compress_task`, mlv_lite.c ~2700-2830):

1. at recording start `compress_task` calls `edmac_memcpy_res_lock()`:
   Canon's `LockEngineResources` on four resources (write channel 0x4,
   read channel 0x19, connection 6 both ways).  It is released only at
   recording stop.
2. per frame, `edmac_copy_rectangle_cbr_start()` takes
   `edmac_memcpy_sem` (no timeout), registers callbacks, starts the two
   channels and returns.  The write channel's completion interrupt
   (`edmac_cbr_w`) clears `edmac_active` and gives the semaphore back.
3. `process_frame` (LiveView task) checks `edmac_active` at the next
   frame: if the previous copy has not finished, "EDMAC timeout" and
   recording stops (`buffer_full`).

A 720p frame is 854528 bytes; at the measured EDMAC copy speed of
DIGIC 4 cams (hundreds of MB/s) that is 1-2 ms per 40 ms frame.  The
1100D limit is the card (20.5 MB/s, T3-M10), not the copy.

## The critique, checked against the code

- "Resource locks held longer than required": true.  The lock is held
  for the whole recording, not per copy.  Any Canon code that asks for
  the same EDMAC channels or connection 6 during recording waits until
  recording stops.
- "Nested semaphores + EDMAC internal semaphore + resource lock, possible
  deadlock": there is a concrete path.  If one copy never completes
  (no write interrupt: channel stuck, aborted, or a callback lost),
  `edmac_memcpy_sem` is never given.  `process_frame` stops the
  recording, but `compress_task` is then blocked forever in the next
  `take_semaphore(edmac_memcpy_sem, 0)`, so it never reads the stop
  message, never calls `edmac_memcpy_res_unlock()`, and the EDMAC
  resources stay locked until power-off.  Canon tasks that need them
  then hang too: a hard lock.
- Also: no `AbortEDmac` on the timeout path, so a stuck channel stays
  programmed.

T3-M10 recorded three clips on the 1100D without a hang, so the path
above is not hit in normal use here, but nothing protects against it.

## What `edmac_cleanup` changes

- EDMAC code merged into `edmac.c`; channels per cam in
  `platform/*/edmac_per_cam.h` (1100D: read 0x19, write 0x4, the same
  as now); copy code chosen per cam (`CONFIG_EDMAC_COPY_RECT_V0` for
  the 1100D and 600D: the existing DIGIC 4/5 code).
- `mlv_lite` uses the blocking `copy_rectangle()`: start, wait for the
  read-done semaphore with a 1 s timeout, unregister callbacks, give
  `edmac_memcpy_sem`.  This removes the forever-wait above: the
  semaphore is always given back, so `compress_task` keeps running and
  can release the resource lock.
- Not changed: the resource lock is still held for the whole recording;
  on timeout the channels are still not aborted (the next copy
  reprograms a channel that may still be running).
- Speed on the 1100D: none expected.  `compress_task` handled one copy
  at a time already (the next copy waited on the semaphore), and the
  copy is not the bottleneck.  The branch's speed claims concern other
  copy variants (V1-V3, newer DIGICs).
- Side effects in the branch: `mlv_rec`, `edmac`, `selftest` modules
  dropped from several `modules.included`; the `edmac_memcpy` API
  renamed (modules using it need rebuilding).

The branch is not merged upstream; the author asks for tests on real
cams.  The 1100D (V0, like the 600D) could be one of them.

## Recommendation

- Don't write a new raw video module for the 1100D now: the limits
  here are card speed and memory, which a new module would not change.
- Fix the two real issues in `mlv_lite` instead (small, testable):
  1. timeout on the per-frame copy wait, `AbortEDmac` on both
     channels on timeout, and always reach the unlock at stop (what
     `edmac_cleanup` does, plus the abort);
  2. take the EDMAC resource lock per copy, or check in the ROM which
     Canon code uses channels 0x4/0x19 and connection 6 during movie
     recording on the 1100D before deciding it can stay held.
- Rebase onto `edmac_cleanup` once it is merged upstream rather than
  carry it here.
- Separate issue found the same day: `mlv_lite` keeps all shoot memory
  and the SRM buffer allocated while idle with RAW video on; that is
  the main suspect for the permanent "Busy...Please wait." (T3-M12).
