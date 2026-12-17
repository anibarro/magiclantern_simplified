MLP2 develop probe
==================

Records how Canon develops a RAW photo on the image engine, for the mlv_play hardware player.

:Author: Generated with Anthropic Claude for the MLP project
:License: GPL
:Summary: EOS M 2.0.2 only: log Canon's FourIn3OutDevelopPath recipe

Debug > MLP2 develop probe > Arm. Then take one RAW (or RAW+JPEG) photo
in photo mode within 60 s. The probe only reads what Canon passes to its
develop path (arguments, engine register lists, DMA setup) and writes
ML/LOGS/MLP2.LOG and ML/LOGS/MLP2.BIN. It does not drive any hardware.

EOS M firmware 2.0.2 only; every hooked ROM routine is fingerprinted first.

MLP3 develop test (same module): Debug > MLP3 develop test > SET in Live
View, close the menu and press Play; it starts after 1.5 s in playback. Runs Canon's photo develop job twice on a synthetic frame and writes
ML/LOGS/MLP3.LOG plus the output buffers MLP3A.YUV and MLP3B.YUV.
