#!/usr/bin/env python3
"""Film looks for XPan (Tone base = Cineon log): 17^3 .cube files.

Usage: make_film_luts.py [OUTPUT_FOLDER]
Needs numpy, scipy and colour-science.  See README.md for the method."""
import os, sys
from film_model import *

# Inter-image effect (layers holding each other back): not published.  Set once so
# that the films made for natural colour, Portra 160/400 and Provia, keep the mean
# saturation of 113 real surfaces; every other stock uses the same value.
IIE_NEG, IIE_SLIDE = .60, .35
I = np.log10
NAMES = {                            # file name (6 characters, FAT32): film, kind, log H of 18% grey
 'PTR160': ('Kodak Portra 160', 'portra160', 'neg', -1.04),        # Kodak's Log H Ref
 'PTR400': ('Kodak Portra 400', 'portra400', 'neg', -1.44),
 'EKTAR':  ('Kodak Ektar 100', 'ektar100', 'neg', -.84),
 'GOLD':   ('Kodak Gold 200', 'gold200', 'neg', -1.14),
 'XTRA':   ('Fujicolor Superia X-TRA 400', 'xtra400', 'neg', I(14.5/400)),   # as Kodak's: 14.5/ISO
 'PRO400': ('Fujicolor Pro 400H', 'pro400h', 'neg', I(14.5/400)),
 'VELVIA': ('Fujichrome Velvia', 'velvia', 'slide', I(10/50)),     # ISO 2240: 10/ISO
 'PROVIA': ('Fujichrome Provia 100F', 'provia', 'slide', I(10/100)),
 'E100':   ('Kodak Ektachrome E100', 'e100', 'slide', I(10/100)),
 'K64':    ('Kodachrome 64', 'k64', 'slide', I(10/64)),
 'TRIX':   ('Kodak Tri-X 400, D-76', 'trix', 'mono', I(14.5/400))}
b = 10**((95-685)*.002/.6)           # as in build_tools/xpan_cineon_base_v7.py
lin = lambda c: np.clip((10**((c*1023-685)/300)-b)/(1-b), 0, None)
cineon = lambda l: np.clip((685+300*np.log10(np.clip(l, 0, None)*(1-b)+b))/1023, 0, 1)

def build():
    paper = Paper(); calibrate(paper, [Film(f, 'neg', h, IIE_NEG) for _, f, k, h in (NAMES['PTR160'], NAMES['PTR400'])])
    L = {}
    for n, (title, f, kind, h) in NAMES.items():
        if kind == 'mono': x = Mono(f, h, paper); run = x.out
        else: x = Film(f, kind, h, IIE_NEG if kind == 'neg' else IIE_SLIDE); run = chain(x, paper)
        L[n] = x, (lambda run: lambda rgb: encode(run(rgb)))(run)
    return paper, L

def cube(look, N=17):
    g = np.linspace(0, 1, N); B, G, R = np.meshgrid(g, g, g, indexing='ij')
    return look(lin(np.stack([R.ravel(), G.ravel(), B.ravel()], -1)))

if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else '.'; os.makedirs(out, exist_ok=True)
    for n, (x, look) in build()[1].items():
        v = cube(look); t, f = NAMES[n][:2]
        # WB: XPan sets the camera to it (Use LUT WB).  All are daylight films, and
        # the exposures are calculated for D55.
        open('%s/%s.cube' % (out, n), 'w').write('\n'.join(['TITLE "%s"' % t, '# XPan, Tone base = Cineon log; curves: %s' % C[f]['source'], '# WB: 5500 K',
            'LUT_3D_SIZE 17', 'DOMAIN_MIN 0 0 0', 'DOMAIN_MAX 1 1 1']+['%.5f %.5f %.5f' % tuple(r) for r in v])+'\n')
        print(n, t)
