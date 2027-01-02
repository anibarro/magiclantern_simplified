# Film looks for XPan

Eighteen 17-point `.cube` files for the Canon EOS M with XPan, **Tone base =
Cineon log**. They are calculated from the curves in the manufacturers'
datasheets, not graded by eye. Not compared with real film yet.

| File | Film | White balance | ISO | Shown as | Source |
| --- | --- | --- | --- | --- | --- |
| `PTR160` | Kodak Portra 160 | 5500 K | 160 | print | Kodak Alaris E-4051 |
| `PTR400` | Kodak Portra 400 | 5500 K | 400 | print | Kodak Alaris E-4050 |
| `EKTAR` | Kodak Ektar 100 | 5500 K | 100 | print | Kodak Alaris E-4046 |
| `GOLD` | Kodak Gold 200 | 5500 K | 200 | print | Kodak Alaris E-7022 |
| `XTRA` | Fujicolor Superia X-TRA 400 | 5500 K | 400 | print | Fujifilm AF3-0217E |
| `PRO400` | Fujicolor Pro 400H | 5500 K | 400 | print | Fujifilm AF3-176E |
| `VELVIA` | Fujichrome Velvia (RVP) | 5500 K | 50 | slide | Fujifilm Professional Data Guide |
| `PROVIA` | Fujichrome Provia 100F | 5500 K | 100 | slide | Fujifilm Professional Data Guide |
| `E100` | Kodak Ektachrome E100 | 5500 K | 100 | slide | Kodak Alaris E-4000 |
| `K64` | Kodachrome 64 | 5500 K | 64 | slide | Kodak E-88 |
| `TRIX` | Kodak Tri-X 400, D-76 | 5500 K | 400 | print | Kodak Alaris F-4017 |
| `PTR800` | Kodak Portra 800 | 5500 K | 800 | print | Kodak Alaris E-4040 |
| `PRO800` | Fujicolor Pro 800Z | 5500 K | 800 | print | Fujifilm AF3-177E |
| `S1600` | Fujicolor Superia 1600 | 5500 K | 1600 | print | Fujifilm AF3-145E |
| `P3200` | Kodak T-Max P3200 | 5500 K | 3200 | print | Kodak Alaris F-4001 |
| `V500T` | Kodak Vision3 500T (5219) | 3200 K | 500 | print | Kodak H-1-5219t |
| `E320T` | Kodak Ektachrome 320T | 3200 K | 320 | slide | Kodak E-145 |
| `T64` | Fujichrome T64 | 3200 K | 64 | slide | Fujifilm AF3-178E |

An `XPAN=y` build puts them into its zip, in `ML/XPAN/LUTS/`. XPan shows their
names, such as *Portra 400*, from the line `# NAME: Portra 400` in each.

Turn **Use LUT WB** ON (*XPan > Custom LUT*): each file has a line with the
light the film is made for, `# WB: 5500 K` (daylight) or `# WB: 3200 K` (lamps),
and XPan sets the camera to it. Other light then looks as on the film:
a daylight film turns a lamp-lit street orange, a tungsten film turns daylight
blue. With your own white balance, the camera corrects the light before the
film sees it. **Use LUT ISO** sets the film's speed the same way (`# ISO: 800`).
It changes the camera's setting only, not the look.

![Colour chart](chart.png)

## Method

1. **Camera.** XPan's tone base already turns Canon's JPEG into scene light
   with the EOS M's own matrix (Adobe ForwardMatrix2) and a calibration on the
   camera. The looks start from there, so the camera is accounted for once.
2. **Exposure of the layers.** The published spectral sensitivities, daylight
   (D55; 3200 K for the tungsten films) and about 150 measured real surfaces (the CIE 2017 colour samples and
   two charts) give a 3x3 matrix from scene RGB to the three layers.
3. **Development.** The characteristic curves, read as status M or A
   densities, give the amount of each dye. An 18% grey is exposed at Kodak's
   *Log H Ref* (negatives) or at the ISO speed point (slides). The exposure
   scales of Fujifilm's plots for Pro 800Z and T64 are 2.6 and 1.5 stops off
   their speeds; there the ISO speed point of the curve itself is used. For
   Kodak's films it agrees with the Log H Ref within 0.2 stops.
4. **Inter-image effect.** A developing layer holds back its neighbours.
   Datasheets do not give it. One strength for negatives and one for slides,
   set so that the films made for natural colour (Portra 160/400, Provia) keep
   the mean saturation of 113 real surfaces. All other films use the same.
5. **Negatives** are printed on Kodak Portra Endura (curves E-4021, dyes and
   sensitivities E-4070) with a 3200 K enlarger, filtered so that an 18% grey
   prints as 18% grey. The paper's gradients are adjusted once (-7%, +7%, 0%)
   so that the Portra films it was made for print neutral greys. Vision3 500T
   is a cinema negative for a harder print film. It is printed on the same
   paper, with the contrast of Portra 400 and neutral greys.
6. **Slides** lie on a D50 light table. Their grey scale is balanced as a
   scanner does (they are made for a tungsten projector and look blue in D50),
   and the contrast is reduced from a dark room's to a screen's.
7. **Output** is sRGB; only colours beyond its gamut are pulled in.

## Checks

* The base densities calculated from the published spectra agree with the
  separate characteristic curves within 0.01 to 0.07 (Kodak films, Pro 400H);
  Superia is 0.11 to 0.14 off.
* The neutral patch Kodak publishes for E100 and Kodachrome is neutral within
  3% in this calculation, in D50 and 3200 K light.
* The whole way through the camera (tone base, file, Canon's 10x10x10 table)
  differs from the exact model by 1.4 to 1.8 of 255 levels on average, as for
  a Resolve LUT (1.3 to 1.5). Simulated, not measured on the camera.

## Limits

* Colour and contrast only. Grain and halation are XPan's own settings.
* The saturation of each film against the others follows from its curves and
  dyes alone. A film with a stronger inter-image effect than average, as
  Velvia probably has, is more saturated in reality.
* C-41 dyes are published only as a sum. Their shapes are Kodak's for Vision3
  500T, moved and stretched to fit each film's sum (rms error 0.007 to 0.016).
* Tri-X and P3200 are printed on the same paper curve, stretched to the range
  of grade 2 black and white paper. P3200 is developed for EI 3200 (T-MAX
  Developer, 12 minutes at 20 C; its plot is a picture, read pixel by pixel).
* CineStill 800T is Vision3 500T without its anti-halation layer. No curves of
  it are published; `V500T` with XPan's halation comes closest.
* A lab's own colour correction, scanner or paper gives other results from the
  same roll.

## Rebuilding

```
pip install numpy scipy colour-science pymupdf
python3 digitize.py PDF_FOLDER film_curves.json    # only to read the PDFs again
python3 make_film_luts.py OUTPUT_FOLDER
```

`digitize.py` expects the datasheets as `portra160.pdf` and so on (names in
its `SRC` table). They come from kodakprofessional.com, business.kodakmoments.com,
asset.fujifilm.com, kodak.com and, for E-88, E-145, E-4021, F-4001, Pro 800Z,
Superia 1600, T64 and some 2016 editions, 125px.com.

Kodak, Portra, Ektar, Ektachrome, Kodachrome, Tri-X, T-Max, Vision3, Fujicolor, Superia,
Fujichrome, Velvia and Provia are trademarks of their owners, who have nothing
to do with these files.
