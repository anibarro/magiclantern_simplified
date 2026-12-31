# LCX11 on the camera (2026-12-31, EOS M 2.0.2)

Lab E of `research/livecomp-hwx2` (commit 1882a49). LVHWLAB5.LOG (5,745 bytes) is on the
test card, SHA-256 75f205274d0be913fd51856ec8fdb3ac433578fd60516e1d0901ebdd49a589e4.

| Held ~20 ms, from 5 ms after a vsync | Frame | Route |
| --- | --- | --- |
| 0xC0F07000 = 0 (also with 0xC0F06004 = 0) | 356 ms, then 333: **held, Live View goes on** | closed (0 of 7 jobs) |
| 7010, 704c, 7138, 714c, 6004 | 333 ms | closed |
| 0xC0F01004 to 0xC0F01054, single bits of 1004 | 333 ms | closed |
| 0xC0F01000 bits 29, 26, 18, 16, 13, 12, 9, 7, 6, 5, 2, 1 | 333 ms | closed |
| **0xC0F01000 bit 0 off** | **vsyncs end** | **open: 9 of 9 jobs exact, first after 2061 us** |

After bit 0 was set again nothing brought the vsyncs back: waiting, 6000=1,
6004 / 7000 / 1008 off and on, rewriting 1000 and 1004, and at the end Canon's
PauseLiveView / ResumeLiveView (0 vsyncs in 1000 ms). Live View was black
(reported by the tester). No unsafe state, no crash log. No whole frame was
merged, because no candidate was both open and alive.
