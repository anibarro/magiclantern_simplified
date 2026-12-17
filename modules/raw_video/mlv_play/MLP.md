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

## ROM findings (EOS M 2.0.2, ROM1 at 0xFF000000)

Canon's still develop (RAW in memory -> YUV) runs on the engine through
`./DevelopPath/FourIn3OutDevelopPath.c`. This is the same driver family as
`DecodeLosslessRawPath` and `TwoInTwoOutJpegPath`, which ML already drives
from `silent/lossless.c`.

| Address | Function (from its log strings) |
| --- | --- |
| FF42C3C0 | RegisterFourIn3OutDevelopPathCompleteCBR(id, cbr, arg) (ids 0, 1, 4) |
| FF42C468 | UnregisterFourIn3OutDevelopPathCompleteCBR |
| FF42D430 | GetPathResources (locks the engine resources) |
| FF42D58C | start |
| FF42D5C4 | stop |
| FF42C5D0 / FF42C5E0 | release / UnLockEngineResources |
| FF42CBA4 | programs the EDMACs: RD1..RD4 in, WR1..WR3 out, PPR tables, obinteg (C0F0E000), C0F1A000, Lucky (C0F20000/C0F21000) |
| 0x55458 | driver state (RAM) |

Callers: `Exe SmallMem1ToYuv` (FF16F0C0) and `Exec Mem1ToYuv` (FF16F4F0) in
the still develop sequence. Both first look up Canon's develop parameter
objects `JPEG_OBWB`, `LUCKY_ANGEL`, `CORRECT_DATA`, `VARIABLE_DATA` (and
`ENABLE_FLAG`, `LUCKY` for Mem1ToYuv), then call GetPathResources -> register
CBR -> start. `SmallMem1ToYuv` is the reduced-size develop (quick review
size), which is what a player needs: debayer + colour + downscale in one engine pass.

Other paths found, possibly useful for scaling YUV after a CPU or engine
step: `EekoResizeLittleYuvPath`, `EekoFilteringResizePath`,
`EekoResizeYuvPathCore`, `DecodeJpegToResizeYuvPath`. Ruled out:
`VramDevelopPath` (FF3FCFD8) is Live View's display path (VramDianaDev),
and `TwoInOneOutDevelopPath` (state 0x54F0C) is the two-input engine family
that livecomp's max job belongs to.

### Plan for the engine develop

- MLP2 (probe): a module that hooks the FourIn3Out calls (fingerprinted, as
  in livecomp). It logs and dumps the argument block, the engio command
  lists and the parameter objects while the camera develops one normal RAW
  photo. Nothing is driven yet, so it is low risk.
- MLP3: replay that recipe from mlv_play with the MLV frame as RD1 (geometry
  and black/white adjusted, reduced output size), output written into a YUV
  buffer and copied (EDMAC) to the LCD buffer. Fall back to the MLP1 renderer
  on any refusal.

### MLP2 probe (modules/mlp_probe, mlpprobe.mo)

Build: `make -C modules/mlp_probe CONFIG_QEMU=n`. EOS M 2.0.2 only: the camera and
the first 64 bytes of every hooked routine (FNV-1a) are checked before
anything is hooked.

While armed it hooks FF42D430 (GetPathResources), FF42D58C (start),
FF42CB5C (Write1 complete) and FF2C19AC (`_engio_write`). The hooks only
copy into a 1 MB buffer: the 0xE0-byte argument block, the reslock key
list, the engio lists at args +8..+32, the tables at +36..+48, the EDMAC
registers of every channel in use at start, the completion time, and every
engine register list written meanwhile, with its caller. After 3 s without
develop activity, or 60 s without any develop, the hooks are removed. The
probe then writes `ML/LOGS/MLP2.BIN` (raw records) and `ML/LOGS/MLP2.LOG`.

Camera test:
1. Copy `mlpprobe.mo` to `ML/modules`, enable it in the Modules tab, restart.
2. Photo mode (M), image quality RAW (then repeat with RAW+L JPEG).
3. Debug > MLP2 develop probe > SET (status: Armed). Take one photo within 60 s.
4. Wait for the beep / status "Saved". Send `ML/LOGS/MLP2.LOG` and `MLP2.BIN`.

## Provenance

MLP code and documentation were generated with Anthropic Claude (see
LLM_POLICY.md: not eligible for upstream as is).
