# LCX8 on the camera (2026-12-31, EOS M 2.0.2)

Labs A and B of `research/livecomp-hwx2`. The original LVHWLAB1.LOG/.BNL/.BNP
and LVHWLAB2.LOG are on the test card, not in the repository. SHA-256:

    LVHWLAB1.BNL b131a88fc1fd6545a923b366f38df5bc36b27dee4581708220e2a4c89bf7f563
    LVHWLAB1.BNP 9246310cc3c1d8656e2ed9088b176567d5b88135eca781e461eb42c84ad5b3bc

| Run | Result |
| --- | --- |
| A, Live View on | 0 of 54 wrote a byte; rc c (timeout, short) after 60-74 ms, both inputs done |
| A, paused | 37 of 54 completed, 1.03-1.39 ms per 32 rows (295,680 bytes) |
| B, Live View on | channels 13 14 15 16 10: reason 20, inputs done, 0 bytes, aborted cleanly |
| B, paused | channel 5: 591,360 bytes in 3541 us; channel 13: 0 bytes, not stopped, `Unsafe: 1` |

Decoded from the BNP file (rows 0, 8, 16, 24; every one of 21,120 samples):

| cfg | mode, setup, KZMK | Output |
| --- | --- | --- |
| 18 | 11014, 3fff, 0 | clip(a-b-1), exact |
| 44 | 31014, 3fff, 1 | max(a-1,b), exact |
| 26 | 01014, 3fff, 1 | a+b-1, clipped at 16383, at least 1 (input 0 stays 0) |
| 0, 9 | 11014, 400 / 7ff, 1 | clip(a-b+S), at least 1 (input 0 stays 0) |
| 29 | 11004, 3fff, 1 | a-1: input b ignored |
| 0-7 | transfer flags | only 20000000 on all channels keeps the data in order |
| 45-53 | PACK16_ISEL 1-3, 5-a | nothing: DARK is source 0 |
