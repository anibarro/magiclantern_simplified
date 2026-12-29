# XPan v1.15 for the Canon EOS M

A refinement release: Canon's own AF box in the right place, faster controls,
a much faster start and a steadier display. For the Canon EOS M with firmware
2.0.2.

> [!WARNING]
> **EOS M with firmware 2.0.2 only.** Experimental software that runs inside
> Canon's image pipeline. Use it at your own risk, like any Magic Lantern
> build.

> [!IMPORTANT]
> **Disable all other Magic Lantern modules.** XPan is incompatible with
> almost every module, and this release ships none. Delete old `.mo` files
> from `ML/MODULES/` (or turn every module OFF).

## What's new

### Canon's own AF box
XPan now shows Canon's real AF box, moved to match the 65:24 picture, with
Canon's shape and focus colours, instead of a repainted one. Only if Canon's
box cannot be found does XPan draw its own, as before.

### Faster controls
- Wheel and buttons react faster, and the new value shows at once.
- Fast wheel turns are added up into one change, and values stop at both ends
  of their range instead of wrapping around.
- Controls no longer wait for a busy camera.

### Faster start
The LUT is loaded first, and reading it takes much less work. On the test
camera it is ready about 2.8 seconds after power-on. "Loading..." stays until
everything is ready, grain and watermark included.

### Your Canon settings are kept
XPan changes some Canon settings while it is ON (Picture Style, ALO, HTP,
colour space, chromatic aberration correction, aspect ratio). Yours are now
remembered over a power cycle, so switching XPan OFF brings them back.

### Display and halation
- The XPan display also shows with Magic Lantern's Global Draw OFF, writes
  apertures and long shutter times as Canon does, and flickers less.
- Halation needs less processing for exactly the same result. It can still
  take several seconds per photo; turn it OFF when you need speed.

## Known issue

**No photo after switching on with an EF-M zoom extended** (seen with the
15-45): the half-press focuses, but a full press takes no photo. Switch on
with the lens collapsed, then extend it. This is a long-standing Magic Lantern
problem on the EOS M.

## Upgrading from v1.1 or later

1. Unzip the new release to the root of the card, replacing existing files.
2. Restart the camera.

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
- XPan is an independent project, not affiliated with Canon, Hasselblad or
  Fujifilm.

## Download

| File | SHA-256 |
| --- | --- |
| `XPan-EOSM-202-v1.15.zip` | `6bfc1d3f044beb0b09754b26cdc56426a5f7b6430f704a0caeddcd11d7cfef2a` |

Build `4dd6a3f66` (`claude/elegant-goldberg-oygskp`), 2026-12-29 11:32 UTC.
