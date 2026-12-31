## Live Composite / Live Bulb

### Improved
- **Faster dark frames in Live Bulb:** the hardware merge now adds up the dark frames too, so each one takes only one shutter time. With a 0.5 s shutter that is 0.5 s instead of about 3 s: 60 dark frames take 30 s instead of about 3 minutes.
  - This applies to shutters up to 3 s, from 3 frames on. With longer shutters the CPU was already fast enough.
  - Highlights that reached white stay white, as before.
- Pressing SET again before the first frame now says "Stopped before the first frame" instead of "No LV frames after switch".

### Notes
- While the dark frames run, the picture waits on the card as `LVTMnnnn.DNG`. It is deleted once the result is saved, so keep about 33 MB more free. If a session is interrupted, that file is your picture without dark frame subtraction.
- If there is no room for that file, or the hardware merge fails, the CPU does the work as in v1.0.
- Live Composite takes one dark frame, as before.
- Tested on the camera: a Live Bulb of 60 frames of 0.5 s with 60 dark frames. The SET message was changed after that test.

### Install
Canon EOS M, firmware 2.0.2. Copy `ML/modules/livecomp.mo` from the zip to the same folder on your Magic Lantern card, replacing the old one. Keep your `autoexec.bin`. `LIVE_COMPOSITE_README.txt` explains how to use it.
