# LCX9 on the camera (2026-12-31, EOS M 2.0.2)

Lab C of `research/livecomp-hwx2`. The original files are on the test card. SHA-256:

    LVHWLAB3.BNL aed136e67b7abc0172473b6d77097b816fc032df752f95b5c02253eab27a4724
    LVHWLAB3.BNP 0f07b3d95730252b57b6c65b4d1020cbc69b18b3edbad6acaf85775d3fca0818

Paused (test, op, rc, us, bytes, wrong of 21,120):

    0 max        0 1153 295680 0 EXACT
    1 a+b-2048   0 1153 295680 0 EXACT
    2 a-b+2048   0 1154 295680 0 EXACT
    Full frame 3506 rows: rc 0, passes 117571 + 0 us, wrong samples 0 of 337920

Live View running (x5, 3 fps): exact 0, any output 128.

| Tests | Result |
| --- | --- |
| 0-25 start sequences | rc c, 0 bytes, both inputs consumed |
| 26-30 no or one input, followed for 700 ms over 3 vsyncs | 0 bytes |
| 31-94 RAW slurp, taps 0-3f, started during the readout | 19 taps fill the buffer at the sensor's rate (32 rows in 1.40 ms), the rest write < 2.5 KB (2c: 21,632, 39: 14,720 bytes); never our images |
| 95-158 the same, armed one vsync earlier | 42 taps full; 0e 10 12 1c 23 33 are RAW around 2048; 21 25 31 35 all zero |
| 159-160 Live View's own units reset during the job | 0 bytes |

Tests 0, 11, 14, 17, 20-22 and all with delay 200 ran during the sensor
readout, those with delay 1 or 20 in the idle part of the frame.
The Live View picture was normal again after the run.
