# LCX14 on the camera (2026-12-31, EOS M 2.0.2)

Lab H of `research/livecomp-hwx2` (commit 966eee4). LVHWLAB8.LOG (2,829 bytes) is on the
test card, SHA-256 8845d09bc1a10cdd6c4efe143261ee4d152c1dde613f178ba79a0b081aaa2ff5.

| Step | Result |
| --- | --- |
| 0xC0F01000 bit 1 off 300 us, on | **route open with the timing running**, no hold needed; next capture 0 bytes |
| Last values written again, page groups 08, 0D, 03, 37/38, 06/07, 09..1A, 2C..3D, 02 (816 registers) | 0 bytes |
| The same with zeros, up to page 03 (1,231) | 0 bytes |
| With zeros, up to pages 37/38 (2,061) | **all 32,395,440 bytes, but every sample 0** |
| PauseLiveView, ResumeLiveView | complete and **like the reference** |

So the last values are not enough: Canon's start sequence matters (order, values written
only for a moment, or registers on other pages). 30 vsyncs in 997 ms at the end, Live
View normal at x1 (reported by the tester).
