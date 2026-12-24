# XPan for the Canon EOS M (firmware 2.0.2)

XPan turns the EOS M into a panoramic camera inspired by the Hasselblad XPan:
65:24 framing, a dedicated photo HUD, Canon-native JPEGs with a custom 3D LUT
look, film grain, an optional watermark, and the same LUT in movie mode.

Everything is built on Magic Lantern and runs inside Canon's own pipeline:
the JPEG is still encoded by Canon's hardware, XPan only changes the crop,
the colour tables and a few properties on the way. No extra DryOS task is
created and no image buffer is reserved at boot.

**Only the EOS M 2.0.2 is supported.** Use at your own risk, like any Magic
Lantern build.

> **Disable all external modules.** XPan changes Canon's colour tables, JPEG
> encoder, sensor crop, key routing and several properties. These changes make
> it incompatible with almost every other Magic Lantern module (`.mo` files
> in `ML/MODULES/`). Before using this build, go to the **Modules** tab, set
> every module to OFF and restart the camera. Better still, start from an
> empty `ML/MODULES/` folder. Do not load raw video, crop, Dual ISO, Lua or
> other modules together with XPan. They can conflict with it, corrupt images
> or make the camera lock up.

## Features

Photo mode (menu **Shoot > XPan** for framing and HUD, **XPan** tab for look, grain and watermark).
While XPan is ON it sets everything it needs on Canon's side by itself:

* shooting mode Tv, Av or M (P, Creative Auto and the scene modes are
  switched to M, because Canon locks the look settings there)
* Picture Style Neutral, with Contrast, Saturation and Color tone at 0
  (Sharpness stays yours)
* Auto Lighting Optimizer and Highlight Tone Priority OFF, colour space sRGB
* image quality L JPEG or RAW+L, Canon aspect ratio 3:2
* Lens aberration correction > Chromatic aberration: Disable. With it
  enabled, Canon develops stills on a different path (its Eeko engine)
  that skips the colour-table step carrying the look, so the JPEG would be
  cropped but not graded. Peripheral illumination correction is left as you
  set it.

Turning XPan OFF puts your Picture Style, its sliders, ALO, HTP, colour
space, chromatic aberration correction and aspect ratio back, also when the
camera was switched off in between. The A+ position of the mode dial cannot be changed from
software, so XPan is off there.

* **Aspect ratio** 65:24 or 3:2. In 65:24 the JPEG is cropped by Canon's
  own encoder (full sensor width, 65:24 height). RAW files keep the full
  3:2 sensor frame.
* **Frame alignment** (65:24): *Top* or *Bottom* puts the picture against
  that edge and the HUD in the free band. *Split* puts the HUD's first row
  (logo, equivalent lens, mode, clock, card space, battery) in a thin 60 px
  bar above the picture and the rest of the HUD below it. INFO cycles
  Top / Bottom / Split in Live View.
* **Photo HUD**: shutter, aperture, ISO, EV, WB, drive, meter, LUT, format,
  battery, time and card space, in four colour themes (Orange, Silver, Red,
  Blue) and with an optional rule-of-thirds grid.
* **Controls**: LEFT/RIGHT select the previous/next HUD field; the wheel and
  UP/DOWN change its value (clockwise = up). Touch only selects fields (tapping
  the already selected WB field steps the WB presets). Values stop at both
  ends of their range; drive, metering and mode go round. WB runs through the
  presets and on into Kelvin (2500-10000), and back. The new value is shown at
  once, and fast wheel turns are added up into one change. In plain Live View the EOS M
  would apply the wheel to Canon's own setting and turn LEFT into a
  half-press; XPan reads both from the camera's button controller first, so
  Canon never acts on them. Real half-presses are not affected. How this
  works, and how it was found: [README-XPAN-MPU.md](README-XPAN-MPU.md).
  A short press of SET cycles Canon's focus magnification 1x / 5x / 10x; the
  FOCUS cell shows it.
* **AF box**: Canon's own, moved with the picture. Tap or drag in the picture
  to place it; it always stays inside the visible frame.
* **Custom LUT**: any `.cube` file from `ML/XPAN/LUTS/` (up to 33^3), with
  strength. It is converted into Canon's native colour table, so the look is
  applied by the camera itself, to the JPEG and to Live View. While a LUT
  loads, a "Loading..." box shows its name in the middle of Live View. If a
  camera setting XPan sets (see above) still is not right after a few
  seconds, because Canon refused the change, the box says **LUT not loaded**
  and which setting to change by hand. "Disable all modules" means another
  module took the memory or the Canon code XPan needs.
