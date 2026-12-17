# MLP: faster mlv_play on the EOS M

Goal: play MLV files on the camera much faster by using Canon's image
hardware (and ML's own EDMAC/engine access) instead of the ARM CPU, EOS M
2.0.2 first.

## Where the time goes (before MLP)

Per frame, mlv_play's reader task and render task do:

| Stage | Before MLP | Runs on |
| --- | --- | --- |
| Read the VIDF block from the card | `FIO_ReadFile` (three small reads + seek + frame) | card DMA |
| LJ92 decompression (compressed clips) | Canon's lossless decoder (`silent.mo`, `lossless_decompress_raw`) | image engine |
| RAW -> YUV for the LCD | `raw_preview_fast_ex` in the core: per-pixel bitfield unpack, gamma tables rebuilt with `raw_to_ev` every frame | CPU |

The core preview only accepts 14-bit data, so uncompressed 10/12-bit clips
were not drawn at all unless `raw_twk.mo` was loaded.

HARDWARE-MERGE.md (livecomp) measured that Canon's engine runs free and
exact when Live View is not running. In playback Live View is off, so
engine jobs are usable here.

## MLP1 (this build)

1. **Timing.** Read, decode, wait-for-buffer and render times per frame,
   shown as a third info line and written to `ML/LOGS/MLP.LOG`: one line
   per complete pass of a clip, and one when you leave playback.
2. **Hardware unpack.** For LJ92 clips Canon's decoder is asked for 16-bit
   output (the flag `raw_twk` used on the 5D3). The engine then writes plain
   16-bit pixels, and the CPU no longer unpacks bit fields.
3. **New renderer** (`mlp_render.h`). It handles 10/12/14-bit packed and 16-bit data.
   Gamma curves are built once per black/white level and the
   column positions once per geometry. The source frame is read through the
   cache after one D-cache clean/invalidate, and the YUV lines are written
   back after rendering. Same picture as the core preview: RGGB cell per two
   display pixels, white balance 2/1/2, 10 EV with gamma 2, Rec.601.

The colour button in the playback menu (SET in playback) now cycles
`color`, `fast`, `color14`, `fast14`. The `14` variants use the old 14-bit
packed decoder output, so the hardware unpack can be compared on the same clip.

`raw_twk.mo`, if loaded, still takes over rendering as before.

### Log line

```
MLP1 <file> <w>x<h> <bpp>bpp[ LJ92] out<16|14|bpp> ren<1 MLP|2 raw_twk|0 core> q<0 color|1 fast> exact<0|1>
 | read <frames> fr <avg> ms avg <max> max <kB> kB/fr | dec <avg> ms avg <max> max
 | wait <avg> ms avg | shown <n> fr render <avg> ms avg <max> max | <fps> fps
```

- `read` high and `wait` near 0: the card is the bottleneck.
- `wait` high: the renderer is the bottleneck (the reader waits for a free
  buffer).
- `dec`: time in Canon's decoder.

## Camera test (MLP1)

Use playback mode `all` (not `exact`), so frames are not dropped on purpose.

1. Copy `mlv_play.mo` to `ML/modules/` (keep `silent.mo` for LJ92 clips).
2. Play to the end of each clip, in this order:
   a. an LJ92 (compressed) clip with `color` (hardware 16-bit unpack)
   b. the same clip with `color14` (old 14-bit output)
   c. the same clip with `fast`
   d. an uncompressed 14-bit clip, and, if you have them, uncompressed 10/12-bit clips
3. Send `ML/LOGS/MLP.LOG` and note whether each picture looked right
   (colours, brightness, no stripes or garbage). A photo of the LCD helps.

## Next steps (depend on MLP1 numbers)

- Render-bound: move debayer/scaling into Canon's engine. Candidates are
  the RAW develop path that produces the JPEG/YUV of a still from
  memory, or the YUV resizer used by playback zoom. Finding them needs the
  EOS M 2.0.2 ROM (ROM1.BIN) to locate and fingerprint the routines, as was
  done for livecomp.
- Read-bound: one read per VIDF block instead of header + seek + data
  reads. Another option is to let the decoder read straight from the block
  buffer. Card speed itself is fixed (sd_clock helps).
- Uncompressed clips: engine unpack (DSUNPACK -> PACK16, as `raw_twk` does on
  the 5D3), once the EOS M register set and free channels are confirmed.

## Provenance

MLP code and documentation were generated with Anthropic Claude (see
LLM_POLICY.md: not eligible for upstream as is).
