# LCX16 on the camera (2026-12-31, EOS M 2.0.2)

Lab J of `research/livecomp-hwx2` (commit eea4687). LVHWLA10.LOG (3,275 bytes) is on the
test card, SHA-256 347ef7f7b78a3a67f6d9af36844ee7a5e37cb6d2a90c1b4a5d5b9b8e0e17992a.

| In the idle part of a frame | Route | Same frame |
| --- | --- | --- |
| Canon's stop list, job, start list (2 times) | closed, 0 bytes | 8,000 / 7,616 bytes of real data, then nothing; next frame good |
| Clock reset, job, last configuration block (4 page selections), stop and start list | **open** after the reset, closed again after the start | 7,104 to 8,000 bytes |

- The stop list does not open the route, only the clock reset does; the configuration block or
  the start list closes it again.
- Any restart inside the frame gives ~8,000 bytes (less than one row of 9,240) and then
  stalls, with or without the reset. So the settings are right and something Canon
  prepares only once per frame is missing. Assumption: read EDMAC channels that feed
  correction tables (six read channels are locked by Live View), started between stop and start.
- Canon's stop list runs 909 us before our vsync timestamp, its start list 514 us before it.
