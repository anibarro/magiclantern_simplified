# LCX13 on the camera (2026-12-31, EOS M 2.0.2)

Lab G of `research/livecomp-hwx2` (commit 9420614). LVHWLAB7.LOG (4,650 bytes) is on the
test card, SHA-256 23e898c3a6ed9265c3e5c0044867f32606a190ec8c90a239174db309682d6bd0.

**First whole-frame merges with Live View running: 4 of 4 exact** (3506 rows in 120 ms,
0 wrong of 337,920 checked samples), but by then no sensor data arrived any more.

| After | Route | Next capture |
| --- | --- | --- |
| nothing | closed | complete; after clock bit 0 off + replay 1 the picture is wrong (row means 224606 33414 33033 ...) |
| the timing words | closed | complete, same wrong picture |
| the clock words 1054 ... 1008 | closed | 1,546,944 of 32,395,440 bytes |
| 1004=400, the bits of 1004 | closed | 1,547,328 bytes |
| 0xC0F01000 bits 29 ... 2 | closed | not measured |
| **0xC0F01000 bit 1 off 20 ms, then on** | **open**, with 7000=0 (29 of 29 jobs) and with clock bit 0 off (30 of 30) | **0 bytes** |

While bit 1 was off the route was closed; it was open once the clock was back. Not
tried: the route after bit 1 with the timing running, and bit 1 without the holds before
it. Reading: the unit behind bit 1 takes part in the RAW path; its running state closes
the route, and without its registers it neither blocks the merge nor passes data on.
At the end 29 vsyncs in 992 ms; Live View was normal at x1 (reported by the tester).
