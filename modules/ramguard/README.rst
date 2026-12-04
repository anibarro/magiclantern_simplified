RAM guard
=========

Test module for the 1100D (1.0.5 only).  Fills 0x318000-0x3B0000, RAM
the firmware should not use once the core moves Canon's DbgMgr log
buffer, with a pattern and checks it every second.  Changes and the
camera state are logged to ML/LOGS/RAMGUARD.LOG.  See
doc/1100D/MEMORY.md.

:License: GPL
:Summary: watch RAM the 1100D firmware should not use
:Authors: anibarro
