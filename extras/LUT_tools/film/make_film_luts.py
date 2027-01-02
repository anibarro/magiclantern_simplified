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
# Made for 3200 K (tungsten); all others are daylight films, calculated for D55
T = {'5219', 't320', 't64'}
NAMES = {                            # file name (6 characters, in full on FAT32): film, kind, log H of 18% grey, ISO
 'PTR160': ('Kodak Portra 160', 'portra160', 'neg', -1.04, 160),   # Kodak's Log H Ref
 'PTR400': ('Kodak Portra 400', 'portra400', 'neg', -1.44, 400),
 'EKTAR':  ('Kodak Ektar 100', 'ektar100', 'neg', -.84, 100),
 'GOLD':   ('Kodak Gold 200', 'gold200', 'neg', -1.14, 200),
 'XTRA':   ('Fujicolor Superia X-TRA 400', 'xtra400', 'neg', I(14.5/400), 400),   # as Kodak's: 14.5/ISO
 'PRO400': ('Fujicolor Pro 400H', 'pro400h', 'neg', I(14.5/400), 400),
 'VELVIA': ('Fujichrome Velvia', 'velvia', 'slide', I(10/50), 50),     # ISO 2240: 10/ISO
 'PROVIA': ('Fujichrome Provia 100F', 'provia', 'slide', I(10/100), 100),
 'E100':   ('Kodak Ektachrome E100', 'e100', 'slide', I(10/100), 100),
 'K64':    ('Kodachrome 64', 'k64', 'slide', I(10/64), 64),
 'TRIX':   ('Kodak Tri-X 400, D-76', 'trix', 'mono', I(14.5/400), 400),
 # fast and tungsten films
 'PTR800': ('Kodak Portra 800', 'portra800', 'neg', -1.74, 800),
 'PRO800': ('Fujicolor Pro 800Z', 'pro800z', 'neg', -.96, 800),     # see below
 'S1600':  ('Fujicolor Superia 1600', 'sup1600', 'neg', I(14.5/1600), 1600),
 'V500T':  ('Kodak Vision3 500T', '5219', 'neg', -1.5, 500),       # 0 on its scale of camera stops
 'E320T':  ('Kodak Ektachrome 320T', 't320', 'slide', I(10/320), 320),
 'T64':    ('Fujichrome T64', 't64', 'slide', -1.26, 64),            # see below
 'P3200':  ('Kodak T-Max P3200, T-MAX Developer', 'tmz', 'mono', I(14.5/3200), 3200)}
# Pro 800Z and T64: the log H scales of these two plots don't agree with the
# films' speeds (2.6 and 1.5 stops off).  Grey is placed where the speed point of
# the curve itself puts it: ISO 5800, 1.01 above the point 0.15 over the base;
# ISO 2240, midway between 0.2 and 2.0 over it.  The same calculation gives Kodak's
# own Log H Ref for the Portras, Ektar and Gold within 0.2 stops.
SHOWN = dict(PTR160='Portra 160', PTR400='Portra 400', EKTAR='Ektar 100', GOLD='Gold 200', XTRA='Superia 400',
    PRO400='Pro 400H', VELVIA='Velvia 50', PROVIA='Provia 100F', E100='Ektachrome E100', K64='Kodachrome 64',
    TRIX='Tri-X 400', PTR800='Portra 800', PRO800='Pro 800Z', S1600='Superia 1600', V500T='Vision3 500T',
    E320T='Ektachrome 320T', T64='Fujichrome T64', P3200='T-Max P3200')       # on the camera's screen
b = 10**((95-685)*.002/.6)           # as in build_tools/xpan_cineon_base_v7.py
lin = lambda c: np.clip((10**((c*1023-685)/300)-b)/(1-b), 0, None)
cineon = lambda l: np.clip((685+300*np.log10(np.clip(l, 0, None)*(1-b)+b))/1023, 0, 1)

def build():
    paper = Paper(); calibrate(paper, [Film(f, 'neg', h, IIE_NEG) for _, f, k, h, _ in (NAMES['PTR160'], NAMES['PTR400'])])
    L = {}
    still = Film('portra400', 'neg', NAMES['PTR400'][3], IIE_NEG).gamma
    for n, (title, f, kind, h, _) in NAMES.items():
        if kind == 'mono': x = Mono(f, h, paper); run = x.out
        else: x = Film(f, kind, h, IIE_NEG if kind == 'neg' else IIE_SLIDE, TUNGSTEN if f in T else D55)
        # Cine negative is softer, for a harder print film with other gradients
        if f == '5219': match(x, paper, still)
        if kind != 'mono': run = chain(x, paper)
        L[n] = x, (lambda run: lambda rgb: encode(run(rgb)))(run)
    return paper, L

def cube(look, N=17):
    g = np.linspace(0, 1, N); B, G, R = np.meshgrid(g, g, g, indexing='ij')
    return look(lin(np.stack([R.ravel(), G.ravel(), B.ravel()], -1)))

if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else '.'; os.makedirs(out, exist_ok=True)
    for n, (x, look) in build()[1].items():
        v = cube(look); t, f, _, _, iso = NAMES[n]
        # WB and ISO: XPan sets the camera to them (Use LUT WB, Use LUT ISO).
        open('%s/%s.cube' % (out, n), 'w').write('\n'.join(['TITLE "%s"' % t, '# NAME: %s' % SHOWN[n], '# XPan, Tone base = Cineon log; curves: %s' % C[f]['source'], '# WB: %d K' % (3200 if f in T else 5500), '# ISO: %d' % iso,
            'LUT_3D_SIZE 17', 'DOMAIN_MIN 0 0 0', 'DOMAIN_MAX 1 1 1']+['%.5f %.5f %.5f' % tuple(r) for r in v])+'\n')
        print(n, t)
