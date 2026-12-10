LVGL based ML menu - study and design
=====================================

Branch: `lvgl_ui`.  Status: prototype; runs on physical EOS M, 6D and
M50 cams (2026-11-30; build steps in section 5).  Default builds are
unchanged: nothing here is enabled unless you build and load the
`lvgl_ui` module.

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
    int  (*frame_delay)(void);  // optional: ms to next animation frame
    int  (*animate)(void);      // optional: draw animations only
};
int  menu_renderer_register(struct menu_renderer *renderer);
void menu_renderer_unregister(struct menu_renderer *renderer);

void menu_get_view_state(struct menu_view_state *state);
void menu_get_entry_display_info(struct menu_entry *entry,
                                 struct menu_display_info *info);
int  menu_entry_is_visible(struct menu_entry *entry);
void menu_get_entry_help(struct menu_entry *entry,
                         struct menu_display_info *info,
                         char *help1, char *help2);
int  menu_get_entry_choices(struct menu_entry *entry, int *selected);
void menu_get_choice_string(struct menu_entry *entry, int index,
                            char *buf, int len);
```

`menu_get_entry_help()` shares the classic help logic (per-choice help
lines, `MENU_SET_HELP()` override, list of choices) through one static
helper, so every renderer shows the same help text as classic.
`menu_get_entry_choices()` / `menu_get_choice_string()` give the
choices under classic's pickbox rules (`CAN_HAVE_PICKBOX`), for a
pick list in edit mode.
`menu_view_state.audio_meters` tells renderers that ML's audio meters
cover the bottom of the screen; classic then shows only one help line.
lvgl_ui shows help, warning and help2 in a window that ends above the
meters, and scrolls it smoothly when the text doesn't fit.

**Frame timing.**  menu.c redraws on key presses and every 500 ms;
each redraw runs every visible entry's `update()`, which is what makes
a menu redraw expensive.  Animations need frames in between, but not
the updates.  So after each `redraw()` the core asks `frame_delay()`,
and `menu_redraw_task` waits for whichever comes first: a redraw
request, or that delay (capped to 20 ms min, i.e. 50 fps).  When the
delay runs out it calls `animate()`, which only runs LVGL's timers
and renders what they changed.  Everything stays in
`menu_redraw_task`, so LVGL needs no locking against other tasks and
menu.c's locking is unchanged.  With nothing animating the renderer
returns 0 and the task waits 500 ms as before: no idle cost.

lvgl_ui uses it for the help scroll (endless animation while the
text doesn't fit; between moves LVGL renders nothing) and the
selection bar sliding between rows (120 ms).

**Stats log.**  Built with `LVGL_UI_STATS=y` (or `LVGL_UI_PROFILE=y`),
lvgl_ui appends one line per menu session to
`ML/LOGS/LVGL_UI.LOG`: time open, CPU share, and for full redraws,
update redraws and animation frames the count, average and max time
and average pixels flushed.  So a cam test needs no notes, and ARM /
Thumb or Digic generations can be compared from the files.

Each frame kind's time is split, averaged per frame: `menu` (ML side:
update functions, our widget updates), `render` (LVGL timers,
animations and drawing into the draw buffer) and `flush`
(palette conversion and the writes to BMP VRAM), plus `fl`, flush
calls per frame.  The line also has the one-off `init` time (LVGL
init, palette table, building the widgets), and the VRAM / draw buffer
addresses, which tell whether they are cacheable.

First EOS M log (ARM, before the split): full redraws 283 ms average,
key press redraws 40 ms, animation frames 4 ms; about 0.6 to 0.75 us
per flushed pixel whatever the frame kind, so pixel work, not the
update functions, dominates.  The host test (x86) does a full redraw
in under 1 ms, with the flush loop alone the biggest single function
in gprof.  Suspects on the cam: byte stores to uncached BMP VRAM, and
the 8 kB data cache against a 69 kB draw buffer.

To find out, one build cycled 4 draw buffer / flush variants per menu
session (EOS M, ARM, 2 sessions each).  Flush cost per pixel, key
press redraws / full redraws:

| variant                               | flush us/px    | render us/px |
|---------------------------------------|----------------|--------------|
| byte store per pixel, 48 lines        | 0.24 / 0.25-0.40 | ~0.30      |
| 32 bit store per 4 pixels, 48 lines   | 0.16 / 0.14-0.23 | ~0.30      |
| convert line in cache, then `memcpy`  | 0.29 / 0.23-0.26 | ~0.30-0.44 |
| 32 bit stores, 12 lines (17 kB)       | 0.16 / 0.18-0.19 | ~0.59      |

Kept: 32 bit stores, 48 lines.  A smaller buffer doubles LVGL's
render time (4x the strips, each walking the widget tree again), and
the user saw tearing with the two slow variants: we write straight into
the visible BMP buffer, strip by strip, so a slower frame shows the
top-to-bottom update for longer.  Typical key press now: ~50 ms (menu
~13, render ~25, flush ~13).

Caveats: times are wall clock, so other tasks preempting
`menu_redraw_task` count too; identical full redraws ranged 160 to
330 ms.  The palette table took 204 ms of the first open (could be
precomputed at build time).  BMP VRAM was at 0x01307100 on EOS M, a
cacheable address (no 0x40000000 bit); unknown whether that region is
write-through, but ML has always drawn there.

Tearing could be removed without new RAM on Digic 4 / 5 by flushing
into Canon's idle BMP buffer and copying only the dirty area to the
visible one when the frame is done (classic copies the whole screen).

`menu_open()` calls the renderer's `open()` before setting
`menu_shown`: `piggyback_canon_menu()` floods redraws for 200 ms, and
with `open()` after it, those first frames were drawn by classic (seen
on an EOS M as the old menu flashing before the new one).

`menu_redraw_do()` asks the renderer first; on success it skips
classic drawing *and* `DOUBLE_BUFFERING`: LVGL never clears-then-draws
on the visible buffer, it composes in RAM and copies finished pixels,
so it doesn't flicker and doesn't need a full-screen copy per frame.

Classic still handles, for now: LiveView transparent mode (ISO / WB
adjust over LV), customize mode, junkie menu, the help browser, the
first-run warning screen, and any menu where an entry requests
`CUSTOM_DRAW_THIS_MENU` (e.g. file manager).  Each can be moved over
later, one at a time.  On `CONFIG_VXWORKS` cams the core refuses to
register a renderer at all (4-bit BMP, see risks).

### 4.3 Module (modules/lvgl_ui/)

- `lv_conf.h`: trimmed LVGL config.  `LV_OS_NONE`, builtin TLSF on a
  40 kB pool taken from ML `malloc` at first use, L8 rendering (8.4),
  only the formats / widgets used, dark default theme, asserts routed
  to a logging handler (never halt the cam).
- `lvgl_port.c`: display + tick glue.
  - LVGL draws palette indices straight into `bmp_vram()` (or Canon's
    idle BMP buffer, then copies finished areas, on Digic 4 / 5), with
    `BMPPITCH` as stride: no draw buffer, see 8.4.  Works on all cams:
    on RGBA cams the core's existing indexed -> RGBA conversion does
    the rest.  (Until 2026-11-29: RGB565 into a 69 kB buffer, converted
    by the flush callback; the sections below still describe that
    where they give its numbers.)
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

RAM budget: module code (Thumb / ARM, see README) + 7 kB static data
+ the 40 kB LVGL pool from the first menu open on.  Nothing else.

**Memory, classic vs LVGL** (EOS M build, 2026-11-29):

| | classic (core) | lvgl_ui ARM | lvgl_ui Thumb |
|---|---|---|---|
| code + const + static, always loaded | ~50 kB (menu.o 46 kB, menuhelp, menuindex) | 218 kB | 153 kB |
| extra while menu open | none (draws into Canon's BMP buffers) | 64 kB pool + 69 kB buffer | same |
| total with menu open | ~50 kB | ~350 kB | ~285 kB |

lvgl_ui comes on top of classic: menu.c stays in core as the model
and fallback.  Pool use: 37.6 kB peak on the 64 bit host test; the
cam's figure is in the stats log ("heap peak / total").

Where the module's code goes (ARM, after gc): LVGL core (objects,
styles, refresh, scroll, events) ~53 kB, SW drawing ~62 kB (of which
masks / rounded corners 6, box shadow 6, blur 4, arcs 2, images 7),
misc (anim, style, text, cache) ~27 kB, font 22 kB (const), widgets
(label) ~7 kB after disabling unused ones (was 16), theme 7 kB, flex
6 kB, image decoders + fs ~9 kB, our code ~9 kB plus 4 kB palette
table.

Options to shrink, with rough savings (ARM; Thumb code is ~0.7x):

| option | saves | cost |
|---|---|---|
| Thumb build by default | ~65 kB code | needs a cam test |
| pool sized from the cam's peak | ~20-25 kB while open | none |
| free LVGL (`lv_deinit()`, pool) on menu close | 64 kB while closed | rebuild widgets on every open |
| draw buffer 24 lines | 35 kB while open | render ~1.5x slower |
| no rounded corners / shadows (`LV_DRAW_SW_COMPLEX 0`) | ~18 kB code | square look |
| no default theme, style everything ourselves | ~7 kB | more code in lvgl_menu.c |
| no flex layout, place rows ourselves | ~6 kB | more code in lvgl_menu.c |
| ML's own RBF fonts through an LVGL font driver | 22 kB const | no anti-aliasing; same text size as classic |
| no animations | ~4 kB | no smooth scroll / slide |

Animations are cheap in memory (lv_anim plus our two users); their
cost is CPU, and only while something moves.

**Screen sizes.**  ML draws every menu on a 720x480 BMP canvas on all
DryOS cams (HDMI / RCA: classic scales or offsets that frame; the
renderer declines there and when the menu is upside down, see 4.2).
VxWorks cams (360x240, 4 bit) are refused.  So the layout fits
everywhere, but the physical LCD differs: e.g. 1100D (also the
`CONFIG_LOW_MEM_CAM`) has a 230k dot LCD, about 320x240.  Simulating
that (box filter 720x480 -> 320x240) the menu stays readable, but
Montserrat 20 and the dim gray help text come out thinner and smaller
than classic's large font.  Sizes in lvgl_menu.c are fixed pixels
(row 38, 9 rows, bars 48 / 80); deriving them from the font height
would let a larger font (or ML's fonts) change the layout by itself.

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

The module needs core changes from this branch (`struct
menu_renderer`, `menu_view_state`, text pages, TCC fixes), so build the
cam's core from the same branch, not only the module.  One `.mo` runs
on every cam.  On Linux or WSL, from the repo root:

```
cd modules/lvgl_ui
./fetch_lvgl.sh          # once: clones LVGL v9.6.0 into ./lvgl (gitignored)
cd ../..
make -C platform/6D.116                         # the cam's core: autoexec.bin, 6D_116.sym
make -C platform/6D.116 build/magiclantern.zip  # zip with the cam's modules
make -C modules/lvgl_ui                         # build/lvgl_ui.mo, ~130 kB
```

The fonts are generated at build time and need `python3-pil`.  The
platform directory names are in `platform/` (`EOSM.202`, `6D.116`,
...).

On the card (FAT32 or exFAT):

1. the zip's contents (`autoexec.bin`, `ML/...`), and the boot flag
   installer it carries if ML isn't on the card yet;
2. `lvgl_ui.mo` in `ML/modules/` (not in any cam's default module
   list);
3. an empty file `ML/SETTINGS/lvgl_ui.en`: enables the module, as the
   Modules menu does.  Delete it to get the classic menu back.

`autoexec.bin` and `ML/modules/<CAM>.sym` must come from the same
build: module.c checks the build stamp in the `.sym` and loads no
module if it doesn't match ("Modules not loaded: copy ...").  After a
core rebuild, always copy both.

With `LVGL_UI_STATS=y`, close the ML menu before switching off: the
module writes one line per menu session to `ML/LOGS/LVGL_UI.LOG` at
the close.  Off by default.

Tested on physical cams (2026-11-30): EOS M, 6D, M50.  Not yet: other
Digic 4 / 5 cams, low memory cams (1100D: core memory and the module's
RAM unknown), Digic 6 / 7 / X.

**M50: don't build it from this branch.**  This branch's M50 port is
upstream's: it still has the ROM backup that hangs the M50 at start
and lacks the start-up fixes of the `m50-platform` branch.  Build the
M50 from `m50-platform` with this branch merged in (local test branch
`lvgl_ui-m50`), and run `tools/m50/check_m50_build.sh <ROM0.BIN>`
there.  The M50 zip doesn't carry `lvgl_ui`: add it and the `.en` file
as above.

Profiling build (where the render time goes, appended to the stats
log; needs `CONFIG_TSKMON`, so not on e.g. 1100D):

```
make -C modules/lvgl_ui clean && make -C modules/lvgl_ui LVGL_UI_PROFILE=y
```

Clean when switching `LVGL_UI_PROFILE` or `LVGL_UI_THUMB`: the objects
don't depend on the flags, so a plain `make` keeps the old build.

LVGL is not vendored on this branch, to keep the history small while
this is experimental.  For merge, vendor a trimmed copy (only `src/`,
`include/`, `lvgl.h`, licence), like `tcc/`, so builds stay offline and
not tied to GitHub.

### 5.1 ARM or Thumb build

The CPU in every ML cam can run two instruction sets, and switch
between them at run time:

- **ARM**: 32 bit instructions.  16 registers, conditional execution,
  shifts folded into other instructions.  Bigger code, usually
  faster.
- **Thumb**: 16 bit instructions (Thumb-1).  Mostly r0-r7, few
  conditions, so a task often takes more instructions, but the code
  is about 30% smaller.  ARMv7 adds Thumb-2, which mixes 16 and 32
  bit instructions and is almost as fast as ARM.

The CPU knows which one it is running from bit 0 of the address it
jumps to: odd is Thumb, even is ARM.  `BX`, `BLX` and loading PC
from memory (`LDM` / `POP {pc}`) switch state; on ARMv5,
`MOV PC, LR` does not.  Calling between the two correctly is called
interworking.

| cams                         | CPU arch | can run              | ML core built as |
|------------------------------|----------|----------------------|------------------|
| Digic 4, 5 (550D, 5D3, EOS M) | ARMv5TE  | ARM, Thumb-1         | ARM              |
| Digic 6+ (80D, 200D, M50, R)  | ARMv7    | ARM, Thumb-1, Thumb-2 | Thumb-2          |

Modules are built once, for ARMv5TE, so one `.mo` runs on all cams.
That limits a module to ARM or Thumb-1; ARMv7 runs both unchanged.
A Thumb-2 build would need a second `.mo` for Digic 6+, against the
one-module-for-all-cams rule.

**Why it matters for lvgl_ui.**  LVGL is big, and module code stays
in RAM while the module is loaded:

| build                    | code   |
|--------------------------|--------|
| `make` (ARM, default)    | 222 kB |
| `make LVGL_UI_THUMB=y`   | 154 kB |

The 67 kB saved is about a quarter of what the module needs with
the menu open (code, 64 kB LVGL heap, 69 kB draw buffer), which may
decide whether it fits on low memory cams.  The cost is speed on
Digic 4 / 5: the hot paths are LVGL's pixel blending and
`flush_cb()`.  Not measured yet; qemu timing is meaningless, it
needs a physical cam.

**Which to use.**  Since 2026-11-30 the default is Thumb with the hot
drawing code in ARM (`LVGL_UI_THUMB ?= y`, `LVGL_UI_ARM_SRCS` in the
Makefile; 8.9): about 117 kB of code, and it runs on physical EOS M,
6D and M50 cams.  `make LVGL_UI_THUMB=n` builds all ARM.  The sizes in
the table above are from before the memory cuts of 8.9.  Thumb needed
core and TCC fixes for interworking (risk 2 in section 6), plus the
Digic 7 / 8 PLT fix of 8.9.

**What the Thumb build does differently** (`modules/lvgl_ui/Makefile`):

- compiles with `-mthumb -mthumb-interwork`;
- links the toolchain's Thumb libgcc, for helpers Thumb-1 code calls
  (`__gnu_thumb1_case_*` for switch tables, 64 bit multiply and
  divide) that core doesn't export;
- links the toolchain's Thumb newlib, so the module's own `strlen`,
  `memcpy` etc. don't depend on core's libc;
- strips the `.ARM.exidx` / `.extab` unwind tables those libraries
  bring, which TCC can't load.

**Switching between them**: the build doesn't notice the flag
changing, so clean first:

```
make clean && make LVGL_UI_THUMB=n   # ARM
make clean && make                   # back to the default (Thumb)
```

**Telling them apart**: Thumb function symbols have bit 0 set.

```
arm-none-eabi-nm build/lvgl_ui.mo | grep ' lvgl_ui_init'
00000001 t lvgl_ui_init     # Thumb
00000000 t lvgl_ui_init     # ARM
```

**Possible later: mixed.**  Interworking works now, so the few
speed-critical files (LVGL's software blending, `lvgl_port.c`) could
be built ARM and the rest of LVGL, most of the code and rarely run,
Thumb.  That keeps most of the size saving and little of the speed
cost.  Decide after timing both builds on a Digic 4 / 5 cam.


### 5.2 Host test (no cam, no qemu)

`modules/lvgl_ui/host_test/` builds the module and LVGL for the PC,
against stubbed ML headers and a fake `menu.c` with an ML-like menu
tree, and renders the states menu.c can be in (tabs, scrolling, edit,
submenu, warnings, audio meters, custom-draw fallback, close / reopen)
into the 8-bit ML buffer, saved as PPM with the real palette.  It
checks that only palette indices stable on all cams are written,
that nothing outside 720 px is touched, and that LVGL never asserts.

```
cd modules/lvgl_ui/host_test
make && ./build/host_test out    # PASS / FAILED, PPMs in out/
```

### 5.3 qemu (EOS M, Digic 5)

Upstream qemu-eos (`reticulatedpines/qemu-eos`, branch
`qemu-eos-v4.2.1`) emulates the EOS M GUI with these extras:

- ROM1 needs the patches from `magiclantern/cam_config/EOSM/patches.gdb`
  (`localI2C_Write` return 1, DL error), otherwise Canon startup loops
  on I2C and the screen stays gray.  They can be applied with gdb, or
  written into a private copy of ROM1.BIN (file offset = address -
  0xFF000000).
- Build ML with `make CONFIG_QEMU=y` (after `make clean` in the cam
  dir).  The emulation doesn't show LiveView, and only CONFIG_QEMU
  builds let the ML menu open from Canon's menu.
- Put `ML/LOGS/ROM0.BIN` and `ROM1.BIN` (full size) on the card image,
  else ML's first-boot ROM backup reads unmapped 0xF0000000 and qemu
  aborts.
- `ML/SETTINGS/LVGL_UI.EN` enables the module.  Use a fresh card
  image after a crash: ML skips loading modules after a crash during
  load, and the next run silently shows classic.
- Debugging: `-d int` logs exceptions (DryOS then stops the task
  silently, the GUI just freezes); `-d in_asm,nochain -dfilter
  ADDR+LEN` shows the code and the ARM / Thumb state at a PC.  The
  idle task waits in ROM at 0xff341660 with IRQs masked; seeing PC
  there means idle, not a hang.
- Keys: `m` (Canon menu), then `delete` (Trash, opens ML menu),
  arrows, `spc` (SET).  Screens via the monitor's `screendump`.

Run the same key sequence with and without `LVGL_UI.EN` and compare.


## 6. Risks and unknowns (to check before any camera test)

1. **Tested so far:** host test; qemu EOS M (Digic 5, ARMv5): module
   loads through TCC, registers, draws; navigation, tabs, edit mode,
   help lines, warnings, dimmed entries and rinfo match classic for
   the same key sequence; close goes to classic (first-run screen: a page since 2026-11-30, 8.7).
   **Not tested:** any Digic 4 or Digic 6+ cam (no ROM with working
   GUI emulation was available), timing on a real CPU (qemu timing is
   meaningless), physical cams.
2. Thumb in modules: no existing module uses Thumb.  The TCC loader
   handles the relocation types present (`R_ARM_THM_CALL`,
   `R_ARM_ABS32`, `R_ARM_CALL`, `R_ARM_JUMP24`), and the Thumb libgcc
   helpers are linked into the module, but function pointer
   interworking (core ARM code calling module Thumb callbacks via
   `blx`) must be verified in qemu.  Hence default ARM.
   **qemu result (EOS M): Thumb works after four fixes**, found in
   this order:
   1. The Thumb libgcc brings an `.ARM.exidx` unwind table.  ML's TCC
      is built without `TCC_ARM_EABI`, skips that section, then
      dereferences NULL for its `.rel.ARM.exidx` and crashes in
      `tcc_load_object_file()`.  Module: strip exidx / extab after the
      gc link.  TCC: fail the load cleanly instead.
   2. TCC rewrote every `BX Rm` marked `R_ARM_V4BX` into `MOV PC, Rm`
      (an ARMv4 workaround).  On ARMv5 that breaks returns from ARM
      libgcc code to Thumb callers.  TCC now keeps BX for
      `TCC_ARM_VERSION >= 5` (all ML cams); for ARM callers the two
      are equivalent (lua.mo has these relocs and still loads, runs).
   3. Core `strlen` / `strcpy` come from dietlibc's ARM asm, which
      returns with `mov pc, lr`: on ARMv5 a Thumb caller resumes in
      ARM state.  41 core functions tail call `strcpy` (menu update
      functions among them), so Thumb modules can't avoid it by not
      calling `strcpy` themselves.  Core now takes both from newlib
      (ARMv4T, `bx lr`), like memcpy / memset already.  Remaining
      `mov pc, lr` returns in core: newlib `setjmp` / `longjmp`, not
      reachable from menu code.
   4. The module links the toolchain's Thumb newlib for its own libc
      calls (strlen, memcpy...), +1 kB.
   ARMv7 cams (Digic 6+) aren't affected by 2 and 3: there `mov pc`
   in ARM state interworks.  After the fixes the Thumb and ARM builds
   give identical screens for the same key sequence in qemu (EOS M),
   with lua loaded too.  Default stays ARM (217 kB) until Thumb
   (150 kB) runs on a physical cam.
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
   the default cam list, and `menu_renderer_register()` refuses on
   `CONFIG_VXWORKS`, so they always get classic.
7. Memory on `CONFIG_LOW_MEM_CAM`: probably not viable; hide the
   module there.


## 7. Phases

1. (this branch) Core hook, module skeleton, palette flush, basic
   list view.  Builds for all cams; module builds ARM and Thumb.
2. qemu bring-up on one Digic 4 and one Digic 6+ cam; timing; fix
   what breaks.  Decide ARM vs Thumb.  Done on EOS M (Digic 5) only,
   see 5.3 and risk 1; Digic 4 / 6+ need ROMs with working GUI
   emulation.  Thumb works after core / TCC fixes (risk 2); ARM stays
   default until a physical cam test.
3. Physical cam test (one D4/5 and one D6+), battery of menus,
   modules with menus (mlv_lite, dual_iso, file_man fallback).
4. Value widgets (switch / bar), submenu transitions, My Menu marks.
   Done: pick list for choices in edit mode, submenu arrows,
   scrolling help.
5. Move remaining classic-only screens over: help, transparent mode,
   customize, junkie.
6. Optional LVGL custom-draw API for entries; runtime fonts; HDMI.
6b. Efficient display use, in order (see the stats log first):
   renderer driven frame timing (done); on Digic 6+ render straight
   into the RGBA OSD buffer and convert only dirty areas, instead of
   `refresh_yuv_from_rgb()` converting 720x480 per refresh; a UI
   palette on Digic 4 / 5 while the menu is open; EDMAC fills /
   copies through an LVGL draw unit; NEON blending needs an ARMv7
   module build.
7. Vendor LVGL, human rewrite / review per LLM policy, PR to dev.

## 8. Goal revised: LVGL as the whole ML UI

Ultimate goal (user, 2026-11-29): LVGL replaces all of ML's UI, not
only the menu.  That changes the memory accounting: what counts is
the whole UI stack, and LVGL must not duplicate anything ML keeps.

### 8.1 What ML's UI costs today (EOS M build, ARM)

| part | size | notes |
|---|---|---|
| menu drawing in menu.c | ~7 kB | `menu_display`, icons, selection bar, scroll bar, help lines, parts of `menu_redraw_do`; the other ~35 kB of menu.o is model, editing, keys, and stays |
| menuhelp.c | 2.4 kB | help browser |
| text / bitmap stack | ~22 kB | bmp.o 7.2 kB code + 4.4 kB bss, rbf_font.o 4.1, font_direct 1.1, chdk-gui_draw 0.9, ico.o 3.4 (icons) |
| info bars, notify, console | ~25 kB | flexinfo 6 kB code + 9.5 kB bss, lvinfo 3.9, notify_box 0.8, console 3.9 |
| RBF fonts in RAM | ~55 kB | term12 1.8, term20 5.4, argnor23 12 (1100D: arghlf22 11.5), argnor28 14.6, argnor32 20.7; loaded at boot |
| Digic 6+ only: indexed OSD buffer | 518 kB | `bmp_vram_indexed`, 960x540, `malloc` in bmp.c, converted to RGBA up to 20x/s by `refresh_yuv_from_rgb()` |

So about 110 kB on Digic 4 / 5, plus 518 kB on Digic 6+.

The fonts are not menu-only: every size has many users outside menu.c
(FONT_MED 369 uses in 69 files, FONT_LARGE 206 in 49, even FONT_MED_LARGE
is used by the LV info bars, Lua, module list, movtweaks).  Replacing
only the menu frees no font.  Montserrat in the module is pure
duplication.

Not UI in this sense, and they stay direct-to-VRAM whatever happens:
raster tools that compute pixels (zebras, peaking, false colour,
histogram / waveform / vectorscope plots, cropmarks, ghost; zebra.o
alone is 43 kB).  LVGL is not meant for per-pixel overlays, and an
LVGL canvas would cost a buffer.  LVGL owns widgets and text; raster
tools keep drawing into the same 8-bit buffer as today.

### 8.2 Consequences for the design

- One font set for everything.  Either LVGL reads ML's RBF fonts
  through an LVGL font driver (zero extra font RAM, today's look, the
  per-cam choice in `_load_fonts()` carries over, `bmp_printf()` /
  Lua / modules unchanged), or RBF is replaced by LVGL fonts loaded
  from card (`lv_binfont`): 1 bpp costs about the same RAM as RBF,
  2 bpp (anti-aliased) about 2x, 4 bpp about 4x, and `bmp_printf()`
  must then be reimplemented on them.  Start with the RBF driver.
- No RGB565 draw buffer.  LVGL can render 8 bit L8, and its RGB to L8
  conversion maps gray `v` to exactly `v` (77 + 151 + 28 = 256,
  `lv_color_luminance()`), so a theme colour given as gray(i) renders
  as ML palette index i.  Full-opacity fills and 1 bpp glyphs copy the
  value as is.  Only partial-opacity pixels (anti-aliased edges,
  translucent fills) would mix indices; LVGL lets us replace exactly
  those blends (`LV_USE_DRAW_SW_ASM` = `LV_DRAW_SW_ASM_CUSTOM`, macros
  `LV_DRAW_SW_COLOR_BLEND_TO_L8_WITH_MASK` etc.) with a palette-aware
  mix: index -> RGB (1 kB table), mix, RGB444 -> index (the 4 kB table
  we already have).  With direct render mode and the BMP pitch as
  stride (`lv_display_set_buffers_with_stride()`), LVGL draws straight
  into `bmp_vram()`: no 69 kB buffer, no flush conversion (~13 ms per
  key press on EOS M), same path on Digic 4 / 5 (Canon BMP) and 6+
  (ML's indexed buffer).  Unknowns: layers (widget opacity, transforms)
  would need L8 image blends too, so avoid them; tearing as classic
  (could use Canon's idle buffer on Digic 4 / 5).
- In core, not a module, once it is the whole UI: needed from boot,
  one LVGL instance and heap for all screens.  Check autoexec.bin
  size / load area limits per cam first (low-mem 1100D especially).
  Core is ARM today; Thumb for LVGL objects in core would need the
  interworking care of 5.1.
- Layout from font metrics, not fixed pixels.  With the cam's font
  choice (1100D: `CONFIG_LOW_RESOLUTION_DISPLAY` already picks
  arghlf22) the UI then scales to 320x240-class LCDs by itself.
- Animations stay a compile-time option: ~4 kB code, CPU only while
  something moves.
- Digic 6+ later: LVGL could render ARGB8888 straight into Canon's
  RGBA layer, and the 518 kB indexed buffer could go once the raster
  tools also draw RGBA.  That is the one place the full replacement
  can save memory overall.

### 8.3 Estimated cost, Digic 4 / 5

| | today's ML UI | LVGL, as on this branch | LVGL, lean (8.2) |
|---|---|---|---|
| code + const | ~55 kB | +212 kB ARM / +147 Thumb (incl. 22 kB font) | ~150-165 kB ARM / ~105-115 Thumb, replacing ~30-40 kB of ML UI code |
| fonts | 55 kB | 55 + 22 kB | 55 kB (shared) |
| buffers | none | 69 kB while drawing | none (palette tables 5 kB) |
| heap | - | 64 kB | sized from the cam log, ~40 kB guess |
| net vs today | - | ~+350 kB with menu open | ~+150 kB ARM / ~+100 kB Thumb |

Lean savings that are estimates until built: no RGB565 blend code
(~4 kB), no Montserrat (22 kB), rounded corners optional (~18 kB),
no default theme (~7 kB).

### 8.4 8 bit indexed direct rendering (the only path since 2026-11-29)

Started as a build option next to the RGB565 path; after the EOS M
test below it replaced it.

- lv_conf.h: `LV_COLOR_FORMAT_DEFAULT` L8, RGB565 support off, L8 on,
  `LV_USE_DRAW_SW_ASM` = custom with lvgl_l8_blend.h.
- lvgl_menu.c gets every colour through `lvgl_port_colour_hex()`:
  gray(nearest ML palette index).
- lvgl_l8_blend.h / `lvgl_port_l8_blend()`: colour fills with opacity
  or mask (glyph and corner edges) are mixed in palette space: index
  -> RGB (1 kB table), mix, RGB444 -> index (the existing 4 kB table).
  Over a transparent or unknown index the covering one wins.  Image /
  layer blends into L8 are counted (`l8 unhandled` in the stats log)
  and must stay 0: our UI uses no layers or images.
- Direct render mode with the BMP pitch as stride: LVGL draws only
  the dirty areas, in place.  Where menu.c double buffers (Digic 4 / 5,
  new `double_buffered` in `struct menu_view_state`) it renders into
  Canon's idle BMP buffer and `flush_cb` copies each finished area to
  the visible one, so no half drawn area is ever shown; on Digic 6+
  it draws into ML's indexed buffer, like classic.

Results:

| | RGB565 + flush | L8 direct |
|---|---|---|
| host test, full redraw / key press | 0.94 / 0.62 ms | 0.28 / 0.18 ms |
| draw buffer while open | 69 kB | none |
| code, ARM / Thumb | 212 / 147 kB | 213 / 148 kB |
| LVGL heap peak (qemu EOS M, 32 bit) | - | 25 kB of 61 kB |
| differing pixels vs RGB565 | - | ~0.7 %, anti-aliased edges only |
| unhandled blends | - | 0 |

Same pixels whether double buffered or in place (host test).

EOS M (ARM, LiveView, 109 s with the menu open, 2026-11-29):

| per frame | RGB565, 32 bit stores | L8 direct |
|---|---|---|
| key press: total | 49-62 ms | 43 ms |
| of which ML menu / LVGL render / write or copy | 13-15 / 24-31 / 12-16 | 11 / 30 / 2 |
| animation frame | 3.9-4.1 ms | 4.7 ms |
| render, per pixel | ~0.30 us | ~0.47 us |
| draw buffer | 69 kB | none |
| LVGL heap peak | - | 25.3 kB |
| unhandled blends | - | 0 |

About as fast per pixel overall: the conversion is gone, but LVGL's
own drawing is slower.  A guess, not verified: the BMP buffers may be
write-through cached, so LVGL's byte writes and read-modify-writes
cost more there than in a malloc'd buffer.  The win is memory: no
draw buffer, and the pool cut to 40 kB (32 kB left only ~13 % margin: TLSF overhead makes 28.8 kB usable).  First open also spent
303 ms building the palette tables (could be precomputed).

The earlier EOS M tests of this build (black screen and hang after
opening the menu, then a crash on LiveView zoom) were not this code:
only autoexec.bin had been updated, and the card's stale
`ML/MODULES/EOSM_202.sym` made modules call 39 moved menu.c
functions at their old addresses (lvgl_ui right after its first log
line, livecomp via `gui_menu_shown`).  The loader now refuses a .sym
from another build (`ml_build_stamp`, src/module.c).  Notes from that
investigation, kept for qemu's limits:

First EOS M test of the L8 build (2026-11-29): black screen right
after opening the menu, cam hung, battery pull.  What the card shows:
no crash log; `magic.cfg` was saved by the new build (a menu close
completed, most likely the classic beta warning screen, which the
renderer declines) but `LVGL_UI.LOG` got no line, so no L8 frame ever
finished in the session that hung.  Not reproduced in qemu, which
can't enter LiveView on EOS M (`menu.c`: "the emulation doesn't enter
LiveView"); with the user's settings and modules qemu stops earlier,
in livecomp's init (undefined instruction, likely hardware qemu lacks),
so that repro is not valid either.  A temporary event log written to
the card line by line (survives a hang) showed it stopped right after
the session start, before the first refresh; that and livecomp's zoom
crash led to the stale .sym above.  The log was removed with the RGB565
path.

### 8.6 LVGL's stated requirements vs ours

LVGL's requirements page (v9.6): flash > 64 kB, > 180 kB recommended;
static RAM ~2 kB; stack > 2 kB, > 8 kB recommended; heap
(`LV_MEM_SIZE`) > 2 kB, > 48 kB recommended with many widgets; display
buffer > 1 horizontal line of pixels, > 10 lines recommended; one
frame buffer (in the MCU or the display controller).

| | LVGL recommends | ours, RGB565 (removed) | ours, L8 (now) |
|---|---|---|---|
| code + const ("flash") | > 180 kB | 212 kB ARM / 147 Thumb | 213 / 148 |
| static RAM | ~2 kB | 6 kB | 7 kB |
| stack | > 8 kB | menu_redraw_task's 32 kB (existing) | same |
| heap | > 48 kB | 64 kB pool, 25 kB peak used | 40 kB pool, 25 kB peak |
| display buffer | > 10 lines (720 x 10 x 2 = 14 kB) | 48 lines, 69 kB | none |
| frame buffer | 1 | Canon's BMP buffer (exists anyway) | same |

What accounts for the differences:

- On a cam everything is RAM.  An MCU runs LVGL's code from flash and
  only counts RAM for data; ML loads the module's code into RAM.  So
  for us "flash" is RAM too: LVGL's recommended total is ~180 kB
  flash + ~64 kB RAM, ours is ~350 kB RAM (RGB565, ARM) or ~190 kB
  (L8, Thumb, pool at 40 kB).
- Code is bigger than "recommended" in the ARM build because ARM
  instructions are 32 bit, where LVGL's figures assume Cortex-M
  Thumb-2.  Our Thumb build (Thumb-1, ARMv5) is 30 % smaller and in
  line with the recommendation; Thumb-1 is less dense than Thumb-2
  and calls libgcc helpers.  Content-wise: Montserrat 20 at 4 bpp is
  22 kB of const, the default theme 7 kB, flex 6 kB, masks / shadow /
  blur / arc ~18 kB, image decoder and fs ~9 kB that the draw core
  pulls in although we draw no images.  Not used: LTO.
- Static RAM: LVGL's own is under 1 kB as stated; the rest is ours:
  the 4 kB palette table (RGB444 -> index), 1 kB index -> RGB table
  (L8 build), widget pointers and stats.
- Heap: the old 64 kB pool was larger than needed; the menu peaks at
  25 kB (about 100 objects: 9 rows x 5, tabs, pick list, help).  Now
  40 kB, ~30 % margin after TLSF overhead.
- Display buffer: 48 lines is above the recommended 10 on purpose:
  on EOS M 12 lines doubled render time.  The L8 build needs none,
  because it renders into the frame buffer that already exists.

**LVGL's "> 64 kB for the very essential components".**  The docs
don't define the set or say what it assumes (likely Cortex-M Thumb-2,
few widgets).  Our ARM build, sorted by what a minimal LVGL needs to
put text on a screen vs what our choices add (gc'd module, 2026-11-29):

| part | kB (ARM) | biggest files |
|---|---|---|
| essential: objects, styles, events, refresh, scroll, groups | 51.7 | lv_obj_pos 10.1, lv_obj_style 9.3, lv_refr 8.3, lv_obj_scroll 7.4 |
| essential: misc (areas, text, styles, timers, caches, math) | 23.9 | lv_area 3.5, lv_text 3.1, lv_cache_lru_rb 2.5 |
| essential: draw core + SW fill / border / text / blend | 23.6 | lv_draw_label 4.3, lv_draw_buf 3.4 |
| essential: label widget | 6.5 | |
| essential: stdlib (TLSF heap, string, sprintf) | 4.3 | |
| essential: display, input, tick | 4.0 | |
| essential: font engine | 2.5 | |
| **essential total** | **116.4** | about 80 kB as Thumb (x0.69), near LVGL's 64 kB for Thumb-2 |
| choice: masks / rounded corners, shadow, blur, arc, line, transform | 28.8 | |
| choice: Montserrat 20 (4 bpp) | 21.3 | |
| choice: images (decoder, fs, image draw, caches) | 18.4 | we draw no images |
| choice: flex layout | 5.8 | |
| choice: default theme | 5.2 | |
| choice: animations | 3.2 | |
| ours: lvgl_menu.c + lvgl_port.c | 16.3 | incl. 5 kB palette tables (bss) |
| **total** | **215** | |

Why unused parts are linked: the SW draw unit's dispatcher
(`lv_draw_sw.c`, the switch on `LV_DRAW_TASK_TYPE_*`) calls every
draw task type (box shadow, image, arc, line, blur, triangle, layer,
mask rectangle) whatever the UI uses, so `--gc-sections` can't drop
them.  `LV_DRAW_SW_COMPLEX 0` empties masks / shadow / arc (square
corners); images, blur, line and transform would need a small LVGL
patch or our own draw unit.  The font goes with the RBF font driver
(8.7 step 2).

**Screens still drawn by classic** (the renderer declines them, so the
classic code in menu.c stays for now): customize mode; the junkie
menu; the help browser; the first-run warning; menus with
`CUSTOM_DRAW_THIS_MENU` that give no text page (e.g. file_man); HDMI /
RCA output and the upside-down menu (classic scales or flips its
frame).  LiveView transparent mode and module About pages moved to the
renderer on 2026-11-30 (8.9).

**Fixed after the first L8 cam use (2026-11-29):**
- The row indicator was yellow for entries with an advice warning
  (e.g. livecomp's Dark frame ON) and red when not working.  Classic
  keeps the on / off icon and shows advice only as yellow help text;
  it dims "not working" icons.  The indicator now does the same
  (green / gray, dim green when on but not working).
- After the first open, the menu was empty (no rows, no tab selected)
  with ML's audio meters at the bottom, until a key moved to another
  tab.  Cause (reproduced in qemu, start tab Audio, no beta screen
  first): `menus_display()` doesn't only draw, it also settles the
  menu state (start tab, never an empty menu, My Menu / Modified
  rebuilds, `advanced_mode`); with a renderer drawing, that never ran,
  so the menu opened on Audio, all hidden in photo mode on EOS M.  Fix
  in core: `menu_prepare_view()`, called by `menus_display()` and
  before the renderer draws.  (A first guess blamed Canon drawing over
  the menu; wrong for this.)
- Others drawing on the screen while the menu is open: the meter rows
  are left out while the meters are shown and redrawn once they go.
  Anything else (`menu_redraw_flood()` lets Canon draw on the front
  buffer again after the menu opens; classic hides such things by
  repainting everything on every redraw) is caught by a 16 x 16 grid
  check on each menu redraw: double buffered, the visible buffer
  against our frame in the idle buffer, copying the whole frame only if
  they differ; on Digic 6+, the buffer against the grid we saved after
  drawing, redrawing all if it changed.  `overdrawn` in the stats log
  counts detections; not seen yet outside the host test's deliberate
  one.  (A first version copied the whole frame on every redraw,
  ~11-16 ms each: dropped.)
- ML's symbol codes 0x7F-0x9F (`SYM_*`: degree, micro, times,
  warning...) are not UTF-8; LVGL showed placeholder boxes.  They now
  map to the glyphs of our fonts (8.8), for the menu labels and for
  ML's text; ISO, f/, 1/, LV, DR, ETTR (RBF ligatures) become text.

### 8.8 LVGL fonts for all of ML, instead of RBF?

Possible, and not more RAM than today, if the fonts are made for ML
instead of LVGL's stock ones.  Measured (ARM objects, 4 bpp, LVGL's
stock Montserrat: ASCII plus ~60 FontAwesome icons of which we use
one or two):

| font | whole file | ASCII glyph bitmaps |
|---|---|---|
| Montserrat 12 | 11.2 kB | 2.7 kB |
| Montserrat 20 | 21.3 kB | 6.5 kB |
| Montserrat 24 | 28.0 kB | 9.2 kB |
| Montserrat 28 | 36.4 kB | 12.4 kB |
| Montserrat 32 | 44.8 kB | 15.7 kB |
| unscii 16 (1 bpp, monospace) | 2.5 kB | 1.7 kB |

ML's five RBF fonts are ~55 kB (1 bpp, but fixed size cells for 256
codes; argnor32 alone is 20.7 kB).  The same five sizes as LVGL fonts
with only what ML uses (ASCII, Latin-1 if wanted, the ~25 `SYM_*`
glyphs, a few icons), made with lv_font_conv:
4 bpp ~60-65 kB, 2 bpp ~35-40 kB (anti-aliased, and our palette blend
handles it), 1 bpp ~20 kB.  Loaded from the card (`lv_binfont`) they
cost no autoexec.bin space, only RAM, like RBF today.

What it takes:
- `bmp_printf()` and friends (hundreds of calls in core, modules and
  the Lua API) draw with RBF today.  A compatibility layer can render
  them with LVGL's font engine straight into the 8 bit buffer (glyph
  bitmap + the palette blend we already have), no widgets needed.
  Then rbf_font.c, font_direct and the RBF files go.
- Same nominal sizes and metrics for FONT_SMALL / MED / MED_LARGE /
  LARGE, or layouts written for RBF widths break.  The two terminal
  fonts (term12 / term20, FONT_SMALL is used ~90 times) are
  monospaced; they need a monospaced replacement (e.g. a DejaVu Sans
  Mono / unscii style font), Montserrat is proportional.
- The `SYM_*` codes map to Unicode code points in the new fonts.
- Per cam size choice (1100D, 320x240 class LCD) as `_load_fonts()`
  does today.
- Anti-aliased text costs more CPU than RBF bit copies; fine for
  menus and info bars, to be measured for the LiveView overlays drawn
  several times a second.

**First step, implemented (2026-11-30):** lvgl_ui draws ML's three
proportional font slots (FONT_SANS_23 / 28 / 32, i.e. FONT_MED,
FONT_MED_LARGE, FONT_LARGE) with LVGL fonts, for all of ML's text.

- Core (`rbf_font.c`, `bmp.h`): `font_set_glyph_backend()`.  A module
  gives a glyph drawing function and the width of each of the 256 ML
  codes; the slot keeps its height.  All of rbf_font.c's text code
  (alignment, justify, fill, multiline, clipping, widths) is unchanged:
  only `rbf_draw_char()` asks the backend first.  The RBF glyphs of
  the slot are freed; `NULL` reloads them from the card.
- Module (`lvgl_font.c`): Montserrat 20 / 24 / 28 (line heights 22 /
  27 / 30, slots 23 / 28 / 32).  At install, per font, a table from ML
  code to glyph id and width (SYM_* codes to their glyph or a short
  ASCII text).  Drawing reads the packed glyph bits directly and mixes
  them into `bmp_vram()` in palette space: no LVGL calls, no shared
  buffers, safe from any task.  Background fill, shadow (outline) and
  condensed as RBF does them.
- Fonts (`fonts/ttf_font.py`, run by the Makefiles, needs python3-pil):
  made from the TrueType fonts LVGL ships (scripts/generators/
  built_in_font): Montserrat Medium, DejaVu Sans for the one symbol
  Montserrat lacks (filled circle), FontAwesome for 3 icons.  ASCII +
  ML's symbols (degree, micro, plus-minus, times, infinity, bullet,
  ellipsis, (c), (R), TM, boxes, circle) + play / right / warning
  icons, 2 bpp, no kerning (ML's text never had it; ~3 kB per font).
  The menu uses the same 20 px font.  Sizes (ARM objects): 5.0 / 6.7 /
  8.6 kB, 20 kB in all, against 47 kB of RBF glyphs freed (argnor23,
  28, 32) and the 21 kB stock Montserrat 20 the menu carried.
- The palette table (RGB444 -> index) is now filled lazily, per colour
  used: building all of it took 200-300 ms on EOS M at first menu open.
- The two monospaced terminal fonts (FONT_SMALL = term12,
  FONT_MONO_20) stay RBF, decided 2026-11-30: they are small (term12
  1.8 kB, term20 5.4 kB in RAM), and the only monospaced font in
  LVGL's tree, unscii-8, is an 8 px pixel font: at 20 px it scales by
  2.5, blocky, and would save at most ~1.5 kB on term20, nothing on
  term12.  Worth redoing only when RBF goes entirely (then rbf_font.c
  goes too, ~4 kB); a monospaced TrueType font (e.g. DejaVu Sans Mono)
  would have to be added for that, ttf_font.py can make it.
- Latin-1 shows '?' (ML's strings are ASCII; adding it would cost
  ~60 % more per font).

### 8.9 Memory cuts, About pages, transparent mode (2026-11-30)

Module size (ARM, gc'd object, text + data + bss):

| step | kB | |
|---|---|---|
| fonts from TrueType (8.8) | 227.6 | |
| draw types we never use cut (`lvgl_trim.c`) | 196.2 | -31 |
| image decoders, file system, default theme cut | 169.2 | -27 |
| flex layout replaced by placing by hand | 163.4 | -6 |
| About pages, transparent mode added | 165.4 | +2 |

- `lvgl_trim.c`: LVGL's SW renderer calls every draw task type from one
  switch, so the linker kept shadows, images, arcs, lines, blur,
  triangles, layers and mask rectangles.  The module link wraps them
  (`--wrap`) to stubs that count calls ("unused draws" in the stats
  log; the host test fails if one is reached).  The same for
  `lv_fs_init()` / `lv_image_decoder_init()` / `lv_bin_decoder_init()`,
  which `lv_init()` calls even with no images.  No LVGL patch.
  `lv_deinit()` would trip over the missing caches; we never call it.
- Theme off: lvgl_menu.c styles every object itself.
- No flex: each part has a fixed size or one LVGL computes for its text;
  one `lv_obj_update_layout()` after the texts change, then plain
  arithmetic (tabs spread evenly, row parts from the right, the name
  taking the rest).  Host frames identical.
- LVGL objects now depend on lv_conf.h in both Makefiles (they were not
  rebuilt on a config change; the first theme-off build still had it).
- Kept: rounded corners.  `LV_DRAW_SW_COMPLEX 0` would save only the
  3.2 kB of masks still linked, and square everything.

Where it stands against classic (Digic 4 / 5, ARM):

| | classic | LVGL now |
|---|---|---|
| UI code + const | ~55 kB (8.1; ~7 kB of it menu drawing) | classic's, plus the module's 165 kB |
| fonts in RAM | 55 kB RBF | 20 kB in the module + 7 kB RBF (term12 / 20); 47 kB RBF freed |
| heap | - | 40 kB pool, from the first menu open on |
| net | - | about +160 kB |

**Update (2026-11-30, Thumb build, measured):** core +5.1 kB for this
branch's core changes (EOS M 536.5 -> 541.6 kB, 6D 561.9 -> 567.0 kB,
built at the branch point 142472e95 and now); module 117 kB code,
1 kB data, 12 kB bss; 40 kB pool (peak ~26 kB); 47 kB RBF freed.  Net
about +130 kB.

**Hidden cost, fixed:** ML's TCC loader reserves 10 kB more per
section with relocations (`tcc/tccrun.c`, `tcc_relocate()`: `offset
+= extra_ram + 10240`, a FIXME from a module that overflowed), and
module.c mallocs it all at once, which ML's allocator (> 2 MB) takes
from shoot memory.  The gc link left one section per function: 552
relocated sections, ~5.5 MB.  A second partial link
(`merge_sections.ld`) merges them into .text / .rodata / .data / .bss:
4 relocated sections, ~40 kB; the same relocations (2499, same types),
imports and symbols, +71 bytes alignment.  Probably also why the qemu
EOS M waited on a shoot memory allocation (below).  Confirmed on the
6D (Debug > Free Memory): with the merged module, shoot_malloc 32 MB,
0 used, shoot total 83 MB; the old module used extra shoot memory
(user, same screen).  Other modules don't have the problem: they have
3-5 relocated sections, and TCC loads all modules into one state,
merging sections of the same name, so they share a handful.  One
`.mo` for all cams, so every cam gets the fix with the module.

The floor is LVGL's essential part, ~105 kB ARM (objects, styles,
refresh, draw core, label, text, heap), more than all of classic's
drawing code.  Getting to "no more than today" needs, roughly in order
of gain:
1. Done: Thumb (5.1), the default since 2026-11-30: 165.4 -> 121.4 kB.
   Works on the user's EOS M (About page, transparent mode, menu);
   not yet tried on Digic 4.  The stats log line now starts with
   "arm" or "thumb", to compare timings.
2. The move into core, then removing classic's drawing code (menu
   drawing ~7 kB, then the info bars / notify / console ~25 kB once
   they are LVGL screens too) and the RBF engine (~5 kB) with its last
   two fonts.
3. The pool (not pursued, user decision: no teardown per open): 25 kB peak on EOS M in a 40 kB pool.  Smaller costs
   margin (TLSF overhead); freeing it on menu close needs LVGL torn
   down and rebuilt (`lv_deinit()`, so the trimmed caches must be
   handled), trading ~3 ms per open for 40 kB while closed.
With 1-3 the total comes to roughly today's.

**The move into core doesn't fit everywhere** (checked 2026-11-30).
ML's binary plus its bss must fit in the memory ML reserves at boot.
With `boot-d45-am` (100D, 1100D, 550D, 6D, 70D) that is a fixed patch
of Canon's AllocMem range: 512 kB (1100D, 100D...), 576 kB (550D,
600D-class), 592 kB (6D, 70D, 100D variant).  The 550D build uses
563.5 kB of its 576 kB today: 12.5 kB free.  LVGL in core is ~110 kB
(Thumb); removing classic's drawing code and RBF (~40 kB) doesn't
close that.  `boot-d45` cams (EOS M, 5D3, 650D, 700D...) take ML's size
from Canon's heap, so there it only costs Canon heap; Digic 6+ has room.
A module is loaded into ML's general heap instead, so it fits wherever
the classic UI does.  Options: (a) LVGL stays a binary loaded at boot
(the module, made mandatory when core is built for it), core drops
classic's drawing code; (b) core on boot-d45 / D6+ cams only, module
elsewhere; (c) enlarge the fixed reserve per cam (Canon heap patch,
per cam risk).

**Module About pages** (user report: the description overflowed into
the key / value lines; classic drew it with RBF metrics).  Core gives
renderers whole pages as text: `struct menu_text_page` (title, body,
footer) in `menu_display_info.page`, with `CUSTOM_DRAW_THIS_MENU`.
module.c fills it for the About and the technical info page.  lvgl_ui
shows the body in a window that scrolls up and down like the help text
(one shared scroller), the footer at the bottom.  Pages without text
(file_man) still go to classic.

The About page scrolls at a few frames per second on EOS M (user,
2026-11-30; animation frames 21-28 ms average, up to 237 ms): every
step re-renders the whole visible window, ~200k pixels of text.  That
is how LVGL scrolls (its software renderer has no pixel-copy scroll).
A pixel-copy scroll of our own (move the drawn rows, render only the
uncovered strip) was tried and dropped: it corrupted the text on the
cam.  The scrollers now use LVGL's own scrolling
(`lv_obj_scroll_to_y()` on a scrollable window, no scrollbar); smoother
scrolling needs faster rendering (8.7, speed).

**LiveView transparent mode** (ISO, WB etc. with LiveView behind).
Classic clears the screen to transparent, draws the histogram, the
selected entry, its warning at y 425, then ML's info bars and the Q
icon; and other tasks draw too while it lasts (zebras, peaking:
`menu_active_but_hidden()`).  Now:
- Core (`menu_renderer_draws_frame()`): the renderer is no longer
  skipped in this mode.  Core draws the histogram before it and the
  bars and Q icon after it, as classic does (shared helpers
  `menu_lv_draw_histogram()` / `menu_lv_draw_bars()`), straight to the
  visible buffer.
- lvgl_ui: the screen is transparent (palette index 0, `THEME_CLEAR`),
  no tabs or help bar; the selected entry is a card at its place in
  the list, its warning in a box right below.
- Port: "foreign rows" (audio meters) became an owned area,
  `lvgl_port_set_owned_area()`.  Only it is checked for overdraw and
  restored; in this mode it is just the card, so the histogram and
  overlays elsewhere are left alone.  On Digic 6+ an overdraw now
  redraws only the owned area, not the whole screen.
- Checked: nothing else uses Canon's idle BMP buffer while the menu is
  open in LiveView (flexinfo only in its developer editor, shoot.c only
  for the photo mode info screen).
- Host test: drawing outside the card stays, drawing over it is
  undone, the full menu comes back after.  Needs a cam test: qemu has
  no LiveView.

**Classic stays as the fallback** (user, 2026-11-30): with LVGL as a
boot-loaded module, removing classic's drawing code would save only
~12-15 kB of core (measured: of menu.o's 42.7 kB, ~30 kB is the model,
keys and editing the renderer uses), and classic is what keeps ML
usable when modules don't load.  So the LVGL UI stays a module.

**Render speed.**  Full redraws take ~200 ms of render on EOS M (0.3 ms
on the host); per pixel 0.47-0.6 us, against 0.30 us for the old RGB565
build into a malloc'd buffer, so the BMP memory costs ~1.5x but LVGL
itself is slow on this CPU.  `LVGL_UI_PROFILE=y` (lvgl_prof.c) wraps
LVGL's fill / border / label draws, the pixel blend, our palette
blend hook, glyph decoding and layout at link time and appends their
call counts and times to the stats log line.  Host (one test run):
labels 109 ms inclusive, blending 77 ms of which our palette hook 50,
glyph decoding 32, fills 35, layout 20.  Faster rendering makes scrolling
smoother.  The pool stays allocated while the menu is closed (user,
2026-11-30: tearing LVGL down and rebuilding it per open isn't worth
40 kB).

EOS M profile (Thumb, 98 s session, ~23 s rendering): labels 18.0 s
inclusive; our palette blend hook 9.6 s (58,543 calls, ~0.5 us per
pixel); glyph decoding 5.7 s (52,397 glyphs, 110 us each); layout
2.4 s; fills 2.2 s; ML's menu callbacks 0.07 s.  Two thirds in two
places, both ours to fix:
- Glyph decoding: LVGL's generic 1/2/4/8 bpp decoder divides
  (`shift / bpp`) per source byte, a library call on ARMv5.  Our fonts
  now point to `ml_font_get_bitmap()` (lvgl_font.c), a 2 bpp decoder
  with the same output, 4 pixels per source byte.  Host: 3.8x faster.
- Palette blend: one call blends one colour over a nearly constant
  background with few alphas, but each mix went through RGB and the
  palette table (divisions by 255: library calls in Thumb-1).  A small
  per-call cache of (background, alpha) -> index.  Host: 1.9x faster.
Host frames identical.

**Why it was slow, overall** (2026-11-30): ordinary code runs ~80x
slower than on the host PC (object creation: 2.5 vs 196 ms), as
expected for a ~150 MHz class ARM9 with 8 kB caches sharing the CPU
with LiveView; the MPU setup is fine (RAM below 256 MB cached,
write-back, read from CP15).  Thumb-1 costs up to 1.8x in tight loops
only.  The big factor was volume: a key press changed a few thousand
pixels but LVGL redrew ~80k, then 4-6 selection bar slide frames of
~40k each (both rows with their text), 150-200 ms of CPU per key.
Now: the bar jumps (`HIGHLIGHT_SLIDE` 0), the per-pixel code is ARM in
the Thumb build (+5 kB), and labels in our fonts are drawn in one pass
(`lvgl_font.c`, `--wrap=lv_draw_sw_label`): LVGL still lays the text
out (`lv_draw_label_iterate_characters()`), each glyph goes from its
2 bpp data straight into the frame with the same clipping and palette
mix, no mask buffer, no generic blend.  Host frames identical.

EOS M after these (Thumb + ARM hot path, 81 s session): key press
33 ms (menu 6, render 25, flush 2), animation frame 15 ms; labels
12.4 s of ~16.5 s rendering, almost all of it the About page scroll
(below); palette hook 0.4 s, glyph decoding 0.

**About page scroll and LVGL's long text hint** (2026-11-30).  LVGL's
standard scrolling moves the column and redraws the whole window, so
each 1 px step (25 px/s) redraws ~210k px, ~1000 glyphs: ~11 ms of
labels per step on EOS M.  `LV_LABEL_LONG_TXT_HINT` (the label keeps
where its visible lines start) doesn't help: LVGL uses it only for
labels taller than 1024 px scrolled above the screen, and the host
profile (`text lines`, `lv_text_get_next_line()`) puts line breaking
at ~14% of the label time per step; the rest is drawing the glyphs.
Left off.  Drawing less per step would mean copying the unchanged
pixels (tried, 8.9 above: wrong with double buffering, reverted) or
a pre-rendered body (a 680 x body height buffer, too big for the
heap).  At ~15 ms per step against one step per 40 ms, the
scroll keeps up on EOS M; smoothness still to be judged on the cam.

**First open and later opens** (2026-11-30).  First open on EOS M:
~196 ms init (LVGL, display, ~110 objects) plus ~395 ms for the first
frame (including ~40 ms of the profiling bench).  On the host the
same takes ~3 ms, and timing it split there misleads: first-time code
is dominated by cold page faults.  Tried LVGL's standard
`lv_display_enable_invalidation()` off while building and filling the
first frame (everything is redrawn anyway): no change on the host
(4.2 ms both, min of 8 runs), reverted.  A later full redraw (every
menu open) on the host: 0.5 ms, labels 58%, fills 15%.

Camera timings are wall clock.  The bench saw the same ARM loop take
4.5 ms and 17.7 ms in two runs, so other tasks (LiveView, Canon's GUI)
take a large and varying share while we render.  The profiling build
now measures it: ML's task monitor (`CONFIG_TSKMON`, on by default;
not on e.g. 1100D, so the profiling build won't load there) adds up
each task's run time at task switches; between our frame start and
end, what other tasks ran is time taken from us
(`lvgl_prof_frame_start/end()`, "others in our frames" with the top
4 tasks).  Also "port init" and "build ui" split the init.

EOS M result (LiveView, 49 s session; the EOS M menu only opens in
LiveView): other tasks ran ~43% of our frame time.  Key press 50.9 ms
wall, 22.2 ms of it others; animation step 30.4 ms, 12.7 others; so
ours is ~29 ms per key press and ~18 ms per scroll step.  Top: AeWb
2.2 s, Evf 1.8 s, LVICV 1.2 s, CtrlSrv 0.9 s: Canon's LiveView
pipeline, higher priority than ML's menu task.  Build ui 190 ms,
port init 0.9 ms.  Line breaking 14% of label time, as on the host.

**Pausing LiveView while the menu is open: no.**  The opaque menu
hides the LiveView image, so `PauseLiveView()` (powersave.c,
`PROP_LV_ACTION` 1) would give that ~43% back.  But:
- With `FEATURE_POWERSAVE_LIVEVIEW` (all cams), while LiveView is
  paused `handle_common_events_by_feature()` takes every key press
  as a wakeup before `handle_ml_menu_keys()` sees it, and powersave
  then resumes LiveView: the menu would stop getting keys.
- `ResumeLiveView()` waits for the property change (up to 1 s), the
  display, the zoom and an LV frame, on every menu close.
- Not while recording (ML's menu is usable then), not in transparent
  mode, not in Canon's menu or play mode; menu entries that read
  LiveView state would see it paused.
So it would mean core key routing changes and a slower, black close
for ~20 ms per key press.  Raising the menu task's priority over
these tasks risks LiveView and recording instead.  The time left
that is ours is mostly drawing glyphs.

**Faster glyph pixel loop** (2026-11-30).  Host: glyph pixels are ~2/3
of label time (the same frames with the pixel loop skipped), LVGL's
per character work the rest.  The loop now decides the colour once
per label (a per label table of blends by background) and reads the
2 bit values from a running byte, 4 empty pixels per zero byte;
frames identical.  ARM code per pixel: ~11 instructions empty
(was ~17), ~16 inked (was ~25).  EOS M, LiveView, 47 s session
(sessions differ, so normalised): label time per line of text
drawn (`text lines` calls) 1.4 ms, was 2.9; our own time per scroll
step 10.3 ms, was 17.7 (others again ~40% of the wall time); labels
61% of rendering, were 80%.  Key presses changed twice the pixels
of the last run, ~0.29 us of our time per pixel, was ~0.31.

**First Digic 8 cam: M50** (2026-11-30).  Built from a local branch,
`lvgl_ui-m50` (m50-platform with lvgl_ui merged: this branch's M50
port lacks m50-platform's start-up fixes and still has the ROM backup
that hangs it); M50 build gate and ROM check pass.  Two core fixes,
both on lvgl_ui:
- TCC read `s1->plt->sh_addr` for every `R_ARM_THM_CALL`, with
  `s1->plt` always NULL when loading modules: address 0x2C.  Readable
  on Digic 4/5 (MPU), a data abort on Digic 7/8, where Canon leaves VA
  0x0000-0x0FFF unmapped (M50 ROM0 MMU table).  Only Thumb module code
  has these relocations, so on the M50 the module task died in
  `tcc_relocate()`: no module loaded, empty Modules menu.  Found with a
  load log (test branch only).
- Renderer animation frames now set `ml_refresh_display_needed` on
  `FEATURE_VRAM_RGBA` cams, as menu redraws do; else scrolling showed
  only at the next redraw.
The menu works on a physical M50 (Thumb module, single buffered path,
ARMv7): key press 3.5-5 ms, scroll step 3.9 ms, first open 109 ms
(EOS M: ~36, ~15, ~550).  Same problems as classic there, both M50
platform issues: Canon's UI flashes every ~2 s (`CONFIG_MENU_TIMEOUT_FIX`
re-requests Canon's dialog, which redraws into the RGBA layer ML shares
with it), and LiveView adjust mode doesn't work properly.

**6D** (2026-11-30, Digic 5, fixed reserve: core 567 of 592 kB, 38 kB
free).  Built from lvgl_ui as is; works well on a physical 6D, "much
smoother than on the EOS M" (user).  Two sessions: key press 29-31 ms
(~90k px), scroll step 11-12.5 ms (70-82k px), first open 273-343 ms;
~0.15 us per pixel, half the EOS M's ~0.30, also in movie LiveView
(as the EOS M runs).  Not explained yet: the profiling build's bench
and "others in our frames" would show whether it's the CPU / memory
or less time taken by Canon's LiveView tasks.

qemu EOS M stopped opening ML's menu on 2026-11-30 (classic too, and
with the module of an earlier passing run): ML's module loading waits
on a Canon memory allocation (srm) that never returns.  Not a code
problem; not investigated further.

### 8.7 Next steps, in order, each reporting its memory cost

1. Done: L8 is the only path, `LV_MEM_SIZE` 40 kB (64 kB in the 64 bit host test).
2. Done: ML's text in LVGL fonts (8.8); the two monospaced fonts stay
   RBF (8.8, too small to gain from).
3. Done: layout from the font's line height (`layout_init()`); a
   24 px font re-flows to 8 rows.  Done (2026-11-30): the font per
   cam.  Core sets `menu_view_state.low_res_display` from
   `CONFIG_LOW_RESOLUTION_DISPLAY` (1100D among maintained cams), the
   module then builds the menu with the 24 px font, which it already
   has (classic uses a bolder font there; a bold one would add its
   glyphs).  Tabs scale with the font, as many as fit (6 instead of
   7).  Host test `HOST_LOW_RES=1`, viewed box-filtered to 320x240:
   readable, names no longer cut.  Other cams draw exactly as before
   (all 35 host frames identical).  ML's own text (`lvgl_font.c`)
   still maps FONT_MED to 20 px on all cams.  Needs a 1100D to test.
4. Done: memory cuts to 165 kB ARM / 121 kB Thumb (8.9), Thumb the
   default.
5. Done, untested on a cam: module About pages and LiveView transparent
   mode (8.9).  Customize mode, junkie menu, help browser: each adds
   module code while classic's stays in core, so worth doing together
   with the move into core, when classic's drawing code can go.
   Done (2026-11-30), as text pages, no new module code; both work on
   a physical EOS M:
   - First-run warning: `menu_view_state.page` (menu.h), set by core
     while `beta_should_warn()`, from `beta_warning_page()`
     (menuhelp.c, the same lines classic's `draw_beta_warning()`
     prints).  The renderer shows it over the whole screen, no tabs;
     core draws no LiveView overlays meanwhile.  Host test: the first
     key brings the menu back pixel for pixel.
   - file_man, viewing a plain text file (no handler of its own): the
     first 1 kB as a page, reloaded every second like the classic
     view.  Files with a handler (images, MLV...) stay classic.
   - Left classic: "Show tasks" and "Allocated memory" (debug tables,
     columns need a monospaced font), dev_tools modules, the script
     module's preview (not in the default module list).
6. Then plan the move into core (`CONFIG_LVGL_UI`, per cam), the
   `bmp_printf()` / info bar / notify box migration, and what stays
   direct-to-VRAM.
