#!/usr/bin/env python3
"""Regenerate mlp_icons.h from mlp_icons.svg (Inkscape and Pillow, host only)."""
from io import BytesIO
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from PIL import Image

root = Path(__file__).resolve().parent
defs = (root / "mlp_icons.svg").read_text().split("<defs>", 1)[1].split("</defs>", 1)[0]
out = [
    "/* Generated from mlp_icons.svg by gen_icons.py. GPL-2.0-or-later. */",
    "/* Four 2-bit coverage values per byte, low bits first. */",
]
with TemporaryDirectory() as td:
    for name in ("prev", "play", "pause", "next", "trash", "clips", "exit", "volume", "mute"):
        size = 36 if name in ("play", "pause") else 24 if name in ("volume", "mute") else 32
        svg = Path(td) / "icon.svg"
        svg.write_text(
            f'<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" '
            f'width="{size*4}" height="{size*4}" viewBox="0 0 24 24"><defs>{defs}</defs>'
            f'<use xlink:href="#{name}" color="#ffffff"/></svg>'
        )
        png = subprocess.check_output(
            ["inkscape", str(svg), "--export-type=png", "--export-filename=-"],
            stderr=subprocess.DEVNULL,
        )
        alpha = Image.open(BytesIO(png)).convert("RGBA").getchannel("A")
        alpha = alpha.resize((size, size), Image.Resampling.LANCZOS)
        assert alpha.getextrema()[1] >= 220
        out.append(f"static const uint8_t mlpu_icon_{name}[{size}][{size//4}] = {{")
        for y in range(size):
            values = [(alpha.getpixel((x, y)) * 3 + 127) // 255 for x in range(size)]
            packed = [sum(v << (2*i) for i, v in enumerate(values[x:x+4])) for x in range(0, size, 4)]
            out.append("    { " + ", ".join(f"0x{v:02x}" for v in packed) + " },")
        out.append("};")
(root / "mlp_icons.h").write_text("\n".join(out) + "\n")
