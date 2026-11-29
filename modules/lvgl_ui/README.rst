LVGL menu
=========

Experimental: draws the ML menu with the LVGL graphics library, for
a more modern look.  Menus, navigation and buttons are unchanged.
Unload the module to get the classic menu back.

Some screens still use the classic look (junkie menu, help, LiveView
transparent menus, customize mode, pages that draw themselves).

RAM: 217 kB code (150 kB Thumb build), plus 64 kB heap and 69 kB
draw buffer while the menu is open.  Not for low memory cams.

Build: ``./fetch_lvgl.sh``, then ``make`` (ARM) or
``make LVGL_UI_THUMB=y`` (Thumb).  See doc/lvgl_ui/DESIGN.md.

:Author: anibarro
:License: GPL; LVGL is MIT licensed
:Summary: Modern look for ML menus, using LVGL
