# LCX12 on the camera (2026-12-31, EOS M 2.0.2)

Lab F of `research/livecomp-hwx2` (commit 539d6b0). LVHWLAB6.LOG (2,647 bytes) is on the
test card, SHA-256 d27c2eff132f1d60495c0a45ea653cf9eb48ef2738110adf6d7f3a93e4d764c6.

| Test | Result |
| --- | --- |
| Held by 7000=0, each of the 65 timing words at 0 | 0 open |
| Held around the vsync, -1000 to +1500 us | 0 open, no output |
| Held inside the readout, 60 times | 0 open, no output |
| Clock bit 0 of 0xC0F01000 off 23 ms, on, **replay 1** | **Live View goes on** (185 ms, then 333), next capture normal; route closed, 0 of 7 |
| The same with replay 2 (enables off first) | Live View goes on, but the next capture is wrong (row means 224700 33430 33145 ...); route closed, 0 of 7 |

Row means of a normal capture: 32773 247105 164398 71495 100295 33879, after replay 1:
32919 246480 164670 71631 99339 34251. At the end 30 vsyncs in 992 ms without any restart.

So a stopped timing block can be started again by writing its words, but unlike in LCX11
the same clock bit did not open the route. In LCX11 it came after ~35 holds of other
timing words and clock bits: one of those must be the second half of the key.
