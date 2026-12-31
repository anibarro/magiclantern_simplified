# LCX17 on the camera (2026-12-31, EOS M 2.0.2)

Lab K of `research/livecomp-hwx2` (commit 5e38d95). On the test card: LVHWLA11.LOG (6,659 bytes,
SHA-256 c36af5aad3f7dfd2d7236497ca4e46f16ceff56dc627b6d28331874b90a02933) and LVHWREC.TXT
(8,575 bytes, SHA-256 375bae14d91a544af0cf635fcda83c2239a6a5e2585a9115c5975fafeff1c9ef).

| After a clock reset (bit 1 of 0xC0F01000), written before the probe | Merge route | Sensor bytes in the same frame |
| --- | --- | --- |
| nothing | open | 0 |
| only `0xC0F37000=0`, or only `0xC0F37008=0` | **closed** | - |
| all other settings and all unit starts, without these two | **open** | 0 |
| everything, read tables armed again | closed | 3,822,528 (stop/start without reset: 3,872,704), then a stall |

- The two registers are 0 in running Live View. Their reset value is not 0; the shadow memory
  cannot show it. Both must keep it for the route to stay open. Conclusion: they select between
  sensor data and the merge.
- In a normal frame, writing 0x80000000 to them did not open the route, but putting 0 back left
  that frame complete and correct every time. Other values were not tried.
- Stop and start of one unit inside a frame: harmless for 11 of 12; 0xC0F08180 stalls after
  7,744 bytes.
- EDMAC per frame: channel 9 reads two tables one after the other (starts -493 and -333 us),
  channel 8 one (-321 us), relative to our vsync timestamp. LCX17 armed only the last table of
  channel 9 again. Channels 1, 2 and 17 are started too.
- At the end: 30 vsyncs in 997 ms, nothing unsafe, Live View back.
