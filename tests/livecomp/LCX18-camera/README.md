# LCX18 on the camera (2026-12-31, EOS M 2.0.2)

Lab L of `research/livecomp-hwx2` (commit 950c07d). On the test card: LVHWLA12.LOG (4,619 bytes, SHA-256
97060c4ccd47054239f3ae45dd17c080812a2356cc0251489554ce42c2813c3c), LVHWREC.TXT (5,658 bytes,
f46a2a029002c6c225aa434acd028cdde0371f9b9e0ea000168395596a568528).

**A whole frame merges while Live View keeps delivering complete frames, with two register writes.**

| Test | Result |
| --- | --- |
| `0xC0F37000` after a clock reset, 65 values | open with 0xFFFF, 0x7FFFFFFF, 0xFFFFFFFF; also after a 0 |
| `0xC0F37008` after a clock reset, 65 values | open with 0x7FFFFFFF, 0xFFFFFFFF; also after a 0 |
| All 6 pairs of these in a normal frame, no reset | open |
| 0xFFFF / 0x7FFFFFFF, 4 checked merges | 0 of 337,920 checked samples wrong, 119 ms, next capture complete |
| The same, 100 frames in a row at 3 fps | 100 merges without error in 100 vsyncs, every capture complete; route closed again at most 140 ms after the vsync |
| Restart of the RAW path as Canon does it (plan B) | 4,977,728 bytes, then a stall; not needed any more |
| Reading the registers after a reset | 0 (write-only) |

- Frames 82 to 86 of the 100 were flagged "other picture": complete, but one row was more than a third
  brighter than the reference (102,611 to 152,380 over the run). Assumption: the room light changed.
- That flag also stopped the lab before its real composite (LVFR0000.LOG: `Merged: 0`, no DNG). So no
  picture with the hardware merge exists yet.
- At the end 30 vsyncs in 996 ms, nothing unsafe.
