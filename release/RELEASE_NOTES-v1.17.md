# XPan v1.17 for the Canon EOS M

18 film looks, LUTs that set the white balance and ISO of their film, and a
quicker way to your favourite LUTs. For the Canon EOS M with firmware 2.0.2.

> [!WARNING]
> **EOS M with firmware 2.0.2 only.** Experimental software that runs inside
> Canon's image pipeline. Use it at your own risk, like any Magic Lantern
> build.

> [!IMPORTANT]
> **Use only the module that comes with this release** (`lvgl_ui`, the menu).
> XPan is incompatible with almost every other Magic Lantern module. Delete
> other `.mo` files from `ML/MODULES/` (or turn those modules OFF).

## What's new

### 18 film looks
Calculated from the manufacturers' datasheets, for *Tone base = Cineon log*
(the default):

- **Daylight:** Portra 160 and 400, Ektar 100, Gold 200, Superia 400, Pro 400H,
  Velvia 50, Provia 100F, Ektachrome E100, Kodachrome 64, Tri-X 400
- **Fast films:** Portra 800, Pro 800Z, Superia 1600, T-Max P3200
- **Tungsten films, for lamp light:** Vision3 500T, Ektachrome 320T,
  Fujichrome T64

The `KODAK` and `FUJI` samples are now called *Kodak 2383* and *Fujifilm 3513*,
after the print films they show.

### White balance and ISO of the film
Two new options under **XPan > Custom LUT**, both OFF by default:

- **Use LUT WB** sets the camera to the light the film is made for. A daylight
  film then turns street lamps orange, a tungsten film turns daylight blue.
- **Use LUT ISO** sets the camera to the film's speed, or the nearest it has.

The display shows **LUT WB** and **LUT ISO** while they are in use. Your own
settings come back when you choose another LUT or switch the option OFF.

### Names and facts inside the LUT file
A `.cube` file can now bring its own name, white balance and ISO, as comment
lines at the top that other programs ignore:

```
# NAME: Portra 400
# WB: 5500 K
# ISO: 400
```

You can add them to your own LUTs with a text editor. The name is shown on the
display, in the menu and in the watermark. The rules are under *LUT file
metadata* in the manual, `README-XPAN.md`.

### Grey halation for black and white
On black and white film the glow around lights has no colour. With a black and
white LUT, such as Tri-X 400, T-Max P3200 or your own, XPan's halation is now
grey instead of red-orange. It finds out by itself.

### Your favourite LUTs in Live View
**Custom LUT > LUTs in Live View** has an ON/OFF row for each LUT. Live View and
the video LUT selector then step only through those that are ON. The list now
holds 64 LUTs instead of 16.

## Please note

- The new options were tested with a simulated camera only.
- The film looks are calculated and have not been compared with real film.

## Known issue

**No photo after switching on with an EF-M zoom extended** (seen with the
15-45): the half-press focuses, but a full press takes no photo. Switch on
with the lens collapsed, then extend it. This is a long-standing Magic Lantern
problem on the EOS M.

## Upgrading from v1.1 or later

1. Unzip the new release to the root of the card and replace **all** existing
   files. `autoexec.bin` and the files in `ML/MODULES/` belong together: with
   files from different versions, modules do not load.
2. Delete `KODAK.cube` and `FUJI.cube` from `ML/XPAN/LUTS/`, or you will see
   these two looks twice. If you were using one of them, choose it again under
   its new name.
3. Restart the camera.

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
- XPan is an independent project, not affiliated with Canon, Hasselblad,
  Fujifilm or Kodak. Film names are trademarks of their owners and only say
  which film a look is calculated from.

## Download

| File | SHA-256 |
| --- | --- |
| `XPan-EOSM-202-v1.17.zip` | `04f7e75bdb67797894d71473b72548c9e8a7c1e485a833f6a92300f371c50bee` |

Build `bd4e95c67` (`claude/elegant-goldberg-oygskp`), 2027-01-02 21:06 UTC.
