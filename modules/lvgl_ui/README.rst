LVGL menu
=========

Experimental: draws the ML menu with the LVGL graphics library, for
a more modern look.  Menus, navigation and buttons are unchanged.
Unload the module to get the classic menu back.

Some screens still use the classic look (junkie menu, help, LiveView
transparent menus, customize mode, pages that draw themselves).

RAM: 213 kB code (148 kB Thumb build), 7 kB data, plus a 40 kB
heap from the first menu open.  Not for low memory cams yet.

Build: ``./fetch_lvgl.sh``, then ``make`` (ARM) or
``make LVGL_UI_THUMB=y`` (Thumb).  See doc/lvgl_ui/DESIGN.md.

:Author: anibarro
:License: GPL; LVGL is MIT licensed
:Summary: Modern look for ML menus, using LVGL
