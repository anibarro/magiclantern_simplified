"""Spectral model of colour film, slide or negative + RA-4 paper, from the
curves in film_curves.json (measured from the manufacturers' datasheets)."""
import json, os, sys, warnings
import numpy as np
from scipy.optimize import least_squares
warnings.filterwarnings('ignore')
import colour
HERE = os.path.dirname(os.path.abspath(__file__))
W = np.arange(380, 781, 5.); SHAPE = colour.SpectralShape(380, 780, 5)
C = json.load(open(os.path.join(HERE, 'film_curves.json')))
CMF = colour.MSDS_CMFS['CIE 1931 2 Degree Standard Observer'].copy().align(SHAPE).values
ill = lambda n: colour.SDS_ILLUMINANTS[n].copy().align(SHAPE).values
D50, D55 = ill('D50'), ill('D55')
BB = lambda T: 1/(W**5*(np.exp(1.4388e7/(W*T))-1))*1e18
HEAT = np.interp(W, [380, 500, 600, 650, 700, 750, 780], [.85, .89, .83, .70, .53, .36, .28])   # heat absorbing glass, KG1 type
TUNGSTEN = BB(3200)/BB(3200).max()
LAMP = TUNGSTEN*HEAT
CAT = lambda a, b: colour.adaptation.matrix_chromatic_adaptation_VonKries(a, b, transform='Bradford')
M709 = colour.RGB_COLOURSPACES['sRGB'].matrix_XYZ_to_RGB; WD65 = np.linalg.inv(M709) @ np.ones(3)

def tab(w0, s): return np.array([[w0+10*i, v] for i, v in enumerate(s)])
# ISO 5-3 status M (negatives) and A (slides, prints), log10 of the spectral product, 5 = peak
STM = dict(r=tab(620, [2.109,4.479,5.,4.899,4.578,4.252,3.875,3.491,3.099,2.687,2.269,1.859,1.449]),
 g=tab(470, [1.152,2.207,3.156,3.804,4.272,4.626,4.872,5.,4.995,4.818,4.458,3.915,3.172,2.239,1.070]),
 b=tab(410, [2.103,4.111,4.632,4.871,5.,4.955,4.743,4.343,3.743,2.990,1.852]))
STA = dict(r=tab(590, [2.568,4.638,5.,4.871,4.604,4.286,3.900,3.551,3.165,2.776,2.383,1.970,1.551,1.141]),
 g=tab(500, [1.650,3.822,4.782,5.,4.906,4.644,4.221,3.609,2.766,1.579]),
 b=tab(420, [3.602,4.819,5.,4.912,4.620,4.040,2.989,1.566,.165]))
def status(S):
    R = np.array([np.where((W >= S[k][0,0]) & (W <= S[k][-1,0]), 10**(np.interp(W, S[k][:,0], S[k][:,1])-5), 0) for k in 'rgb'])
    return R/R.sum(1)[:, None]
STM, STA = status(STM), status(STA)

def spec(f, kind, n, tail=None):
    """curve on W; log curves fall 0.05 per nm outside the published range"""
    x, y = C[f][kind][n]; v = np.interp(W, x, y)
    if tail: v = v-tail*np.maximum(0, np.maximum(x[0]-W, W-x[-1]))
    return v
def sens(f): return np.array([10**spec(f, 'S', n, .05) for n in 'rgb'])
def dyes(f): return np.array([spec(f, 'D', n) for n in 'cmy'])
def hcurve(f, n, x):
    """characteristic curve, continued at its ends with the end slope dying out"""
    X, Y = map(np.asarray, C[f]['H'][n]); y = np.interp(x, X, Y)
    for e, d in ((0, -1), (-1, 1)):
        m = (X-X[e])*d > -.15; s = np.polyfit(X[m], Y[m], 1)[0]; t = np.maximum(0, (x-X[e])*d)
        y = y+d*s*.5*(1-np.exp(-t/.5))
    return y

