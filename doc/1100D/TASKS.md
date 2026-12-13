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
| T5 | `ARROW_SHORTCUTS` with the DISP key | doing | tests/T3-M88.md; which code DISP sends is read from its debug log |
| T6 | `REC_NOTIFY_BEEP` (has `CONFIG_BEEP`) | todo | |
| T7 | `mlv_lite` raw video in the zip | done | T3-M10: 720p 1424x480 25 fps and x5 1920x748 clips, no gaps; `mlv_snd` audio blocks are silent (T12); card ~20 MB/s at 48 MHz, 36 MB/s at 96 MHz; x5 strip at the top = raw rows 16-45, skip_top 46: T3-M13 x5 clip 1280x718, no strip |
| T8 | `CONFIG_EXPSIM` (ExpSim from ML) | todo | RE |
| T9 | `CONFIG_FRAME_SHUTTER_OVERRIDE` (fine shutter) | todo | RE, `FRAME_SHUTTER_TIMER` unverified |
| T10 | `crop_rec` registers for the 1100D | todo | largest |
| T11 | lvgl_ui on the 1100D: memory, 320x240 LCD readability | doing | T3-M13: the LCD filters both halves alike (no position effect); LCD-grid text (`lcd_printf`, 40x20, term12) and the paged task list readable on the LCD (user); other ML screens still use BMP fonts |
| T12 | Audio input: meters still, `mlv_snd` silent | done | input never powered: `SoundDevActiveIn` / `PowerMicAmp` stubs + meter power-up; T3-M12: meters move, MLV and MOV clips have sound |
| T13 | "Busy....Please wait." always on in LiveView | parked | T3-M12: Busy while `mlv_lite` holds its SRM buffer (one 21.9 MB buffer); gone with "Use SRM memory" off; user: leave as is |
| T14 | `sd_clock`: EOS M options on the 1100D | done | no UHS-I; T3-M13: clock read-back and card name OK, chunk test 2 MB 30.5 MB/s vs 8 MB 37.1 MB/s; T3-M14: "Write chunk 8 MB" option, 1280x720 14-bit RAW records 2.5x longer (533 vs 215 frames), Canon MOV/JPG fine (doc/1100D/SD_CLOCK.md) |
| T15 | `edmac_cleanup` branch, `mlv_lite` locking | done | 1 s timeout + AbortEDmac on a stuck copy in `mlv_lite`; T3-M13: normal recording unchanged (3 clips, no gaps); timeout path not provokable; lock still held for the whole recording (doc/1100D/EDMAC_MLV_LITE.md) |
| T16 | RAW video preview squeezed, wrong 16:9 height | done | 720p reads 3x3 on the 1100D (raw 1496x967) but `raw.c` assumed 3x5; T3-M13: 1280x720 16:9, normal preview |
| T17 | Manual exposure in movie mode (Canon: auto only) | done | ML's Expo > "Expo. Override" (`FEATURE_EXPO_OVERRIDE`): shutter / ISO / aperture from the ML Expo menu; T3-M15: user: works perfectly |
| T18 | Lossless RAW video (`lossless.c` on DIGIC 4) | blocked | same TwoInTwoOutJpegPath as the 700D; 1100D branch in `lossless.c` (resources, register list without EDMAC entries, size register), `lltest` module, `mlv_lite` formats unhidden; T3-M16 hung in LockEngineResources (LiveView holds part of the list), T3-M17: LiveView runs two blocks of the raw encoder route (C0F08 0x540, C0F0D) every frame, so the CR2 route cannot run in LiveView (doc/1100D/LOSSLESS.md) |
