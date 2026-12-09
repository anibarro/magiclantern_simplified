/* Lossless raw compression */

#ifndef _lossless_h_
#define _lossless_h_

/* to be called before anything else; 1 = success */
int lossless_init();

/* returns output size if successful, negative on error */
int lossless_compress_raw(struct raw_info * raw_info, struct memSuite * output_memsuite);

/* compress a rectangle cropped from a source buffer */
/* similar to edmac_copy_rectangle */
int lossless_compress_raw_rectangle(
    struct memSuite * dst_suite, void * src,
    int src_width, int src_x, int src_y,
    int width, int height
);

/* DIGIC 4 (1100D): the encoder cannot read a buffer in LiveView; it
 * compresses the LiveView raw stream itself, every frame, the whole frame
 * (doc/1100D/LOSSLESS.md, T3-M19..M31).
 * lossless_live_stream(): 1 when compression works this way.
 * lossless_live_begin() starts a run; the caller calls
 * lossless_live_vsync() from its CBR_VSYNC callback, which hands each
 * finished frame to frame_cbr and gets the next frame's buffer from it;
 * lossless_live_end() stops.  A part of the frame (x, y, width, height)
 * is cropped by Canon's raw window, restored at the end;
 * lossless_live_window_ok() says whether Canon has replaced it since.
 * Contract in lossless.c. */
int lossless_live_stream();
int lossless_live_begin(int x, int y, int width, int height, void * dst, int dst_size,
    void * drain_src, void * (*frame_cbr)(void * done, int size, int err));
void lossless_live_vsync();
int lossless_live_end();
int lossless_live_window_ok();
void * lossless_live_shown_buffer();
/* show our own LiveView-sized image instead of Canon's (NULL: Canon's
 * again); display updates redirected so far */
int lossless_live_show(void * buf);
extern uint32_t lossless_live_show_count;
/* 1100D: RABBIT mode (precision in bits 8-11, lossless.c) and Huffman
 * tables (96 bytes, or NULL for Canon's) for the next lossless_live_begin */
extern int lossless_d4_mode;
extern const uint8_t * lossless_live_huffman;
/* 1100D, T3-M66: raw window lines for the next lossless_live_begin, 0:
 * the encoded height (lossless.c) */
extern int lossless_live_win_lines;
/* first JPCORE error code of the last run (lossless.c), 0 if none */
extern uint32_t lossless_live_err_code;


int lossless_decompress_raw(
    struct memSuite * src, void * dst,
    int width, int height,
    int output_bpp
);


#endif
