LVGL based ML menu - study and design
=====================================

Branch: `lvgl_ui`.  Status: prototype, builds, **not yet run in qemu
or on a camera**.  Default builds are unchanged: nothing here is
enabled unless you build and load the `lvgl_ui` module.

LLM note (see LLM_POLICY.md): this study, the core hook and the
prototype module were written with an LLM (Claude).  Per policy the
code is a reference prototype; it should be reviewed, understood and
rewritten by a human contributor before being proposed for dev.


## 1. Goal

Replace the look of the ML menu with something modern, using LVGL
(https://github.com/lvgl/lvgl), while keeping what makes the current
menu work:

- works on every supported cam (Digic 4 to Digic X, ~30 models)
- works with every cam's buttons (no touch required, no joystick
  required, some cams have no Q button, etc)
- every existing menu definition keeps working, including those
  added by modules, `MENU_UPDATE_FUNC` / `MENU_SELECT_FUNC` callbacks,
  submenus, edit modes, My Menu, warnings, help text
- light and fast enough for Digic 4
- flexible: at least the same possibilities for menu creation


## 2. How the current UI works (relevant parts)

Menu model and controller, `src/menu.c` (~7200 lines):

- `struct menu` (a tab, or a submenu) holds a linked list of
  `struct menu_entry`.  Menus are added at runtime with
  `menu_add()`, from core and from modules.
- Per entry: `priv` (usually an int), `min` / `max`, `choices`,
  `select` / `select_Q` / `update` callbacks, `help`, `depends_on`
  etc.  `update()` fills a `struct menu_display_info` with name,
  value, help, warning, enabled state and icon: this is the
  interface between features and the menu, and it is purely textual.
- Navigation state is a handful of statics: selected tab
  (`menu->selected`), selected entry (`entry->selected`),
  `submenu_level`, `edit_mode`, `menu_lv_transparent_mode`,
  `junkie_mode`, `customize_mode`, `menu_help_active`.
- Keys: `handle_ml_menu_keys()` gets Canon GUI events, `BGMT_*`
  codes, which are different on every cam (`platform/*/gui.h`).
  This is where the per-cam button knowledge lives (wheel vs arrows,
  Q vs Av vs INFO, keyrepeat, scrollwheel event grouping, etc).
- Drawing: `menu_redraw_task` calls `menu_redraw_do()`, which clears
  and redraws the whole screen through `bmp_*` calls, into the idle
  buffer when `DOUBLE_BUFFERING`, then copies to the front buffer
  (with HDMI scaling / upside-down variants).

Display, `src/bmp.c`:

- All ML drawing is into an **8-bit indexed** buffer, 720x480 visible
  inside a 960x540 area (`BMPPITCH` 960).
- Digic 4 / 5: that buffer is Canon's BMP overlay, using the Canon
  palette.
- `FEATURE_VRAM_RGBA` cams (Digic 6 and later): ML keeps its own
  indexed buffer, and `refresh_yuv_from_rgb()` converts it to the
  Canon RGBA layer using `indexed2rgbLUT[]`, which emulates the old
  palette.
- So the portable palette, the one that looks the same everywhere, is:
  white, black, ~16 accent colours, and a 42 step gray ramp
  (`COLOR_GRAY(x)`, indices 0x26..0x4f).  Entries 0x14..0x25 are
  unused or modified at runtime (`FEATURE_COLOR_SCHEME`).

Modules (`modules/`, `src/module.c`):

- Built once, for armv5te, with gcc; loaded at runtime by the TCC
  based loader, linked against the core's exported symbols
  (`<CAM>.sym`).  One `.mo` runs on all cams.
- Keys are available in a portable form, `MODULE_KEY_*`.


## 3. LVGL facts that matter here

Checked against LVGL v9.6.0 (latest tag at time of writing).

- MIT licence: compatible with ML's GPLv2.
- Pure C99, no OS needed (`LV_OS_NONE`), no libc needed: builtin
  TLSF allocator, string and sprintf functions.  Needs only
  `memcpy` / `memset` / `memmove` / `strlen` / `strcmp` and libgcc
  division helpers, which ML core already exports.
- Configuration is one header, `lv_conf.h`.  Defaults enable almost
  every widget; everything not needed must be disabled explicitly.
- Rendering: software renderer into a partial buffer (some lines of
  the screen), then a flush callback copies to the real display.
  Only invalidated areas are re-rendered.
- v9 can no longer *render* to 8-bit indexed (v8 had RGB332).  The
  render format must be RGB565 (or wider), and the flush callback
  converts.
- Input: keypad / encoder indevs and focus groups exist, but we don't
  need them for the menu (see 4.2).
- Fonts are C arrays (builtin) or can be loaded at runtime from files
  (`lv_binfont`), which would cost no code size.

