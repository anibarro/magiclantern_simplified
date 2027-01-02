#!/usr/bin/env python3
"""Measure the published curves in the manufacturers' film datasheets (vector
PDFs) and write them, in physical units, to film_curves.json.

Needs pymupdf and numpy.  Usage: digitize.py PDF_FOLDER film_curves.json
Axes are given as two points each, read from the plots' own frames and grid
lines (PDF points).  The sources (file, publication) are in SRC."""
import json, sys
import numpy as np, pymupdf

SRC = {
 'portra160': 'Kodak Alaris E-4051 (1-25)', 'portra400': 'Kodak Alaris E-4050 (1-25)',
 'ektar100': 'Kodak Alaris E-4046 (1-25)', 'gold200': 'Kodak Alaris E-7022 (2-16)',
 'e100': 'Kodak Alaris E-4000 (8-18)', 'k64': 'Kodak E-88 (6-09)',
 'trix': 'Kodak Alaris F-4017 (2016)', '5219': 'Kodak H-1-5219t (7-15)',
 'endura': 'Kodak Alaris E-4070', 'e4021': 'Kodak E-4021 (10-03)', 'xtra400': 'Fujifilm AF3-0217E',
 'pro400h': 'Fujifilm AF3-176E', 'portra800': 'Kodak Alaris E-4040 (2016)',
 'pro800z': 'Fujifilm AF3-177E', 'sup1600': 'Fujifilm AF3-145E', 't64': 'Fujifilm AF3-178E',
 't320': 'Kodak E-145 (5-07)', 'tmz': 'Kodak Alaris F-4001 (2019)', 'fujiguide': 'Fujifilm Professional Data Guide (2005)'}

def polys(pdf, p):
    out = []
    for d in pdf[p].get_drawings():
        cur = []
        def flush():
            if len(cur) > 1: out.append(np.array(cur))
        for it in d['items']:
            if it[0] == 'l': P = [(q.x, q.y) for q in it[1:3]]
            elif it[0] == 'c':
                t = np.linspace(0, 1, 9)[:, None]; a = [np.array([q.x, q.y]) for q in it[1:5]]
                P = [tuple(x) for x in (1-t)**3*a[0]+3*t*(1-t)**2*a[1]+3*t*t*(1-t)*a[2]+t**3*a[3]]
            elif it[0] == 're':
                r = it[1]; flush(); cur = []; P = [(q.x, q.y) for q in (r.tl, r.tr, r.br, r.bl, r.tl)]
            else: continue
            if cur and abs(cur[-1][0]-P[0][0])+abs(cur[-1][1]-P[0][1]) < 0.05: cur += P[1:]
            else: flush(); cur = list(P)
        flush()
    return out

