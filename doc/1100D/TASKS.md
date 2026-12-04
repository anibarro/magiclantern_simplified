# 1100D tasks

Branch `1100d-features` (from `lvgl_ui`).  Background: MISSING_FEATURES.md.
Dumps: `..\1100D_extras\` (ROM0.BIN, ROM1.BIN, RAM4.BIN), outside the repo.
Status: todo / doing / offline done (waits for a camera test) / done (camera-confirmed).

| # | task | status | notes |
|---|---|---|---|
| T1 | More RAM for the ML core (was 512 kB, 26 kB free) | done | MEMORY.md: candidate E, 608 kB at 0x318000-0x3B0000; T3-M01 passed; T3-M02 passed (DbgMgr moved, 608 kB untouched); T3-M04 passed: core at 0x318100, 608 kB, 123 kB free; Canon pool +512 kB |
| T1b | Move ML's BMP mirror (506 kB) out of Canon's AllocateMemory pool | todo | MEMORY.md section 3; depends on T1's free range |
| T1c | Module limit: `CONFIG_LOW_MEM_CAM` (only the 1100D) listed 16 modules; now 32 (+4.2 kB) | done | false warning fixed (da546542d); T3-M05: 17 modules listed, no warning |
| T2 | Ship `silent` so `pic_view` / `mlv_play` link | done | T3-M05: all three load, no linking error |
| T2b | Silent pictures save on the 1100D | parked | basics first.  SRM gives no buffer (T3-M06); shoot memory fallback captures a frame but the DNG save fails and the preview is often noise (T3-M07).  Work in `1100D_extras\T3-M08\silent-wip.patch` (fallback, exmem fix, diagnostic logs); T3-M08 not run |
| T3 | Debug tools back: `SHOW_GUI_EVENTS`, `SHOW_FREE_MEMORY`, `CONFIG_TSKMON`, `SHOW_TASKS`, `SHOW_CPU_USAGE` | done | T3-M09: all work; task list font unreadable at the LCD's 320x240 (T11) |
| T4 | Remaining size-only features: `STICKY_HALFSHUTTER`, `JUNKIE_MENU`, `FLEXINFO`, shutter count, CMOS temperature, image buffer / EDMAC info | done | T3-M09: info bars, shutter count, temperature, image buffers OK; sticky half-shutter not tried |
| T5 | `ARROW_SHORTCUTS` with the DISP key | todo | key codes via T3 |
| T6 | `REC_NOTIFY_BEEP` (has `CONFIG_BEEP`) | todo | |
| T7 | `mlv_lite` raw video in the zip | done | T3-M10: 720p 1424x480 25 fps and x5 1920x748 clips, no gaps, sound via `mlv_snd`; card ~20 MB/s limits length; x5 frame has a strip at the top (todo) |
| T8 | `CONFIG_EXPSIM` (ExpSim from ML) | todo | RE |
| T9 | `CONFIG_FRAME_SHUTTER_OVERRIDE` (fine shutter) | todo | RE, `FRAME_SHUTTER_TIMER` unverified |
| T10 | `crop_rec` registers for the 1100D | todo | largest |
| T11 | lvgl_ui on the 1100D: memory, 320x240 LCD readability | todo | first test with the current build; small fonts (task list) unreadable on the LCD (T3-M09) |
