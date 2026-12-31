Live Composite
==============

Olympus-style Live Composite and Live Bulb: continuous light painting, or a bulb exposure you watch building up, with LCD preview and RAW DNG output.

:Author: LC1 prototype authors; module port assisted by OpenAI Codex; full-res composite assisted by Anthropic Claude
:License: GPL
:Summary: Full-sensor live composite / live bulb with DNG for EOS M 2.0.2

Full-sensor (5208x3478) composite, 0.5-60 s shutter (hardware merge OFF:
from 2 s), RAW DNG. Live Composite: brightest pixel wins (LVFRnnnn). Live
Bulb: frames add up like one bulb exposure (LVBLnnnn), no column stripes.
Movie M, fixed ISO/WB, x1 view, FPS override OFF. ISO and aperture on the
camera, the shutter in this menu. Preview only ON: one frame, nothing saved.
SET starts, SET stops and saves in DCIM/LIVE (LOG/CSV only with Debug ON).
Dark frame ON: cover the lens at the end; dark frames are subtracted.
Save unprocessed ON: also LVBR/LVCR and the dark frames LVDK/LVCK.
File format: DNG, DNG + MLV or MLV (one frame, for MLV App/mlv_dump).
Base frame first (Composite): SET takes the base, SET again starts.
Reboot only if Status says Reboot. See INSTALL.txt for details.

Standalone module
-----------------

Standard ML RAW, FPS, display and key callbacks are used; no other module or
modified core is required. Full-res mode temporarily hooks four fingerprinted
EOS M 2.0.2 sensor-configuration functions while it runs, and with Debug ON
Canon's AbortEDmac for a diagnostic trace (see FULLRES.md).
Camera-specific assumptions are selected at runtime after a model/firmware
check. No platform headers or camera-specific compiler flags are used.
See DEVELOPMENT.md for conventions, validation and AI-generation disclosure.

Build with the normal ML toolchain: make -C modules/livecomp.
The optional repository build_tools/build_livecomp.sh runs host checks and
validates imports against an unmodified EOSM.202 core before packaging only
livecomp.mo. The validation core is never included in the install ZIP.

Validation
----------

Camera-tested on an EOS M 2.0.2: full-res composites with 2, 2.5, 3, 4, 5, 6
and 10 s shutters (LCM23-LCM64), exact merges, LCD preview, focus-pixel fix,
white balance and DNG. Live Bulb: 2.5, 3, 4, 6, 15 and 50 s frames (LCM55-LCM66,
2.0-2.3 s per added frame), column correction, dark-frame subtraction (in place
and with Save unprocessed) and single-frame bulbs; composite dark frame
(LCM61, 6 s); the LCM62/63 start-up delay against the recurring partial
frame (confirmed). LCM64: ARM merge (1.5 s per frame), preview copy by EDMAC.
LCM65/66: ARM Live Bulb add (2.0 s). LCM67/68: DNG 1.9 s, MLV 0.9 s.
LCM72: hardware merge, sessions with 0.5 s frames. LCM74: hardware dark
frames (simulator only so far). Host tests cover the register rewriting, a
simulated session (incl. dark frames, the late timer latch, a simulated
Canon abort), the merge/sum/subtract kernels, the column correction, the
DNG and MLV writers, the key gating and the ARM structure layouts.

Documentation
-------------

- INSTALL.txt: installation and use.
- HOW-IT-WORKS.md: the implementation.
- HARDWARE-MERGE.md: how the image pipeline merges frames, and what did not work.
- FULLRES.md: the chronological development log with camera results.
- DEVELOPMENT.md: conventions, build, checks, provenance.