# x axis: (pos, value, pos, value), y axis the same, curves: name -> path ids
R = lambda a, b: list(range(a, b+1))
PLOTS = [
 ('portra160','H',3,(81.4,-4,266.0,1),(102.1,4,286.6,0),dict(b=[40],g=[41],r=[42])),
 ('portra160','S',3,(93.8,300,254.2,700),(348.0,3,499.6,-1),dict(b=[58],g=[59],r=[60])),
 ('portra160','D',3,(355.1,400,539.5,700),(101.2,2.5,285.5,0),dict(mid=[74],min=[75])),
 ('portra400','H',3,(81.2,-4,265.6,1),(102.9,4,287.4,0),dict(b=[43],g=[44],r=[45])),
 ('portra400','S',3,(96.2,300,256.7,700),(343.1,4,494.6,0),dict(b=[61],g=[63],r=[62])),
 ('portra400','D',3,(357.1,400,541.7,700),(103.7,2.5,288.1,0),dict(mid=[77],min=[78])),
 ('ektar100','H',3,(81.2,-3,265.7,2),(107.9,4,292.4,0),dict(b=[40],g=[41],r=[42])),
 ('ektar100','S',3,(94.3,300,254.6,700),(356.6,3,508.0,0),dict(b=[57],g=[58],r=[59])),
 ('ektar100','D',3,(357.5,400,541.8,700),(106.0,2.5,290.4,0),dict(mid=[76],min=[77])),
 ('gold200','H',3,(81.7,-3,266.2,1),(101.3,4,285.8,0),dict(b=[44],g=[45],r=[46])),
 ('gold200','S',3,(94.9,300,255.4,700),(347.3,4,498.8,0),dict(b=R(72,85),g=R(86,107),r=R(116,136))),
 ('gold200','D',3,(357.1,400,541.4,700),(102.9,2.5,287.2,0),dict(mid=[138],min=[139])),
 ('e100','H',2,(368.7,-3,553.9,1),(358.6,4,543.0,0),dict(a=[64],c=[65],d=[66])),
 ('e100','S',3,(94.4,300,254.8,700),(107.0,2,258.5,-2),dict(b=[49],g=[48],r=[50])),
 ('e100','D',3,(70.6,400,271.15,700),(349.65,1.4,500.3,0),dict(y=[82],m=[85],c=[86],mid=[87])),
 ('k64','H',3,(71.3,-3,255.8,1),(136.5,4,321.0,0),dict(a=[2],c=[3],d=[4])),
 ('k64','S',3,(94.7,300,255.5,700),(399.0,2,550.5,-2),dict(b=[16],g=[17],r=[18])),
 ('k64','D',3,(352.0,400,536.3,700),(447.6,1,574.6,0),dict(a=[95],m=[96],y=[97],e=[98])),
 ('5219','H',3,(353.6,-4,538.2,1),(122.3,3,306.8,0),dict(b=[97],g=[96],r=[98])),
 ('5219','S',3,(352.7,250,553.1,750),(518.3,4,669.8,0),dict(b=[113],g=[114],r=[115])),
 ('5219','D',4,(81.6,400,265.9,800),(173.9,1.6,321.5,0),dict(a=[31],c=[32],d=[33],mid=[34],min=[35])),
 ('trix','S',6,(107.0,300,267.7,700),(291.7,4,443.0,0),dict(v=[73])),
 ('trix','H',7,(81.4,-4,265.8,1),(66.5,4,251.0,0),dict(v=[22])),      # D-76, 8 min, 20 C
 ('endura','H',3,(364.7,-3,549.2,0),(72.6,3,257.2,0),dict(a=[8],c=[9],d=[10])),
 ('endura','S',3,(370.6,300,531.0,700),(315.7,2,467.3,-2),dict(b=[17],g=[18],r=[19])),
 ('endura','D',4,(88.8,400,273.3,700),(87.5,2,234.9,0),dict(a=[15],c=[16],d=[17])),
 ('portraendura','H',('e4021',8),(362.6,-3,547.1,0),(172.4,3,356.9,0),dict(g=[77],b=[78],r=[79])),
 ('xtra400','H',5,(85.1,-4,258.9,0),(104.5,4,277.5,0),dict(r=[62],b=[63],g=[64])),
 ('xtra400','S',5,(350.4,400,521.9,700),(161.9,1,219.1,0),dict(b=[78],g=[79],r=[80])),
 ('xtra400','D',5,(344.9,400,527.3,700),(418.3,2,536.8,0),dict(mid=[112],min=[113])),
 ('pro400h','H',7,(78.6,-4,285.5,1),(105.0,3.5,249.6,0),dict(b=[93],g=[94],r=[95])),
 ('pro400h','S',7,(346.9,400,504.5,700),(155.8,1,207.0,0),dict(b=[522],g=[523],r=[524])),
 ('pro400h','D',7,(334.8,400,522.7,700),(386.0,2,538.7,0),dict(mid=[912],min=[913])),
 ('portra800','H',3,(81.1,-4,265.6,1),(74.5,4,258.9,0),dict(b=[11],g=[12],r=[13])),
 ('portra800','S',3,(350.2,250,550.9,750),(313.7,4,465.4,0),dict(b=[55],g=[56],r=[57])),
 ('portra800','D',4,(81.1,400,265.4,700),(101.8,2.5,286.1,0),dict(mid=[45],min=[44])),
 ('pro800z','H',7,(79.2,-4,286.1,1),(106.2,3.5,250.7,0),dict(b=[93],g=[94],r=[95])),
 ('pro800z','S',7,(351.0,400,508.6,700),(155.5,1,206.6,0),dict(b=[517],g=[518],r=[519])),
 ('pro800z','D',7,(335.4,400,523.5,700),(389.1,2,541.8,0),dict(mid=[911],min=[912])),
 ('sup1600','H',5,(84.6,-4,258.5,0),(118.4,4,291.4,0),dict(b=[39],g=[41],r=[40])),
 ('sup1600','S',5,(351.4,400,522.8,700),(174.5,1,231.7,0),dict(b=[57],g=[58],r=[59])),
 ('sup1600','D',5,(345.5,400,527.7,700),(439.4,2,557.9,0),dict(mid=[89],min=[90])),
 ('t64','H',6,(108.3,-3,241.3,0),(107.9,4,283.7,0),dict(r=[27],b=[28],g=[29])),
 ('t64','S',6,(343.4,400,523.0,700),(137.5,1,257.2,-1),dict(b=[38],g=[39],r=[40])),
 ('t64','D',6,(348.9,400,525.4,700),(433.7,1,552.7,0),dict(a=[67],c=[68],d=[69])),
 ('t320','H',2,(362.6,-3,501.0,0),(124.9,4,309.4,0),dict(a=[5],c=[6],d=[7])),
 ('t320','S',3,(74.7,250,275.2,750),(80.0,2,231.5,-2),dict(b=[118],g=[117],r=[116])),
 ('t320','D',3,(74.8,400,259.1,700),(314.4,1.5,498.7,0),dict(a=[139],c=[140],d=[141],mid=[142])),
 ('tmz','S',6,(383.6,300,564.1,750),(353.5,2,467.1,-1),dict(v=[85])),       # 1.0 above D-min
 ('velvia','H',('fujiguide',23),(91.8,-2,176.1,1),(249.8,4,362.6,0),dict(b=[35],g=[36],r=[37])),
 ('velvia','S',('fujiguide',23),(50.8,400,136.6,700),(88.1,2,171.7,-1),dict(b=[10],g=[11],r=[12])),
 ('velvia','D',('fujiguide',23),(181.7,400,267.9,700),(88.3,1.5,172.9,0),dict(y=[23],m=[25],c=[24])),
 ('provia','H',('fujiguide',24),(354.1,-3,466.9,1),(248.7,4,361.5,0),dict(b=[104],g=[105],r=[106])),
 ('provia','S',('fujiguide',24),(343.6,400,429.1,700),(87.9,2,172.0,-1),dict(b=[78],g=[79],r=[80])),
 ('provia','D',('fujiguide',24),(474.6,400,559.9,700),(102.8,1,171.3,0),dict(a=[90],c=[91],d=[92])),
]