Measured code sizes, gcc 13.2 `-Os`, with the lv_conf.h on this
branch (label, button, list, switch, bar, slider, image, flex layout,
default theme, one Montserrat 20 font ~22 kB):

| build                                   | ARMv5 ARM | ARMv5 Thumb | ARMv7 Thumb-2 |
|-----------------------------------------|----------:|------------:|--------------:|
| standalone test program, gc-sections    |    243 kB |      167 kB |        163 kB |
| `lvgl_ui.mo`, gc'd partial link         |    217 kB |      149 kB |             - |
| `lvgl_ui.mo`, plain `ld -r` (no gc)     |    360 kB |           - |             - |

Roughly: LVGL core + SW renderer ~140 kB, font ~22 kB, the rest widgets
and our code.  Data (bss) of LVGL itself is under 5 kB; the heap and
draw buffer are separate (below).

For scale: 550D `autoexec.bin` is 489 kB, 1100D 444 kB, M50 238 kB.


## 4. Design

### 4.1 Decision: LVGL is a *renderer*, menu.c stays the model and controller

Options considered:

1. Rewrite the menu on top of LVGL (LVGL widgets own the state,
   LVGL keypad indev handles keys).  Rejected: we would re-implement
   7000 lines of menu.c behaviour, and the per-cam key handling,
   with high risk of regressions on cams nobody can test.  Every
   menu API user (core features, modules, Lua) would be affected.
2. LVGL inside the core autoexec.bin.  Rejected for now: +150..250 kB
   on every cam, including low memory cams that can't afford it, and
   no way for a user to opt out.
3. **Chosen**: menu.c keeps all state and all key handling.  A small,
   generic hook lets an alternative renderer draw the current state.
   LVGL and the renderer live in a module, `lvgl_ui.mo`.

Consequences:

- Buttons: zero changes.  Whatever works with the classic menu on a
  cam works with lvgl_ui, because the same code handles the keys.
- Menu definitions: zero changes.  The renderer reads the tree and
  calls `update()` exactly like the classic renderer, through
  `menu_get_entry_display_info()`.
- Opt in, and fallback: no module loaded = classic menu, same
  behaviour as before (the hook adds ~450 bytes of code to the core:
  550D autoexec.bin 489184 -> 489632).  The renderer can decline any
  frame (return non-zero from `redraw()`) and the classic renderer draws it, so
  unhandled screens degrade gracefully instead of breaking.
- Low memory cams simply don't load the module (or it can be hidden
  via `modules.hidden`).
- One `.mo` for all cams, as with every other module.

### 4.2 Core hook (src/menu.h, src/menu.c)

```c
struct menu_renderer
{
    const char *name;
    int  (*open)(void);   // menu shown; non-zero = refuse
    void (*close)(void);  // menu hidden
    int  (*redraw)(int full_redraw); // non-zero = not handled, classic draws
};
int  menu_renderer_register(struct menu_renderer *renderer);
void menu_renderer_unregister(struct menu_renderer *renderer);

void menu_get_view_state(struct menu_view_state *state);
void menu_get_entry_display_info(struct menu_entry *entry,
                                 struct menu_display_info *info);
int  menu_entry_is_visible(struct menu_entry *entry);
```

`menu_redraw_do()` asks the renderer first; on success it skips
classic drawing *and* `DOUBLE_BUFFERING`: LVGL never clears-then-draws
on the visible buffer, it composes in RAM and copies finished pixels,
so it doesn't flicker and doesn't need a full-screen copy per frame.

Classic still handles, for now: LiveView transparent mode (ISO / WB
adjust over LV), customize mode, junkie menu, the help browser, and
any menu where an entry requests `CUSTOM_DRAW_THIS_MENU` (e.g. file
manager).  Each can be moved over later, one at a time.

### 4.3 Module (modules/lvgl_ui/)

- `lv_conf.h`: trimmed LVGL config.  `LV_OS_NONE`, builtin TLSF on a
  64 kB pool taken from ML `malloc` at first use, RGB565 rendering,
  only the formats / widgets used, dark default theme, asserts routed
  to a logging handler (never halt the cam).
- `lvgl_port.c`: display + tick glue.
  - flush: RGB565 -> nearest portable ML palette index via a 4 kB
    RGB444 lookup table built at init, written to `bmp_vram()` with
    `BMPPITCH`.  Works on all cams: on RGBA cams the core's existing
    indexed -> RGBA conversion does the rest.
  - draw buffer 720 x 48 lines x 2 bytes = 69 kB, allocated on menu
    open, freed on close.
  - LVGL's periodic refresh timer is paused; we render only when ML
    asks for a redraw, from `menu_redraw_task`.  All LVGL calls are
    made from that one task.
