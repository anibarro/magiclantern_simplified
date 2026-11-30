LVGL menu
=========

Experimental: draws the ML menu, and ML's text, with the LVGL
graphics library, for a more modern look.  Menus, navigation and
buttons are unchanged.  Delete ML/SETTINGS/lvgl_ui.en (or disable
the module) to get the classic menu back.

Classic look remains for: junkie menu, help browser, customize mode,
HDMI / RCA and upside down output, pages that draw themselves.

Runs on EOS M, 6D and M50.  Needs autoexec.bin and the .sym from the
same branch and build.  RAM: 117 kB code, 13 kB data, a 40 kB heap;
frees 47 kB of ML's fonts.  Not for low memory cams yet.

Build: ``./fetch_lvgl.sh`` once, then ``make`` (needs python3-pil).
Per cam steps: doc/lvgl_ui/DESIGN.md, section 5.

:Author: anibarro
:License: GPL; LVGL is MIT, the Montserrat font OFL
:Summary: Modern look for ML menus, using LVGL