def tmz_curve(doc):
    """P3200's characteristic curves are a picture: T-MAX Developer, 20 C, mean of
    13 min (the top line) and 11 min (the next, dashed) = the 12 min for EI 3200"""
    pix = pymupdf.Pixmap(doc, doc[7].get_images()[0][0]); pix = pymupdf.Pixmap(pymupdf.csGRAY, pix)
    a = np.frombuffer(pix.samples, np.uint8).reshape(pix.height, pix.stride)[:, :pix.width] < 128
    X = lambda x: -4+(x-82.5)*5/473; Y = lambda y: 4-(y-22.5)*4/474                # frame, pixels
    top, dash = [], []
    for x in range(104, 468):
        y = np.flatnonzero(a[:490, x]); y = y[y > (300 if x < 256 else 130)]         # below the legend
        g = [Y(k.mean()) for k in np.split(y, np.flatnonzero(np.diff(y) > 1)+1) if len(k)]
        if g: top.append((X(x), g[0]))
        if len(g) > 1 and g[1] >= max([v for _, v in dash], default=0)-.005 and g[1] > .8*g[0]: dash.append((X(x), g[1]))
    x = np.linspace(-3.75, .03, 64); m = lambda c: np.interp(x, *zip(*c))
    v = .5*m(top)+.5*m(dash); return x, np.convolve(np.r_[v[0], v, v[-1]], [.25, .5, .25], 'valid')

def main(folder, out):
    res, docs = {}, {}
    for film, kind, page, ax, ay, curves in PLOTS:
        f, p = page if isinstance(page, tuple) else (film, page)
        if (f, p) not in docs: docs[f, p] = polys(pymupdf.open('%s/%s.pdf' % (folder, f)), p)
        P = docs[f, p]; r = res.setdefault(film, {'source': SRC[f]})
        X = lambda x: ax[1]+(x-ax[0])*(ax[3]-ax[1])/(ax[2]-ax[0])
        Y = lambda y: ay[1]+(y-ay[0])*(ay[3]-ay[1])/(ay[2]-ay[0])
        C = {}
        for n, ids in curves.items():
            q = np.concatenate([P[i] for i in ids]); x, y = X(q[:, 0]), Y(q[:, 1])
            o = np.argsort(x, kind='stable'); x, y = x[o], y[o]
            k = np.r_[True, np.diff(x) > 1e-6]; C[n] = (x[k], y[k])
        if film == 'provia' and kind == 'H':     # one line in the plot from here on
            X0, Y0 = C['r']
            for n in 'bg':
                x, y = C[n]; m = X0 > x[-1]; C[n] = (np.r_[x, X0[m]], np.r_[y, Y0[m]])
        # Unlabelled curves: tell the dyes by their peak, the densities by dmax
        if kind == 'D':
            for n in [n for n in C if n in 'acde']:
                if n == 'c' and 'a' not in curves: continue
                x, y = C.pop(n); pk = x[np.argmax(y)]; hi = y.max()
                name = 'y' if pk < 480 else 'm' if pk < 600 else 'c'
                C[name+'_'] = (x, y) if name+'_' not in C or hi < C[name+'_'][1].max() else C[name+'_']
            C = {n.rstrip('_'): v for n, v in C.items()}
        if kind == 'H' and 'a' in C:
            order = {'e100': 'rgb', 't320': 'rgb', 'k64': 'bgr', 'endura': 'bgr'}[film]      # dmax, low to high
            s = sorted(C.values(), key=lambda v: v[1].max()); C = dict(zip(order, s))
        r[kind] = {n: [np.round(x, 4).tolist(), np.round(y, 4).tolist()] for n, (x, y) in C.items()}
    x, v = tmz_curve(pymupdf.open(folder+'/tmz.pdf')); res['tmz']['H'] = {'v': [np.round(x, 4).tolist(), np.round(v, 4).tolist()]}
    json.dump(res, open(out, 'w'), separators=(',', ':'))
    for f, r in res.items():
        print('%-10s %s' % (f, r['source']))
        for k in 'HSD':
            if k in r: print('   ', k, '  '.join('%s %.4g..%.4g peak %.2f@%.4g' % (n, v[0][0], v[0][-1], max(v[1]), v[0][int(np.argmax(v[1]))]) for n, v in r[k].items()))
main(*sys.argv[1:3])
