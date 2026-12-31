# LCX15 on the camera (2026-12-31, EOS M 2.0.2)

Lab I of `research/livecomp-hwx2` (commit bc5bbb2). On the test card: LVHWLAB9.LOG (2,214
bytes, SHA-256 3f6d1fb45acd864a1e3374ae6b7d6630565c42cbe3fe07bf33c5291151f2f6ce) and
LVHWREC.TXT (4,780 writes, SHA-256
5d16d518563a7d53a0114ca02d807973d4021c7ab5b2e6d0ea341f9ff7a2adfa).

- Clock bit 1 off for ~0 us already opens the route and loses the RAW data.
- Reset, then all 3,518 recorded writes of resume: 7,616 bytes of real picture data, then
  nothing. The other ways were not tried: the light in the room had changed since the
  reference, and the lab took the recovered picture for a wrong one.
- 38 registers changed without a recorded write (clocks 1000, 1004, 1024, pages 02, 04, 09,
  0B, EDMAC): Canon also writes in a way the hooks do not see.

## What the recording shows: Canon restarts the pipeline at every vsync

At each vsync (LVHWREC.TXT, e.g. 2878866 us) twelve writes stop it:

    37450=80000000 8d68=80000000 8d5c=0 8130=80000000 37a60=80000000 37b7c=80000000
    83b0=0 8180=80000000 37ab8=80000000 8020=80000000 37270=80000000 8090=80000000

and 400 us later these start it again:

    8180=0 820c=50f0000 8208=11 81b8=0 81bc=54 8654=1 8650=0 8200=0 81a0=1 81a0=0 8208=10
    8208=0 37270=1 8020=1 37ab8=1 8180=1 83b0=1 37b7c=1 37a60=1 8130=1 8d5c=1 8d68=1
    37450=1 8090=1

LCX2 saw 8 KB of merge output at every vsync: about what passes in 400 us. So the merge route
is probably open whenever these units are stopped. LCX9 had stopped only 4 of them
(8020, 8090, 8130, 8180) and 8540.
