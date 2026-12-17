# mlv_play ROM search helpers

Used to find the develop/resize paths listed in modules/raw_video/mlv_play/MLP.md.
`ROM1=/path/ROM1.BIN python3 -I xr.py` builds /tmp/re/xref.pkl (literal-pool and ADR references).
`q.py "<string>"...` prints each string's address, the code referring to it and the enclosing function.
`dis.py <start> <end>` disassembles a range with literal and string annotations (needs arm-none-eabi-objdump).
The ROM itself is never committed.