- `lvgl_menu.c`: the view.  A fixed set of widgets (top tab bar,
  9 rows, bottom help / warning bar) created once and refilled each
  redraw.  Labels are only updated when their text changes, so LVGL
  only re-renders changed areas.  RAM does not grow with the number
  of menu entries.
- Theme colours are exact palette entries, so large areas quantize
  with zero error; anti-aliased edges of rounded corners and text
  fall onto the gray ramp, which is dense, so they look smooth on
  gray backgrounds.  Accent-coloured edges are coarser.

RAM budget while the menu is open: module code (149..217 kB) +
LVGL pool 64 kB + draw buffer 69 kB + LUT 4 kB.  While closed, the
draw buffer is freed.

### 4.4 Flexibility: more than the current menu can do

Because the renderer is just a view, new capabilities can be added
without changing the menu API for existing users:

- Richer value display: `IT_PERCENT` / `UNIT_*` entries can be drawn
  as bars / sliders, `IS_BOOL` entries as switches, by looking at
  `icon_type` / `unit` / `min` / `max`; no feature code changes.
- Optional new fields in `struct menu_entry` (e.g. an icon image or
  an LVGL "custom draw" callback that gets an `lv_obj_t *` parent)
  could replace `CUSTOM_DRAW_THIS_ENTRY` bmp drawing for those who
  opt in; entries without them still work.
- Runtime fonts (`lv_binfont` from `ML/fonts/`), different sizes
  for HDMI or low vision users, without code size cost.
- HDMI / different resolutions: LVGL can render natively at the
  output size (create the display at that size) instead of the
  current `bmp_zoom()` scaling.


## 5. Building

```
cd modules/lvgl_ui
./fetch_lvgl.sh          # clones LVGL v9.6.0 into ./lvgl (gitignored)
make                     # ARM, 217 kB
make LVGL_UI_THUMB=y     # Thumb, 149 kB, see risks
```

Then copy `build/lvgl_ui.mo` to `ML/modules/` on the card and enable
it in the Modules menu.  It is not in the default module list.

LVGL is not vendored on this branch, to keep the history small while
this is experimental.  For merge, vendor a trimmed copy (only `src/`,
`include/`, `lvgl.h`, licence), like `tcc/`, so builds stay offline and
not tied to GitHub.


## 6. Risks and unknowns (to check before any camera test)

1. **Not run yet.**  Next step is qemu (550D or 60D for Digic 4,
   200D or M50 for Digic 6+), then a physical cam.
2. Thumb in modules: no existing module uses Thumb.  The TCC loader
   handles the relocation types present (`R_ARM_THM_CALL`,
   `R_ARM_ABS32`, `R_ARM_CALL`, `R_ARM_JUMP24`), and the Thumb libgcc
   helpers are linked into the module, but function pointer
   interworking (core ARM code calling module Thumb callbacks via
   `blx`) must be verified in qemu.  Hence default ARM.
3. Render speed on Digic 4 (ARM926): a full 720x480 frame is
   ~350 k pixels through the SW renderer plus conversion.  Partial
   updates should make normal navigation cheap, but first open and
   tab changes are full frames.  Measure with `menu_benchmark()`-like
   timing in qemu, then on cam.  Fallbacks: fewer rounded corners /
   no anti-aliasing (`LV_DRAW_SW_COMPLEX 0`), smaller buffer.
4. Canon drawing over the BMP layer while the menu is open: with
   classic drawing, the periodic full redraw hides it.  With partial
   updates, we may need a periodic `lvgl_port_invalidate_all()`;
   decide after seeing it on a cam.
5. Upside-down menu and HDMI / RCA scaling live in the classic
   `DOUBLE_BUFFERING` copy, which renderers skip.  For now the core
   doesn't use the renderer when `menu_upside_down` is set or an
   external monitor is connected.  LVGL rotation / native resolution
   support would lift that.
6. VxWorks cams (5DC, 40D, unmaintained) use 4-bit BMP and a 360
   pitch; the module would need a different flush.  They are not in
   the default cam list.
7. Memory on `CONFIG_LOW_MEM_CAM`: probably not viable; hide the
   module there.


## 7. Phases

1. (this branch) Core hook, module skeleton, palette flush, basic
   list view.  Builds for all cams; module builds ARM and Thumb.
2. qemu bring-up on one Digic 4 and one Digic 6+ cam; timing; fix
   what breaks.  Decide ARM vs Thumb.
3. Physical cam test (one D4/5 and one D6+), battery of menus,
   modules with menus (mlv_lite, dual_iso, file_man fallback).
4. Value widgets (switch / bar), submenu transitions, My Menu marks.
5. Move remaining classic-only screens over: help, transparent mode,
   customize, junkie.
6. Optional LVGL custom-draw API for entries; runtime fonts; HDMI.
7. Vendor LVGL, human rewrite / review per LLM policy, PR to dev.