* **Tone base / Highlight headroom**: *Canon Neutral*, or *Cineon log* with
  +1 or +2 EV of extra highlight headroom. The Cineon base under-exposes
  Canon's JPEG development by 1 or 2 EV (JPEG_OBWB gain) and maps it back
  through a calibrated log base (`ML/XPAN/CIN1EV.cube`, `CIN2EV.cube`) before the custom
  LUT, so highlights that Canon would clip survive into the LUT.
* **Film grain** (SET: ON/OFF, PLAY: options): *Film* (soft,
  brightness-dependent, computed on the CPU) or *Canon* (Canon's native
  Grainy filter engine); three sizes, strength. Added after the LUT, on the
  saved JPEG only.
* **Watermark** (SET: ON/OFF, PLAY: options): the XPan logo in the top-left
  or bottom-left corner, small (386 px) or big (776 px wide), in **Orange**
  (`ML/XPAN/WMARK_1.BIN`) or **White** (`WMARK_2.BIN`). With *LUT name* ON,
  the name of the LUT applied to the photo (its file name without `.cube`)
  is written to the right of the logo, centred on it, in the logo's colour
  (#ff3300 or white), with the OneSlot font from `ML/XPAN/WMFONT.BIN`. Long
  names are cut with "...". Nothing is written when no LUT was applied.

Movie mode:

* **XPan ON/OFF** switch for movie mode, and the same Custom LUT on the
  recorded H.264 and on Live View.
* **1:1 crop**: SET in standby toggles a 1920x1080 1:1 sensor crop (about 3x),
  using Magic Lantern's crop-mode hack. It cannot be switched while recording,
  because the sensor readout has to restart.

## Making your own LUTs

Looks are ordinary 3D `.cube` files, so they can be made in DaVinci Resolve
or any other grading tool that exports `.cube` LUTs.

* **Input.** With *Tone base = Cineon log* (the default), XPan first converts
  Canon's image to Cineon log, so build the look for footage in
  **Rec.709 colour gamut with Cineon Film Log gamma**. In Resolve, for
  example, use a Color Space Transform or set the clip's input to
  Rec.709 / Cineon Film Log. With *Tone base = Canon Neutral* there is no log
  step, and the look receives normal Rec.709 (display) images instead.
* **Output.** Rec.709 display, the same as a normal JPEG.
* **Size.** Export a **17-point** cube (`LUT_3D_SIZE 17`, Resolve's
  *Generate LUT > 17 Point Cube*). Any size from 2 to 33 is accepted, so
  33-point files work too, but they take longer to load and are no more
  accurate. 65-point files are rejected.
* **How it is applied.** Canon's picture-style colour table has a 10x10x10
  grid, and XPan resamples every LUT onto it. A look is therefore smoothed
  slightly. Very narrow corrections, such as a key on a single hue, come
  out softer than in Resolve.
* **Format limits.** One 3D LUT per file: no 1D or shaper LUTs, and
  `DOMAIN_MIN 0 0 0` / `DOMAIN_MAX 1 1 1` with output values between 0 and 1.
  At most 16 files, with plain ASCII names under 48 characters.
* **FAT32 cards** (cards of 32 GB or less formatted in the camera): the
  camera only sees the short 8.3 form of a file name, and a `.cube` extension
  already counts as long. Every `.cube` file still works, but its name is
  shortened: `KODAK.cube` shows as `KODAK`, `Cine Kodak.cube` as `CINEKO`.
  Keep names to at most 6 characters before `.cube` to see them in full in the
  menu, the HUD and the watermark. exFAT cards (larger cards) show full names,
  spaces included: `Cine Kodak.cube` appears as "Cine Kodak".

Copy the files to `ML/XPAN/LUTS/` and use *Refresh Cube list*, or restart the
camera.

## Card layout

The XPan build puts everything in `magiclantern.zip`. Each file comes from
`data/XPAN/` in the repository:

```
ML/XPAN/CIN1EV.cube        tone base for +1 EV headroom
ML/XPAN/CIN2EV.cube        tone base for +2 EV headroom
ML/XPAN/CINLV.cube         Live View tone base, 17^3
ML/XPAN/WMARK_1.BIN        orange watermark logo (from extras/XPan_tools)
ML/XPAN/WMARK_2.BIN        white watermark logo
ML/XPAN/WMFONT.BIN         font for the LUT name next to the logo
ML/XPAN/GRAIN.BIN          grain texture for Grain type = Canon
ML/XPAN/LUTS/              your looks: every *.cube in data/XPAN/LUTS/
```

The zip contains **no modules**: `ML/MODULES/` holds only the symbol file
(`EOSM_202.sym`). Unzipping does not delete modules already on the card, so
delete any old `.mo` files from `ML/MODULES/` yourself (see the warning above).

`ML/XPAN/LUTS/` is created even when the repository folder holds no looks.
The camera reads these files once, when a feature first needs them, so
restart it after copying new ones (or use *Refresh Cube list* for looks).

`GRAIN.BIN` is the 20 KB seed/offset texture of Canon's own grain filter,
captured once on an EOS M. Grain type *Film* does not use it.

## Building

Requirements: `arm-none-eabi-gcc` (12.x tested), `make`, `python3` with
`docutils` (for module help strings), `zip`.

```
build_tools/build_xpan.sh                  # Linux / WSL
ARM_BINPATH=/opt/gcc-arm/bin build_tools/build_xpan.sh
RUN_XPAN_BUILD.cmd                         # Windows, through WSL
```

This is `make -C platform/EOSM.202 XPAN=y CONFIG_QEMU=n` with a separate
build directory (`platform/EOSM.202/build_xpan`). Unzip
`build_xpan/magiclantern.zip` to the root of the card.

`build_xpan.sh` first runs `build_tools/xpan_host_tests.sh` (a few seconds, no
camera needed): halation, LUT file reader, setting steps, AF box, the controls against a
simulated Canon, and the HUD on a simulated screen.
`build_tools/xpan_host_tests.sh OUT_DIR` also writes the simulated screens as
`.ppm` images, which is a quick way to see a HUD change.

Without `XPAN=y` an EOS M build keeps only the basic 65:24 framing overlay
and HUD (Shoot > XPan); the native look, JPEG crop, grain and watermark are
behind `CONFIG_XPAN`. Other cameras are unaffected (`CONFIG_EOSM`).

## Tools

* `extras/XPan_tools/`: watermark sources. `logo_orange.png` and
  `logo_white.png` are the logos (PNG with transparency); `xpan_watermark.py`
  converts each into a `.BIN` (386 and 776 px wide, BT.601 YCbCr + alpha,
  pixel pairs). `run1.bat` rewrites `data/XPAN/WMARK_1.BIN` (orange) and
  `run2.bat` rewrites `data/XPAN/WMARK_2.BIN` (white), so the next build
  packages the new logos. `xpan_wmfont.py` renders the font
  (`extras/LUT_tools/OneSlot.ttf` by default) into `data/XPAN/WMFONT.BIN`,
  with capital heights of 43 and 86 px to match the two logo sizes.
  Requires `pip install pillow numpy`.
* `extras/LUT_tools/OneSlot.ttf`: OneSlot by Darren Rigby (Starving-4
  Entertainment, 2003), distributed under the Design Science License
  (http://dsl.org/copyleft/dsl.txt).
* `build_tools/xpan_cineon_base_v7.py`: regenerates the Cineon tone bases from
  the calibration model in `build_tools/*.npy`:

  ```
  python3 xpan_cineon_base_v7.py xpan_cineon_model_v7.npy xpan_cineon_corr_v7.npy CIN1EV.cube 1 xpan_cineon_stepcomp_v8.npy
  python3 xpan_cineon_base_v7.py xpan_cineon_model_v7.npy xpan_cineon_corr_v7.npy CIN2EV.cube 2 xpan_cineon_stepcomp_v7.npy
  ```

## Source map

| File | Role |
| --- | --- |
| `src/cropmarks.c`, `src/xpan-photo-hud.inc`, `src/xpan-mode.h` | XPan menu, framing, HUD drawing, grid, themes |
| `src/xpan-hud-controls.c` | key / wheel / touch routing for the HUD, SET zoom, WB/Kelvin; wheel and LEFT decoded from raw MPU input ([README-XPAN-MPU.md](README-XPAN-MPU.md)) |
| `src/xpan-hud-values.inc` | what a click does to each setting (steps, ends of the range, f-numbers) |
| `src/xpan-af-box.inc` | lifting Canon's AF box from its back buffer, moving and erasing it |
| `src/xpan-canon-keep.inc` | your own Canon settings, kept in the config file while XPan is ON |
| `src/xpan-native-look.c`, `src/xpan-workflow.inc` | look menu and state machine (LUT, tone base, headroom, movie) |
| `src/xpan-cube.c`, `src/xpan-lut.c`, `src/xpan-native-cube.c`, `src/xpan-native-table.c` | `.cube` parsing, interpolation and conversion into Canon's native colour table |
| `src/xpan-live-native.c`, `src/xpan-live-neutral*.inc` | the same table on the Live View / movie path |
| `src/xpan-live-color-probe.c` | guarded hooks at Canon's LCD colour-transfer writes, used by the above |
| `src/xpan-native-jpeg.c` | 65:24 crop of Canon's JPEG encoder and JPEG/CR2 metadata |
| `src/xpan-boot-mpu.c` | start-up log, shutter button test |
| `src/xpan-film-grain.c` | film grain through Canon's grain engine, watermark blend |
| `src/property.c`, `src/propvalues.c`, `src/shoot.c`, `src/gui-common.c`, `src/tweaks.c`, `src/zebra.c`, ... | small hooks: property allow-list, key routing, display filter, 1:1 movie crop |

## Halation (2026-11-13, works on the EOS M; faster loops 2026-12-24)

XPan > **Halation** (right below Film grain), SET: ON/OFF, PLAY: **Strength** 1-100 % (default 50; 70 % = the prototype's strength 1.0). A red-orange glow around strong highlights, as on film without an anti-halation layer; the highlight itself stays white, nothing under the threshold changes. Saved JPEG only, with XPan on, in photo mode.

* Same result as the M50's pixel code (camera-tested there), in faster loops (`src/xpan-halation.inc`); `build_tools/xpan_halation_test.c` runs it on the host at every build (`build_xpan.sh`), `build_tools/xpan_halation_proto.py` is the offline prototype.
* EOS M: in Canon's capture hook on the finished YUV image, the same descriptor checks as the Film grain, before the grain and the watermark (both go over the glow), only on the rows the JPEG keeps (65:24: the 1920-row crop). One task, in place on the uncached buffer, like `film_apply`: histogram of every 8th row -> white, 1/16 key map, blur, then the glow.
* Memory: heap only while Halation is ON (about 280 KB in three blocks).
* The menu help shows the last photo's time, white and share of pixels changed. The user reports several seconds per photo with the first version.
* Speed (2026-12-24, camera time not measured yet): the output is unchanged, bit for bit. The image sits in uncached memory, so it is read and written 8 words at a time instead of one; parts without glow are not read a second time; cells without a highlight are rejected with one test; the glow itself uses stepped positions, fewer table lookups and the ARM's one-cycle multiplies. In an ARM emulator with an estimated memory cost, on three made-up 65:24 scenes, the work drops to about 1/2.7 (night, many lamps), 1/3.9 (landscape, few highlights) and 1/1.9 (a third of the image glowing). To compare on the camera: same scene, same settings, old and new build, the time in the Halation menu help.
* Tests: `xpan_halation_test.c` keeps the first version as the reference and compares every word; `build_tools/xpan_halation_arm_test.py` does the same with the camera's compiler flags and assembly in an emulator (skipped without the Python package `unicorn`).

## Video LUT selector (2026-11-13, not camera-tested on the EOS M)

As on the M50: in movie mode with XPan ON, Custom LUT on and two or more LUTs, a "<  NAME  >" box sits above Canon's setting bar (y 366-412, centred, sized to the name in the large font). A tap on its left third picks the previous LUT, anywhere else on it the next one, also while recording; the LUT then loads as from the photo HUD (`xpan_native_look_step_cube`). Only a tap on the box (and its move/release) is XPan's; every other touch stays Canon's. Hidden under the "Loading..." box, in menus and dialogs. Whether a LUT change while recording shows a short glitch in the clip is not tested yet.

## Faster start (2026-12-24, the user reports it is much faster)

Before, the LUT was the last thing loaded: a fixed 3.5 s wait, the list of LUT files, then the watermark (1.1 MB), the caption font and the grain texture, and only then the selected LUT and the two tone base files (1.1 MB of text), read in 4 KB pieces.

* Now the list, the LUT and the tone bases are read as soon as XPan's worker runs. The steps that touch Canon's settings or code wait until Live View runs and at least 1 s has passed (3.5 s without Live View). Watermark, font, grain and halation follow the LUT; "Loading..." stays until they are done.
* `src/xpan-cube.c` reads plain lines straight from the buffer: 24 instead of 126 million instructions for `CIN1EV.cube` (ARM build in an emulator), the same values. Files are read in 64 KB blocks.
* In movie mode the tone base files were looked up on the card 10 times per second; now only after a change.
* Measured on the camera (2026-12-24, times since the start of the clock): worker 2.8 s, LUT file 2.9 s, tone bases 4.2 s, LUT ready 4.2 s, grain and logo 5.5 s. The worker now starts 1 s earlier still.
* The times of each step are in `ML/LOGS/XPANBOOT.LOG` ("XPan start").
* Test: `build_tools/xpan_cube_test.c` (the shipped LUTs and 60000 odd files, both ways of reading).

## Shutter button dead after power-on with an EF-M zoom (2026-12-24, not solved)

Reported with the EF-M 15-45: switched on with the lens extended, the shutter button does nothing; switched on collapsed and then extended, it works. This is Magic Lantern's old EOS M "shutter bug" (forum topic 21728; EF-M zooms, not the 22 mm). It also happens with an autoexec.bin that only starts Canon's firmware, so it is a race between Canon's start-up and the lens start in the MPU (the processor for lens and buttons), not an XPan or ML setting.

* Tried: holding the first Live View lens request (message 52 on this camera, 53 in the forum's test) for 300 ms. The log shows that it was held, but the button was still dead. Removed.
* The log of a dead start: the MPU sends no half-press (`06 26`, `09 18`, `09 06`, `05 00`), while other buttons arrive. The start-up messages are the same as in a good start; later, Canon's `09 24` status has bit `0x40` set, which the good start did not have (meaning unknown).
* *Shutter button test* (XPan menu, last line): with the button dead, press SET and keep half-pressing the button. It tries ways to wake it, 3 s each: messages that Canon itself sends at start-up, then playback and back. It stops at the first half-press. If nothing works it restarts the camera (`PROP_REBOOT`, allowed only for this), because a quick off/on is reported to clear the bug. Each step is saved in `ML/LOGS/XPANBOOT.LOG` at once; "half-presses" in the next start's section tells whether the restart helped.
* First run of the test (2026-12-24): no result on the card, as it was only saved at the end. Its focus step and Live View restart could not work: XPan's list of allowed settings (`property.c`) blocks them. Both are gone.
* `src/xpan-boot-mpu.c` always writes the first messages after power-on to that file, until it has 300 KB.

## Controls, AF box and HUD rework (2026-12-24, the user reports it works well on the EOS M)

* **AF box.** While the HUD owns Live View, Canon's GUI is kept off the screen, but Canon should go on drawing into its back buffer (ML's upside-down display mode relies on the same). XPan copies the pixels of Canon's AF box from there, so shape and focus colour are Canon's, and shows them shifted by as many rows as the 65:24 picture. The HUD no longer uses that buffer for its own drawing; it has a 209 KB strip, taken only when Canon's general memory pool keeps more than 1 MB free. If Canon's box is not found, XPan draws one from `PROP_LV_AFFRAME`, as before. *Debug info* shows which one is on the screen at the start of its right-hand line: `AFC` Canon's, `AFX` drawn by XPan, `AF-` none.
* **Controls.** Input is looked at every 10 ms instead of every 50 ms, a change is one asynchronous request to Canon, and the HUD shows the requested value until Canon confirms it. If Canon refuses, ML's slower acknowledged setter is tried once, and then the HUD shows the camera's value again. No control waits for a busy camera any more (up to 64 s before). Changing the shooting mode still takes about 1.5 s.
* **Your Canon settings** (`xpan.canon.*` in the config file) used to be kept in RAM only: after a power cycle with XPan ON, switching it OFF left you with XPan's settings.
* **Display.** The HUD also shows with ML's Global Draw OFF. f-numbers, 30", 15" and 1/3 EV are written as Canon does. ML's AF frame auto-hide no longer erases white HUD pixels, and Canon's box no longer flashes at its 3:2 place after a redraw.

To check on the camera, with *Debug info* ON:

1. The line starts with `AFC` in Live View, in Top, Bottom and Split, and the box sits on what the camera focuses on (use a small object near a corner).
2. Half-press: the box turns green when focus is confirmed. Tap and drag in the picture: it follows. Open and close the ML menu and Canon's Q screen: `AFC` is back within about 2 s.
3. Face+tracking and multi-point AF: Canon's boxes are on the faces / points.
4. Turn the wheel fast on SHUTTER and ISO: the number follows, and the photo has that value. Both ends stop.
5. XPan ON, switch the camera off and on, XPan OFF: Picture Style, ALO, HTP and aspect ratio are your own.