def reflectances():
    from colour.quality.cfi2017 import load_TCS_CIE2017
    L = [np.asarray(load_TCS_CIE2017(SHAPE).values).T]
    for n in ('BabelColor Average', 'ISO 17321-1'):
        L.append(np.array([s.copy().align(SHAPE).values for s in colour.SDS_COLOURCHECKERS[n].values()]))
    return np.clip(np.concatenate(L), 1e-4, 1)
REFL = reflectances()
XYZ = lambda p: p @ CMF                                  # power, (n, W)
def scene_rgb(refl, light=D55):
    """what XPan's Cineon base holds for a surface: white balanced, linear Rec.709"""
    w = XYZ(light[None])[0]; return XYZ(refl*light)/w[1] @ (M709 @ CAT(w/w[1], WD65)).T

def solve(dye, dmin, S, target, it=40):
    """dye amounts whose densities through the responses S are target (n,3)"""
    a = np.maximum(target-target.min(0), 0)
    for _ in range(it):
        T = 10**-(dmin+a@dye)[:, None, :]*S; I = T.sum(2); f = -np.log10(I)-target
        J = np.einsum('nkw,dw->nkd', T, dye)/I[:, :, None]
        a = a-np.linalg.solve(J, f[:, :, None])[:, :, 0]
        if np.abs(f).max() < 1e-7: break
    return a

def floor(x, rgb):
    """no zero or negative exposure for colours outside the fitted ones, smoothly"""
    return .5*(x+np.sqrt(x*x+(.02*rgb.max(1, keepdims=True))**2))+1e-6
GRID = np.linspace(-6, 4, 801)                           # log10 H
COUPLE = .75*np.array([[0, 1, 0], [1, 0, 1], [0, 1, 0]])   # red, green, blue layer
class Film:
    """kind: 'slide' | 'neg'; href: log H of an 18% grey at the film's speed;
    light: the one it is balanced for, and the camera's white balance"""
    def __init__(s, f, kind, href, iie, light=D55):
        s.f, s.kind, s.href, s.iie = f, kind, href, iie
        # 1. scene RGB -> exposure of the layers (1 = white): 3x3, white kept, least
        #    error in stops over real surfaces
        E = REFL*light @ sens(f).T; E /= light @ sens(f).T; R = scene_rgb(REFL, light)
        def mat(p): m = np.zeros((3, 3)); m[:, :2] = p.reshape(3, 2); m[:, 2] = 1-m[:, 0]-m[:, 1]; return m
        fit = least_squares(lambda p: np.log2(np.maximum(R@mat(p).T, .002)/np.maximum(E, .002)).ravel(), [1, 0, 0, 1, 0, 0], loss='soft_l1', f_scale=.3)
        s.A = mat(fit.x); s.fit = np.sqrt(np.mean(np.log2(np.maximum(R@s.A.T, .002)/np.maximum(E, .002))**2, 0))
        # 2. characteristic curves -> amount of each dye
        D = np.stack([hcurve(f, n, GRID) for n in 'rgb'], 1)
        if kind == 'slide':
            s.dye = dyes(f); lo = D.min(0); s.dmin = np.interp(W, [445, 530, 620], lo[::-1]); st = STA
        else:
            s.dmin = spec(f, 'D', 'min'); net = spec(f, 'D', 'mid')-s.dmin
            base = [C['5219']['D'][n] for n in 'cmy']; m = (W >= 410) & (W <= min(715, C[f]['D']['mid'][0][-1]))
            mk = lambda p: np.array([np.interp((W-c[0][int(np.argmax(c[1]))])/p[3+i]+c[0][int(np.argmax(c[1]))]-p[6+i], *c) for i, c in enumerate(base)])
            r = least_squares(lambda p: np.r_[(p[:3]@mk(p)-net)[m], .02*(p[3:6]-1)*10, .002*p[6:]], [.9]*3+[1]*3+[0]*3)
            s.dye = mk(r.x); s.dyefit = np.sqrt(np.mean((r.x[:3]@s.dye-net)[m]**2)); s.shift = r.x[3:]; st = STM
            b = -np.log10(10**-s.dmin @ st.T); D = D-D.min(0)+b
        s.amt = solve(s.dye, s.dmin, st, D); s.stretch = 1.
        g = (GRID > href-.6) & (GRID < href+.6); s.gamma = np.mean([np.polyfit(GRID[g], D[g, i], 1)[0] for i in range(3)])
        d = s.amt.max(0)-s.amt if kind == 'slide' else s.amt-s.amt.min(0)
        d = np.maximum.accumulate(d, 0); m = (GRID > href-.6) & (GRID < href+.6)
        s.dev = d/np.array([np.polyfit(GRID[m], d[m, i], 1)[0] for i in range(3)])     # in units of log H
    def dens(s, rgb):
        """scene linear RGB (n,3) -> spectral density of the film"""
        E = np.log10(floor(rgb@s.A.T, rgb)/.18)
        # Inter-image effect: a developing layer holds back the others, in proportion
        # to its developed density.  Zero for greys, so they keep their curve.  The
        # layers lie blue, green, red: only neighbours act on each other.
        u = lambda j, e: np.interp(e+s.href, GRID, s.dev[:, j])
        E = E+s.iie*np.stack([sum(COUPLE[i, j]*(u(j, E[:, i])-u(j, E[:, j])) for j in range(3) if j != i) for i in range(3)], 1)
        return s.dmin+np.stack([np.interp(E[:, i]+s.href, GRID, s.amt[:, i]) for i in range(3)], 1)@s.dye

