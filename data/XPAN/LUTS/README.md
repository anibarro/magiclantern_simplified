# XPan looks

Put your `.cube` files here. An `XPAN=y` build copies every `*.cube` / `*.CUBE`
in this folder to `ML/XPAN/LUTS/` in `magiclantern.zip`. The folder ends up
in the zip even when it is empty, so you can also copy looks to the card
later.

On the camera they appear under **XPan > Custom LUT > Cube file**. After
adding files to the card, use *Refresh Cube list*.

Limits (src/xpan-native-cube.c and src/xpan-cube.c):

* at most 64 files; the list is sorted by name. *LUTs in Live View* picks the
  ones to step through in Live View
* optional comment lines at the top: `# NAME: Portra 400` (shown instead of the
  file name), `# WB: 5500 K` and `# ISO: 400` (for *Use LUT WB* and *Use LUT
  ISO*). Rules: *LUT file metadata* in [README-XPAN.md](../../../README-XPAN.md)
* file name shorter than 48 characters, printable ASCII only
* on FAT32 cards the camera lists only 8.3 names (`KODAK2~1.CUB` for
  `Kodak 2383.cube`), which XPan accepts. The full name is shown if it has at
  most 6 characters before `.cube`, or if the file's `TITLE` line is the same
  name (`TITLE "Kodak 2383"`, at most 31 characters). exFAT cards show full
  names
* `LUT_3D_SIZE` 2..33 (17 recommended: every look is resampled onto Canon's
  10x10x10 table), `DOMAIN_MIN 0 0 0` / `DOMAIN_MAX 1 1 1`, file up to 4 MB
* input is Rec.709 / sRGB, the same as for any display-referred look. With
  *Tone base = Cineon log*, the Cineon base runs first, so the look sees
  Cineon log input.

This README is not copied to the card.
