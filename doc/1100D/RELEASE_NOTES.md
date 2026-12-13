Magic Lantern for the **Canon EOS 1100D** (Rebel T3, Kiss X50), with
14, 12 and 10-bit raw video, lossless compression, sound, and Canon's
colour live view while recording at 25 fps.

> [!WARNING]
> **Camera firmware 1.0.5 only.**  Experimental software: it may crash the
> camera, lose recordings or damage the camera or the card.  No warranty.
> It has been used on **one** 1100D with one card.  This package was built
> from a clean copy of the source; installing it on a brand new card has
> not been tried.  Much of the code was written with an LLM (Claude).

## Install

You need: firmware **1.0.5** (check it in Canon's menu, mode dial on M), a
fully charged Canon battery, an SD card and a card reader.

1. Copy off anything on the card, then **format it in the camera**.
2. Unzip **all** of `magiclantern-1100D.105-….zip` to the root of the card.
3. Camera in **M** mode, card in: Canon menu > **Firmware Ver.** > update.
   Wait for the green screen, then restart the camera.
4. Keep the `ML/LOGS/ROM*.BIN` files it saves somewhere safe.  Do not
   share them: they are Canon's code.

The Magic Lantern install guide asks for a card of 32 GB or smaller for the
first install; if the card cannot be made bootable, use EOSCard (Windows)
or MacBoot (Mac).

**The camera hangs?**  Pull the battery.  A card without `autoexec.bin` in
a camera with Magic Lantern installed will not start either.

**Uninstall:** run the same firmware update again and stay on the install
screen until its 60 second countdown ends, then restart.

## First setup

**A short press of Av opens the ML menu.**

1. In the **Modules** tab turn on, with SET: `mlv_lite`, `crop_rec`,
   `rec1100`, `mlv_snd` (sound), `mlv_play` (playback in the camera) and
   `sd_clock`.  Restart the camera.
2. For long recordings: **Prefs > SD frequency** 96 MHz, then Q >
   **Write chunk** 8 MB.  Restart.  This runs the card faster than the SD
   standard allows: try it on a card with nothing you care about, and
   check the files.  Without it the card does about 20 MB/s, with it up to
   about 38 MB/s (on the one card measured).
3. Canon's menu: movie size **1280x720**.  With Video system PAL (25 fps)
   you get colour live view while recording; NTSC (29.97 fps) does not in
   Normal mode.
4. Manual shutter and ISO in movie mode: **Expo > Expo. Override** (Canon's
   own 1100D movie mode is automatic only).

## Recording

**Movie > 1100D recording** sets everything for you: pick **Mode**, **Aspect
ratio** and **Format**, and check that **Settings** reads "applied" (press
SET on it if not).  Then record as usual.  For sound: **Movie > RAW video >
Sound recording > Enable sound**.

| Aspect ratio | Normal (whole sensor) | Crop (x5 readout) |
|---|---|---|
| 4:3 | 1264x948 (1.75x) | 960x716 (6.95x) |
| 3:2 | 1424x950 (1.62x) | 1072x716 (6.45x) |
| 16:9 | 1424x800 (1.70x) | 1280x716 (5.67x) |
| 2.39:1 | 1424x596 (1.79x) | 1712x716 (4.48x) |
| 2.76:1 | 1424x516 (1.83x) | 1976x716 (3.96x) |
| Full 3:1 | | 2160x716 (3.65x) |
| Wide 3.5:1 | | 2536x716 (3.15x) |

In brackets: crop factor.  The menu shows the data rate; above what your
card can write, clips are short.  **10-bit lossless** is the lightest and a
good first choice.

- **Normal mode, 25 fps:** colour live view while recording.
- **Normal mode, 29.97 fps:** while recording, a grey preview of a few
  frames a second.  Of these sizes only 3:2 has been recorded with this
  version.  2.76:1 records as 2.67:1, and uncompressed 4:3 and 3:2 record
  as lossless.
- **Crop mode:** 2.39:1 and wider have a colour view; 16:9 and squarer the
  grey preview.
- **Wide 3.5:1:** 25 fps only, black screen while recording; keep the
  shutter at 1/100 or slower, short shutters break the picture.

Clips are `.MLV` files.  Open them with [MLV App](https://mlv.app/).

## Also in this build

- **Arrow shortcuts:** DISP switches the arrows between Canon's functions
  and ISO / white balance (settings in Prefs > Arrow/SET shortcuts).
- Sound works in raw clips and in Canon's own movies, with working meters.
- More free memory for ML, and shutter count, temperature and memory info.

## Known problems

- A recording sometimes **stops right away**, with no frames: switch the
  camera off and on, or pull the battery.  The cause is not known.
- "Clip is BLANK" message: switch off, wait two minutes, try again.
- "Busy....Please wait." stays on screen while RAW video is on.
- Magic Lantern's beeps do not sound.
- Magic Lantern's silent pictures do not save on this camera.