class Paper:
    def __init__(s, f='endura', curves='portraendura'):
        D = np.stack([hcurve(curves, n, GRID) for n in 'rgb'], 1); s.dye = dyes(f); s.S = sens(f)
        s.grad = np.ones(3); s.dmin = np.full(len(W), D.min()); D = np.maximum(D, D.min()); s.amt = solve(s.dye, s.dmin, STA, D-D.min(0)+D.min())
    def xyz(s, logH):
        r = 10**-(s.dmin+np.stack([np.interp(logH[:, i], GRID, s.amt[:, i]) for i in range(3)], 1)@s.dye)
        return XYZ(r*D50)/XYZ((10**-s.dmin*D50)[None])[0, 1]
    def expose(s, dens): return np.log10(np.maximum(LAMP*10**-dens@s.S.T, 1e-30))
WP = XYZ(D50[None])[0]; WP = WP/WP[1]; TO709 = M709@CAT(WP, WD65)

Y709 = np.array([.2126, .7152, .0722]); G18 = np.full((1, 3), .18)
SURROUND = 1.25/1.5      # slide in a dark room (gamma 1.5) -> screen in a dim one (1.25), Hunt / Bartleson-Breneman

RAMP = np.arange(-3.5, 3.6, .5); GREYS = .18*2.**np.repeat(RAMP[:, None], 3, 1); MID = 7

def chain(film, paper):
    """returns scene linear RGB -> display linear sRGB, 18% grey staying 18% grey"""
    if film.kind == 'slide':
        def out(rgb):
            o = XYZ(10**-film.dens(rgb)*D50)/XYZ((10**-film.dmin*D50)[None])[0]@TO709.T
            L = np.maximum(o@Y709, 1e-6)[:, None]; return o*L**(SURROUND-1)
        # Slides are made for a tungsten projector in a dark room and look blue in
        # D50.  Balance the grey scale as a scanner does: amount of each dye times
        # k + o*exp(-amount/0.6) + q*exp(-amount/0.15).  What this smooth curve cannot remove stays.
        amt, h0, y0 = film.amt.copy(), film.href, out(GREYS)@Y709
        def f(p):
            a = np.maximum(amt, 0); film.amt = amt*(p[:3]+p[3:6]*np.exp(-a/.6)+p[7:]*np.exp(-a/.15)); film.href = h0+p[6]
            o = np.maximum(out(GREYS), 1e-5); y = o@Y709
            return np.r_[np.log(o/y[:, None]).ravel(), .3*np.log(y/y0), 20*np.log(o[MID]/.18), .1*p[3:6], .1*p[7:], 3*(np.mean(p[:3]+p[3:6]*np.exp(-1/.6))-1)]
        p = least_squares(f, [1, 1, 1]+[0]*7).x; f(p)
        film.balance = np.round(np.delete(p, 6), 2).tolist(), round(p[6]/np.log10(2), 2)
        return out
    lg = paper.expose(film.dens(G18))[0]; film.balance = None
    c = least_squares(lambda c: paper.xyz((lg+c)[None])[0]@TO709.T-.18, -1.2-lg).x
    return lambda rgb: paper.xyz(lg+c+film.stretch*paper.grad*(paper.expose(film.dens(rgb))-lg))@TO709.T

