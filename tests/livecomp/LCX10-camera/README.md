# LCX10 on the camera (2026-12-31, EOS M 2.0.2)

Lab D of `research/livecomp-hwx2` (commit 493bc22). LVHWLAB4.LOG (48,915 bytes) is on the
test card, SHA-256 2d0f4fd5887b6cd0a73cf91cc1aa640b5c299fc0bf486afd014d1c8ee852d957.

    Single registers: 189 tried, 9 work     (0xC0F01004 ... 0xC0F0104C, all tried after 0xC0F01000)
    Group routing f03008..f03a40 (102 differ): rc 0 done 7 bytes 73920 WORKS
      Live View afterwards: 0 vsyncs in 1512 ms
    == Leaving x5: 5317 jobs ==   3933-16194337 5317 0 7 1 65535 17   (all exact, no vsync)
    At the end: lv 1 paused 0 zoom 1, 0 vsyncs in 993 ms, unsafe 0

Order of the clock words: 0xC0F01000 first (not marked as working), and every word after
it works. With the vsyncs dead the later entries say nothing about those words.

| Watch (us since start, action at) | Route |
| --- | --- |
| Pause 1 (100000) | closed until 95518, open from the job that began at 96001 (spanned the pause) |
| Resume 1 (50000) | open until 132139, closed from 133065; timing enables, clocks and sensor locks set by 115012 |
| Pause 2 (100000) | closed until 133457, open from 133982; everything already at paused values |
| Resume 2 (50000) | open until 126297, closed from 130489; timing enables, clocks and sensor locks set by 119008 |

Live View stayed corrupted after the run (reported by the tester).
