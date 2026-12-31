## Live Composite / Live Bulb

### New
- **Hardware merge:** the camera's image processor now merges every frame in about 0.12 s. The CPU needed 1.5 s (Live Bulb 2 s).
- **Shorter shutters:** 0.5, 0.8, 1 and 1.5 s are new, in Live Composite and in Live Bulb. Before, the shortest was 2 s (Live Bulb 2.5 s).
- Frames still follow each other without a gap, so moving lights leave trails without cuts.
- **Hardware merge** menu option (ON by default). When OFF, the CPU merges as in v0.5, and shutters below 2 s (Live Bulb 2.5 s) are raised to that.

### Improved
- With **Debug OFF** no log files are saved, as before, and now none of the diagnostic code runs either.
- The menu help, the included readme and the documentation are updated for v1.0.

### Notes
- Every session starts with a quick check of the hardware merge on a throwaway frame. If the check fails, the CPU does the merging with a longer shutter, and the screen says so.
- The Shutter setting goes back to 2.5 s once after the update, because the list of shutters changed.
- Dark frames are still subtracted by the CPU. After a Live Bulb with many short frames they take longer than the exposure itself, about 3 s per dark frame at 0.5 s.
- Tested on the camera: the hardware merge in Live Composite with 0.5 s frames and in Live Bulb. The 0.8, 1 and 1.5 s shutters use the same timing formula but have only run in the simulator. The Debug clean-up was made after the camera test and checked in the simulator: the pictures are identical bit for bit.

### Install
Canon EOS M, firmware 2.0.2. Copy `ML/modules/livecomp.mo` from the zip to the same folder on your Magic Lantern card, replacing the old one. Keep your `autoexec.bin`. `LIVE_COMPOSITE_README.txt` explains how to use it.