def calibrate(paper, films):
    """Gradient of each paper layer so that the films it was made for print a
    neutral grey scale on average; the same correction then serves all films."""
    def f(p):
        paper.grad = np.r_[p, 3-p.sum()]; o = np.mean([np.log(np.maximum(chain(x, paper)(GREYS), 1e-5)) for x in films], 0)
        return (o-o.mean(1, keepdims=True)).ravel()
    p = least_squares(f, [1, 1]).x; f(p); return paper.grad

def match(film, paper, gamma):
    """For a negative made for another print material: its contrast on this paper as
    that of a film with 'gamma', its layers matched so that greys print neutral"""
    def f(p):
        film.stretch = np.r_[p, 3-p.sum()]*gamma/film.gamma; o = np.log(np.maximum(chain(film, paper)(GREYS), 1e-5))
        return (o-o.mean(1, keepdims=True)).ravel()
    f(least_squares(f, [1, 1]).x)

class Mono:
    """black and white negative; printed on paper of normal contrast: the Endura
    curve stretched to the log exposure range of grade 2 paper (1.05)"""
    def __init__(s, f, href, paper):
        e = REFL*D55 @ 10**spec(f, 'S', 'v', .05); e /= D55 @ 10**spec(f, 'S', 'v', .05); R = scene_rgb(REFL)
        mat = lambda p: np.r_[p, 1-p.sum()]
        s.A = mat(least_squares(lambda p: np.log2(np.maximum(R@mat(p), .002)/np.maximum(e, .002)), [.3, .4], loss='soft_l1', f_scale=.3).x)
        s.fit = np.sqrt(np.mean(np.log2(np.maximum(R@s.A, .002)/np.maximum(e, .002))**2))
        d = hcurve(f, 'v', GRID); p = paper.xyz(np.repeat(GRID[:, None], 3, 1))[:, 1]; dp = -np.log10(p)
        at = lambda D: np.interp(D, np.maximum.accumulate(dp)+GRID*1e-9, GRID)
        x0, x1 = C['portraendura']['H']['g'][0][0], C['portraendura']['H']['g'][0][-1]; m = (GRID > x0) & (GRID < x1)
        k = 1.05/(at(.9*dp[m].max())-at(dp[m].min()+.04)); s.balance = 'paper stretched x%.2f' % k
        t = lambda E: np.interp(E+href, GRID, d)
        s.out = lambda rgb: np.repeat(np.interp(at(-np.log10(.18))-(t(np.log10(floor((rgb@s.A)[:, None], rgb)[:, 0]/.18))-t(0.))/k, GRID, p)[:, None], 3, 1)

def encode(o):
    """display linear -> sRGB, colours outside the gamut pulled in softly"""
    m = np.maximum(o.max(1, keepdims=True), 1e-6); d = (m-o)/m; t, lim = .93, 1.40   # distance from grey, 1 = gamut limit
    s = (lim-t)/(((1-t)/(lim-t))**-1.2-1)**(1/1.2); c = np.where(d > t, t+(d-t)/(1+(np.maximum(d-t, 0)/s)**1.2)**(1/1.2), d)
    o = m*(1-np.minimum(c, 1)); y = np.minimum(o@Y709, 1)[:, None]; m = o.max(1, keepdims=True)
    o = np.where(m > 1, y+(o-y)*(1-y)/np.maximum(m-y, 1e-6), o); o = np.clip(o, 0, 1)
    return np.where(o <= .0031308, 12.92*o, 1.055*o**(1/2.4)-.055)
