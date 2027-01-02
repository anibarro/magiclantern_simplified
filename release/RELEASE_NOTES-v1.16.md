# XPan v1.16 for the Canon EOS M

A new menu, a wheel that works in both directions on every setting, and faster
film grain and halation. For the Canon EOS M with firmware 2.0.2.

> [!WARNING]
> **EOS M with firmware 2.0.2 only.** Experimental software that runs inside
> Canon's image pipeline. Use it at your own risk, like any Magic Lantern
> build.

> [!IMPORTANT]
> **Use only the module that comes with this release** (`lvgl_ui`, the menu).
> XPan is incompatible with almost every other Magic Lantern module. Delete
> other `.mo` files from `ML/MODULES/` (or turn those modules OFF).

## What's new

### New menu
The Magic Lantern menu has a new, easier to read look with smooth fonts, which
the XPan display uses too. It appears once XPan has finished loading; until
then you see the classic menu. To go back to the classic menu for good, turn
`lvgl_ui` OFF in the **Modules** tab and restart.

### The wheel, rebuilt
- Turning left works on every setting. In v1.15 it could do nothing on ISO,
  exposure compensation and white balance, or count as a turn to the right
  when turning fast.
- The wheel changes only the selected setting. Aperture or exposure
  compensation no longer move along with it.

### Faster film grain and halation
- Film grain (type *Film*) gives exactly the same result with much less work.
- Halation uses a faster method with the same look.
- Both are estimated to take about half the time or less. The help line of
  each option shows the real time of your last photo.

### Shorter help texts
Each XPan option is explained in one line that fits the screen.

## Known issue

**No photo after switching on with an EF-M zoom extended** (seen with the
15-45): the half-press focuses, but a full press takes no photo. Switch on
with the lens collapsed, then extend it. This is a long-standing Magic Lantern
problem on the EOS M.

## Upgrading from v1.1 or later

1. Unzip the new release to the root of the card and replace **all** existing
   files. `autoexec.bin` and the files in `ML/MODULES/` belong together: with
   files from different versions, modules do not load.
2. Restart the camera.

After a crash or a battery pull, Magic Lantern skips modules once, so you get
the classic menu. Restart the camera again to get the new one back.

Coming from v1.0? Also follow the upgrade steps in the
[v1.1 notes](RELEASE_NOTES-v1.1.md) (old sample LUTs and tone bases).

## Installation (new users)

1. Use a card that boots Magic Lantern on your EOS M 2.0.2, or prepare one
   with the included `ML-SETUP.FIR` firmware update.
2. Unzip the release to the **root of the card**.
3. Put the mode dial on the photo (camera) position, not A+.
4. Open the Magic Lantern menu and enable **Shoot > XPan** (SET toggles it,
   PLAY opens its options).

XPan sets the Canon options it needs by itself (shooting mode, Neutral
Picture Style, ALO, HTP, sRGB, image quality, aspect ratio, chromatic
aberration correction). See `README-XPAN.md` for the full manual.

## Credits and licences

- Built on [Magic Lantern](https://github.com/reticulatedpines/magiclantern_simplified)
  (GPL).
- OneSlot typeface by Darren Rigby (Starving-4 Entertainment, 2003),
  distributed under the [Design Science License](http://dsl.org/copyleft/dsl.txt).
- Menu drawn with [LVGL](https://github.com/lvgl/lvgl), Copyright (c) 2025 LVGL Kft,
  [MIT licence](https://github.com/lvgl/lvgl/blob/master/LICENCE.txt).
- Montserrat typeface, Copyright The Montserrat Project Authors,
  [SIL Open Font License 1.1](https://openfontlicense.org).
- Menu symbols from [DejaVu Sans](https://dejavu-fonts.github.io) and
  [Font Awesome 5 Free](https://fontawesome.com) (SIL Open Font License 1.1).
- XPan is an independent project, not affiliated with Canon, Hasselblad or
  Fujifilm.

## Download

| File | SHA-256 |
| --- | --- |
| `XPan-EOSM-202-v1.16.zip` | `7bf85e0951384860bc0b6dd66ede1bae9f8a842630235ba029daf6bb2d3f998e` |

Build `b056b1c67` (`claude/elegant-goldberg-oygskp`), 2027-01-02 15:50 UTC.
