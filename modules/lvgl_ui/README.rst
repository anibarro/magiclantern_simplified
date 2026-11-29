LVGL menu
=========

Experimental: draws the ML menu using the LVGL graphics library,
for a more modern look.  Menu contents, navigation and buttons are
unchanged; this only replaces the drawing.

Unload the module to get the classic menu back.  Some screens still
use the classic look (junkie menu, help, LiveView transparent menus,
customize mode, and menus that do their own drawing, e.g. file
manager).

Uses about 250 kB of RAM for code, plus a 64 kB LVGL heap, plus a
69 kB draw buffer while the menu is open.  Not recommended on low
memory cams.

To build, first run ``./fetch_lvgl.sh`` in this directory.

:Author: anibarro
:License: GPL; LVGL is MIT licensed
:Summary: Modern look for ML menus, using LVGL
