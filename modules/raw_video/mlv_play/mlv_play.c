/**
 
 */

/*
 * Copyright (C) 2013 Magic Lantern Team
 * 
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 * 
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the
 * Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor,
 * Boston, MA  02110-1301, USA.
 */

#include <module.h>
#include <dryos.h>
#include <property.h>
#include <bmp.h>
#include <beep.h>
#include <menu.h>
#include <config.h>
#include <cropmarks.h>
#include <edmac.h>
#include <raw.h>
#include <zebra.h>
#include <util.h>
#include <timer.h>
#include <shoot.h>

#include <string.h>
#include <math.h>

#include "../../input/ime_base/ime_base.h"
#include "../../trace/trace.h"
#include "../mlv_rec/mlv.h"
#include "../../file_man/file_man.h"
#include "../../lv_rec/lv_rec.h"
#include "../../raw_twk/raw_twk.h"
#include "../../silent/lossless.h"
#include "console.h"
#include "mlp_render.h"
#include <fio-ml.h>
#include "mlp_engine.h"
#include "mlp_resize.h"
#include "mlp_dbuf.h"

/* uncomment for live debug messages */
//~ #define trace_write(trace, fmt, ...) { printf(fmt, ## __VA_ARGS__); printf("\n"); msleep(500); }

#define MAX_PATH                 100

/* declare the video.bmp we have added */
/* icon from: http://www.softicons.com/free-icons/system-icons/touch-of-gold-icons-by-skingcito/video-black-icon */
EXTLD(video_bmp);


/* only works if the raw_rec/mlv_rec module has its config variable non-static */
static int video_enabled_dummy = 0;
extern int WEAK_FUNC(video_enabled_dummy) raw_video_enabled;
extern int WEAK_FUNC(video_enabled_dummy) mlv_video_enabled;

static char *movie_filename_dummy = "";
extern char *WEAK_FUNC(movie_filename_dummy) raw_movie_filename;
extern char *WEAK_FUNC(movie_filename_dummy) mlv_movie_filename;

static int raw_exposure_adjust_dummy = 0;
extern int WEAK_FUNC(raw_exposure_adjust_dummy) raw_exposure_adjust;

static int res_x = 0;
static int res_y = 0;
static int frame_count = 0;
static int frame_size = 0;
static int bits_per_pixel = 0;
static unsigned int fps1000 = 0; /* used for RAW playback */

static volatile uint32_t mlv_play_render_abort = 0;
static volatile uint32_t mlv_play_rendering = 0;
static volatile uint32_t mlv_play_stopfile = 0;

static CONFIG_INT("play.quality", mlv_play_quality, 0); /* range: 0-1, RAW_PREVIEW_* in raw.h  */
static CONFIG_INT("play.exact_fps", mlv_play_exact_fps, 0);

/* MLP: let Canon's lossless decoder write unpacked 16-bit pixels (hardware unpack) */
static CONFIG_INT("play.hw16", mlv_play_hw16, 1);
/* MLP: per-stage timing on screen and in ML/LOGS/MLP.LOG */
static CONFIG_INT("play.stats", mlv_play_stats, 1);
/* MLP4: develop on Canon's image engine (EOS M 2.0.2), CPU renderer otherwise */
static CONFIG_INT("play.engine", mlv_play_engine, 1);
static CONFIG_INT("play.hw_resize", mlv_play_hw_resize, 1);
/* MLP7: double buffered LCD. MLP8d: off: the display takes our buffer too late for the
 * callback check, so the first session showed our empty buffer (black video) */
static CONFIG_INT("play.dbuf3", mlv_play_dbuf, 1);   /* MLP10: on by default (falls back by itself) */

/* MLP timing, all in microseconds; written by the reader and the render task */
struct mlp_stats
{
    uint32_t frames_read;
    uint32_t frames_shown;
    uint64_t read_us;           /* frame data read from the card (incl. seek) */
    uint64_t read_bytes;
    uint64_t decode_us;         /* Canon lossless decoder */
    uint64_t wait_us;           /* reader waiting for a free buffer (render bound) */
    uint64_t render_us;         /* RAW -> YUV */
    uint32_t read_max;
    uint32_t decode_max;
    uint32_t render_max;
    uint32_t last_read;
    uint32_t last_decode;
    uint32_t last_render;
    uint64_t start_us;
    uint64_t last_shown_us;
    int xres, yres, bpp, lj92, out_bpp, renderer;
    uint64_t eng_pack_us, eng_job_us, eng_blit_us;
    uint64_t hdr_us, post_us, osd_us, rq_us;   /* MLP4c: block headers, posting to render, OSD, render task waiting for a frame */
    uint64_t blk_t0;
    uint32_t eng_n, eng_job_max;
};
static struct mlp_stats mlp_stats;

#define MLP_RENDERER_MLP 1
#define MLP_RENDERER_TWK 2
#define MLP_RENDERER_ENGINE 4

static void mlp_stats_reset()
{
    memset(&mlp_stats, 0, sizeof(mlp_stats));
    mlp_stats.start_us = get_us_clock();
    mlpr.n = mlpr.errors = mlpr.busy = 0;
    mlpr.us = 0; mlpr.us_max = 0;
    mlpd.flips = mlpd.waits = mlpd.timeouts = mlpd.rejects = 0; mlpd.wait_us_max = 0;
    /* MLP5b: after a failure, try the engine and the resizer again on the next clip / pass */
    if (mlpe.ok < 0) { mlpe.ok = 0; mlpe_timeouts = 0; }
    if (mlpr.ok < 0) mlpr.ok = 0;
}

static uint32_t mlp_us_since(uint64_t t0)
{
    return (uint32_t)(get_us_clock() - t0);
}

static uint32_t mlp_avg_ms10(uint64_t total_us, uint32_t n)
{
    /* average in 0.1 ms */
    return n ? (uint32_t)(total_us / n / 100) : 0;
}

/* displayed frames per second x10, since the start of the file */
static uint32_t mlp_fps10()
{
    uint64_t dt = mlp_stats.last_shown_us - mlp_stats.start_us;
    if (mlp_stats.frames_shown < 2 || dt == 0)
    {
        return 0;
    }
    return (uint32_t)((uint64_t) mlp_stats.frames_shown * 10000000ULL / dt);
}

static void mlp_stats_line(char *buf, int len)
{
    uint32_t n_read = mlp_stats.frames_read;
    uint32_t fps10 = mlp_fps10();
    uint32_t mbps10 = mlp_stats.read_us ? (uint32_t)(mlp_stats.read_bytes * 10 / mlp_stats.read_us) : 0;
    snprintf(buf, len, "%s%dbit rd %dms %d.%dMB/s dec %dms ren %dms  %d.%dfps",
        mlp_stats.out_bpp == 16 ? "HW16 " : "", mlp_stats.bpp,
        mlp_avg_ms10(mlp_stats.read_us, n_read) / 10,
        mbps10 / 10, mbps10 % 10,
        mlp_avg_ms10(mlp_stats.decode_us, n_read) / 10,
        mlp_avg_ms10(mlp_stats.render_us, mlp_stats.frames_shown) / 10,
        fps10 / 10, fps10 % 10
    );
}

/* one summary line per played file in ML/LOGS/MLP.LOG */
static int mlpu_log_line(char *line, int len);
static int mlpa_log_line(char *line, int len);

static void mlp_stats_log(char *filename)
{
    if (!mlv_play_stats || mlp_stats.frames_read == 0)
    {
        return;
    }

    FILE *f = FIO_CreateFileOrAppend("ML/LOGS/MLP.LOG");
    if (!f)
    {
        return;
    }

    char line[320];
    uint32_t fps10 = mlp_fps10();
    uint32_t n = mlp_stats.frames_read;
    int len = snprintf(line, sizeof(line),
        "MLP4 %s %dx%d %dbpp%s out%d ren%d q%d exact%d | read %d fr %d.%d ms avg %d max %d kB/fr | dec %d.%d ms avg %d max"
        " | wait %d.%d ms avg | shown %d fr render %d.%d ms avg %d max | %d.%d fps\n",
        filename, mlp_stats.xres, mlp_stats.yres, mlp_stats.bpp, mlp_stats.lj92 ? " LJ92" : "",
        mlp_stats.out_bpp, mlp_stats.renderer, mlv_play_quality, mlv_play_exact_fps,
        n, mlp_avg_ms10(mlp_stats.read_us, n) / 10, mlp_avg_ms10(mlp_stats.read_us, n) % 10,
        mlp_stats.read_max / 1000, n ? (uint32_t)(mlp_stats.read_bytes / n / 1024) : 0,
        mlp_avg_ms10(mlp_stats.decode_us, n) / 10, mlp_avg_ms10(mlp_stats.decode_us, n) % 10,
        mlp_stats.decode_max / 1000,
        mlp_avg_ms10(mlp_stats.wait_us, n) / 10, mlp_avg_ms10(mlp_stats.wait_us, n) % 10,
        mlp_stats.frames_shown,
        mlp_avg_ms10(mlp_stats.render_us, mlp_stats.frames_shown) / 10,
        mlp_avg_ms10(mlp_stats.render_us, mlp_stats.frames_shown) % 10,
        mlp_stats.render_max / 1000,
        fps10 / 10, fps10 % 10
    );
    FIO_WriteFile(f, line, MIN(len, (int) sizeof(line) - 1));

    {
        uint64_t total = mlp_stats.last_shown_us - mlp_stats.start_us;
        len = snprintf(line, sizeof(line),
            "  MLP4c per frame: reader headers %d.%d ms, waits for render %d.%d ms, posts %d.%d ms | render task idle %d.%d ms, osd %d.%d ms | %d ms per shown frame\n",
            mlp_avg_ms10(mlp_stats.hdr_us, n) / 10, mlp_avg_ms10(mlp_stats.hdr_us, n) % 10,
            mlp_avg_ms10(mlp_stats.wait_us, n) / 10, mlp_avg_ms10(mlp_stats.wait_us, n) % 10,
            mlp_avg_ms10(mlp_stats.post_us, n) / 10, mlp_avg_ms10(mlp_stats.post_us, n) % 10,
            mlp_avg_ms10(mlp_stats.rq_us, mlp_stats.frames_shown) / 10, mlp_avg_ms10(mlp_stats.rq_us, mlp_stats.frames_shown) % 10,
            mlp_avg_ms10(mlp_stats.osd_us, mlp_stats.frames_shown) / 10, mlp_avg_ms10(mlp_stats.osd_us, mlp_stats.frames_shown) % 10,
            mlp_stats.frames_shown ? (int)(total / mlp_stats.frames_shown / 1000) : 0);
        FIO_WriteFile(f, line, MIN(len, (int) sizeof(line) - 1));
    }

    if (mlv_play_engine)
    {
        uint32_t en = mlp_stats.eng_n;
        len = snprintf(line, sizeof(line),
            "  MLP4 engine: %s%s (bpp %d, failed modes %x), gain %d.%02d%s, rd2 %s, %d strips x %d bands, in %dx%d, out %dx%d | %d fr: pack %d.%d ms, job %d.%d ms avg %d max, blit %d.%d ms\n",
            mlpe.ok < 0 ? "OFF: " : en ? (mlpe.direct ? "on (in place)" : mlpe.dec == 2 ? "on (half size, level LUT)" : "on (repacked)") : "not used", mlpe.ok < 0 ? mlpe.why : "", mlpe.direct, mlpe.bad_direct,
            mlpe.gain_x100 / 100, mlpe.gain_x100 % 100, mlpe.gain_x100 != 100 ? (mlpe.gain_applied == 2 ? " on engine" : mlpe.gain_applied ? " applied" : " NOT applied") : "",
            mlpe.rd2_from_file ? "PH_RD2.BIN" : "zeros",
            mlpe.strips, mlpe.bands, mlpe.in_w, mlpe.in_h, mlpe.out_w, mlpe.out_h, en,
            mlp_avg_ms10(mlp_stats.eng_pack_us, en) / 10, mlp_avg_ms10(mlp_stats.eng_pack_us, en) % 10,
            mlp_avg_ms10(mlp_stats.eng_job_us, en) / 10, mlp_avg_ms10(mlp_stats.eng_job_us, en) % 10,
            mlp_stats.eng_job_max / 1000,
            mlp_avg_ms10(mlp_stats.eng_blit_us, en) / 10, mlp_avg_ms10(mlp_stats.eng_blit_us, en) % 10);
        FIO_WriteFile(f, line, MIN(len, (int) sizeof(line) - 1));
        if (mlpe_gain_black >= 0)
        {
            len = snprintf(line, sizeof(line),
                "  MLP5d gain check (black %d white %d): %s method %d | mean Y: CPU exact %d, shading x gain %d, flat shading %d, channel gains %d, uncorrected %d\n",
                mlpe_gain_black, mlpe_gain_white,
                mlpe_gain_state == 1 ? "hardware gain" : mlpe_gain_state < 0 ? "no match (half size CPU path)" : "not decided",
                mlpe_gain_method, mlpe_gain_y[0], mlpe_gain_y[1], mlpe_gain_y[2], mlpe_gain_y[3], mlpe_gain_y[4]);
            FIO_WriteFile(f, line, MIN(len, (int) sizeof(line) - 1));
        }
        len = snprintf(line, sizeof(line),
            "  MLP5 resize: %s%s%s | %d fr on hw, %d.%d ms avg %d max | refused %d (err %x), busy %d | state %d -> %d | %dx%d -> %dx%d\n",
            !mlv_play_hw_resize ? "off (cpu copy selected)" : mlpr.ok < 0 ? "OFF: " : mlpr.n ? "on" : "not used",
            mlpr.ok < 0 ? mlpr.why : "", "",
            mlpr.n, mlp_avg_ms10(mlpr.us, mlpr.n) / 10, mlp_avg_ms10(mlpr.us, mlpr.n) % 10, mlpr.us_max / 1000,
            mlpr.errors, mlpr.last_err, mlpr.busy, mlpr.state_before, mlpr.state_after,
            mlpr.sw, mlpr.sh, mlpr.dw, mlpr.dh);
        FIO_WriteFile(f, line, MIN(len, (int) sizeof(line) - 1));
        len = snprintf(line, sizeof(line),
            "  MLP10 double buffer: %s%s | %d flips (%d flip cbrs), %d waits (max %d.%d ms), %d timeouts, %d refused, enable retries %d fails %d | Canon buffer %x\n",
            !mlv_play_dbuf ? "off" : mlpd.ok < 0 ? "OFF: " : mlpd.flips ? "on" : "not used",
            mlpd.ok < 0 ? mlpd.why : "",
            mlpd.flips, mlpd.flip_cbrs, mlpd.waits, mlpd.wait_us_max / 1000, (mlpd.wait_us_max / 100) % 10, mlpd.timeouts, mlpd.rejects,
            mlpd.enable_retries, mlpd.enable_fails, mlpd.orig);
        FIO_WriteFile(f, line, MIN(len, (int) sizeof(line) - 1));
        len = mlpa_log_line(line, sizeof(line));
        FIO_WriteFile(f, line, MIN(len, (int) sizeof(line) - 1));
        len = mlpu_log_line(line, sizeof(line));
        FIO_WriteFile(f, line, MIN(len, (int) sizeof(line) - 1));
    }
    FIO_CloseFile(f);
}

static int mlv_play_zoom = 0;
static int mlv_play_zoom_x_pct = 0;
static int mlv_play_zoom_y_pct = 0;

static uint32_t mlv_play_trace_ctx = TRACE_ERROR;

/* OSD menu items */
#define MLV_PLAY_MENU_IDLE    0
#define MLV_PLAY_MENU_FADEIN  1
#define MLV_PLAY_MENU_FADEOUT 2
#define MLV_PLAY_MENU_SHOWN   3
#define MLV_PLAY_MENU_HIDDEN  4


static uint32_t mlv_play_osd_state = MLV_PLAY_MENU_IDLE;
static int32_t mlv_play_osd_x = 360;
static int32_t mlv_play_osd_y = 0;
static uint32_t mlv_play_render_timestep = 10;
static uint32_t mlv_play_idle_timestep = 1000;
static uint32_t mlv_play_osd_force_redraw = 0;
static uint32_t mlv_play_osd_idle = 1000;
static uint32_t mlv_play_osd_item = 0;
static volatile uint32_t mlv_play_paused = 0;
static uint32_t mlv_play_info = 1;
static uint32_t mlv_play_timer_stop = 1;
static uint32_t mlv_play_frames_skipped = 0;

/* this structure is used to build the mlv_xref_t table */
typedef struct 
{
    uint64_t    frameTime;
    uint64_t    frameOffset;
    uint16_t    fileNumber;
    uint16_t    frameType;
} frame_xref_t;

typedef struct
{
    char fullPath[MAX_PATH];
    uint32_t fileSize;
    uint32_t timestamp;
} playlist_entry_t;


#define SCREEN_MSG_LEN  64

typedef struct 
{
    char topLeft[SCREEN_MSG_LEN];
    char topRight[SCREEN_MSG_LEN];
    char botLeft[SCREEN_MSG_LEN];
    char botRight[SCREEN_MSG_LEN];
} screen_msg_t;

typedef struct 
{
    uint32_t frameSize;
    uint32_t allocSize;
    uint8_t aspectX;        /* MLP: sensor columns / rows per raw pixel (from RAWC), 1:1 if unknown */
    uint8_t aspectY;
    void *frameBuffer;
    void *frameBufferAligned;
    screen_msg_t messages;
    uint16_t xRes;
    uint16_t yRes;
    uint16_t bitDepth;
    uint16_t blackLevel;
    uint16_t whiteLevel;
    /* MLP8: position for the timeline, and the seek it belongs to */
    uint32_t frameNo, frameTotal, fps1000, seekGen;
} frame_buf_t;

/* set up two queues - one with empty buffers and one with buffers to render */
static struct msg_queue *mlv_play_queue_empty;
static struct msg_queue *mlv_play_queue_render;
static struct msg_queue *mlv_play_queue_osd;
static struct msg_queue *mlv_play_queue_fps;

/* queue for playlist item submits by scanner tasks */
static struct msg_queue *mlv_playlist_queue;
static struct msg_queue *mlv_playlist_scan_queue;
static playlist_entry_t *mlv_playlist = NULL;
static uint32_t mlv_playlist_entries = 0;

static char mlv_play_next_filename[MAX_PATH];
static char mlv_play_current_filename[MAX_PATH];
static playlist_entry_t mlv_playlist_next(playlist_entry_t current);
static playlist_entry_t mlv_playlist_prev(playlist_entry_t current);
static void mlv_playlist_delete(playlist_entry_t current);
static void mlv_playlist_build(uint32_t priv);
static uint32_t mlv_play_should_stop();

/* microsecond durations for one frame */
static uint32_t mlv_play_frame_div_pos = 0;
static uint32_t mlv_play_frame_dividers[3];


static void mlv_play_flush_queue(struct msg_queue *queue)
{
    uint32_t messages = 0;

    msg_queue_count(queue, &messages);
    while(messages > 0)
    {
        uint32_t tmp_buf = 0;
        msg_queue_receive(queue, &tmp_buf, 0);
        msg_queue_count(queue, &messages);
    }
}

static void mlv_play_next()
{
    playlist_entry_t current;
    playlist_entry_t next;
    
    strncpy(current.fullPath, mlv_play_current_filename, sizeof(current.fullPath));
    
    next = mlv_playlist_next(current);
    
    if(strlen(next.fullPath))
    {
        strncpy(mlv_play_next_filename, next.fullPath, sizeof(mlv_play_next_filename));
        mlv_play_stopfile = 1;
        /* MLP10b: stays paused, so clips can be browsed and played when found */
    }
}

static void mlv_play_prev()
{
    playlist_entry_t current;
    playlist_entry_t next;
    
    strncpy(current.fullPath, mlv_play_current_filename, sizeof(current.fullPath));
    
    next = mlv_playlist_prev(current);
    
    if(strlen(next.fullPath))
    {
        strncpy(mlv_play_next_filename, next.fullPath, sizeof(mlv_play_next_filename));
        mlv_play_stopfile = 1;
        /* MLP10b: stays paused, so clips can be browsed and played when found */
    }
}

static void mlv_play_progressbar(int pct, char *msg)
{
    static int last_pct = -1;
    int border = 4;
    int height = 40;
    int width = 720 - 100;

    int x = (720 - width) / 2;
    int y = (480 - height) / 2;

    if(pct == 0)
    {
        bmp_fill(COLOR_BLACK, x, y - font_med.height - border, width, font_med.height);
        bmp_fill(COLOR_WHITE, x, y, width, height);
        bmp_fill(COLOR_BLACK, x + border - 1, y + border - 1, width - 2 * (border - 1), height - 2 * (border - 1));
        last_pct = -1;
    }
    
    if(last_pct != pct)
    {
        bmp_fill(COLOR_BLUE, x + border, y + border, ((width - 2 * border) * pct) / 100, height - 2 * border);
        bmp_printf(FONT_MED, x, y - font_med.height - border, msg);
        last_pct = pct;
    }
}

/* call with positive duration and some string => print it for a while, then clear it */
/* call with 0 duration and some string => print it without clearing */
/* call with 0 duration and null string => just clear it */
static void mlv_play_show_dlg(uint32_t duration, char *string)
{
    uint32_t width = 500;
    uint32_t height = 128 + 20;
    uint32_t pos_y = (480 - height) / 2;
    uint32_t pos_x = (720 - width) / 2;
    struct bmp_file_t *icon = NULL;
    
    if (string)
    {
        icon = bmp_load_ram((uint8_t *)LDVAR(video_bmp), LDLEN(video_bmp), 0);
        
        bmp_fill(COLOR_BG, pos_x, pos_y, width, height);
        
        /* redraw 4 times in case it gets overdrawn */
        for(int loop = 0; loop < 4; loop++)
        {
            if(icon)
            {
                bmp_draw_scaled_ex(icon, pos_x + 10, pos_y + 10, 128, 128, 0);
            }
            else
            {
                bmp_printf(FONT_CANON, pos_x + 10, pos_y + 10 - font_med.height / 2, "[X]");
            }
            
            bmp_printf(FONT_CANON, pos_x + 128 + 20, pos_y + (128 / 2) - 16, string);
            msleep(duration / 10);
        }
        
        free(icon);
    }
    
    if (duration || !string)
    {
        bmp_fill(COLOR_EMPTY, pos_x, pos_y, width, height);
    }
}

/* run deletion in the same task as playback, to sync with file closing etc */
static int mlv_play_delete_requested = 0;

static void mlv_play_delete_request()
{
    mlv_play_delete_requested = 1;
    mlv_play_show_dlg(0, "Stopping...");
}

/* MLP9: player files that belong to a clip (frame index, thumbnail) live in
 * ML/DATA/<dir>/, named by a hash of the clip's path, not next to the clips */
static void mlp_meta_path(char *out, int len, const char *clip, const char *dir, const char *ext)
{
    static int dirs_made = 0;
    if (!dirs_made)
    {
        FIO_CreateDirectory("ML/DATA");
        FIO_CreateDirectory("ML/DATA/MLPIDX");
        FIO_CreateDirectory("ML/DATA/MLPTHUMB");
        dirs_made = 1;
    }
    snprintf(out, len, "ML/DATA/%s/%08X.%s", dir, mlpe_fnv(clip, strlen(clip)), ext);
}

/* returns 1 on success, 0 on failure */
static int mlv_play_delete_work(char *filename)
{
    {
        char meta[64];
        mlp_meta_path(meta, sizeof(meta), filename, "MLPIDX", "IDX");
        FIO_RemoveFile(meta);
        mlp_meta_path(meta, sizeof(meta), filename, "MLPTHUMB", "THM");
        FIO_RemoveFile(meta);
    }
    uint32_t size = 0;
    uint32_t state = 0;
    uint32_t seq_number = 0;
    char current_ext[4];
    char current_file[128];
    
    /* original extension, to be used as read-only */
    const char* main_ext = filename + strlen(filename) - 3;
    
    trace_write(mlv_play_trace_ctx, "[Delete] Delete request for: '%s'", filename);
    
    strncpy(current_file, filename, sizeof(current_file));
    
    /* file does not exist. the specified base file must exist, so abort */
    if(FIO_GetFileSize(filename, &size))
    {
        trace_write(mlv_play_trace_ctx, "  Does not exist!");
        return 0;
    }
    
    int is_mlv = streq(main_ext, "MLV") || streq(main_ext, "mlv");
    
    while (1)
    {
        switch(state)
        {
            case 0:
                /* try to delete main file */
                strcpy(current_ext, main_ext);
                break;

            case 1:
                /* try to delete index file */
                if (is_mlv)
                {
                    strcpy(current_ext, "IDX");
                }
                else
                {
                    /* index files are only used on MLVs, skip for other files */
                    state++;
                    continue;
                }
                break;
                
            case 2:
                /* try to delete chunk files */
                snprintf(current_ext, 4, "X%02d", seq_number);
                current_ext[0] = main_ext[0];
                break;
                
            case 3:
                /* next chunk file */
                if(seq_number >= 99)
                {
                    /* that would be the hundreth chunk, so lets say that was it */
                    state++;
                }
                else
                {
                    /* increase chunk counter and delete next file */
                    seq_number++;
                    state--;
                }
                continue;
                
            case 4:
                /* we are done */
                return 1;
        }

        for(int drive = 0; drive < 2; drive++)
        {
            /* set extension */
            strcpy(&current_file[strlen(current_file) - 3], current_ext);
            
            /* set drive letter */
            current_file[0] = drive ? 'A' : 'B';
            
            if (!is_mlv)
            {
                if (current_file[0] != filename[0])
                {
                    /* non-MLV files can't be spanned, do not delete the file with the same name from the other card */
                    trace_write(mlv_play_trace_ctx, "[Delete] Skip drive: '%s'", current_file);
                    continue;
                }
            }
            
            trace_write(mlv_play_trace_ctx, "[Delete] Next file: '%s'", current_file);
            
            /* check if file exists */
            if(FIO_GetFileSize(current_file, &size))
            {
                if (state == 0 && current_file[0] == filename[0])
                {
                    trace_write(mlv_play_trace_ctx, "[Delete] main file does not exist '%s'", current_file);
                    return 0;
                }
                continue;
            }

            trace_write(mlv_play_trace_ctx, "  existing, deleting");
            
            /* if existing, try to delete and set fail flag if that doesnt work */
            if(FIO_RemoveFile(current_file))
            {
                trace_write(mlv_play_trace_ctx, "  FAILED");
                return 0;
            }
            else
            {
                trace_write(mlv_play_trace_ctx, "  deleted");
            }
        }
        
        /* if there was no failure in deleting the file, next state */
        state++;
    }
    
    return 1;
}

static int mlv_play_delete()
{
    playlist_entry_t current;
    playlist_entry_t next;
    playlist_entry_t prev;
    
    /* save the currently played file */
    strncpy(current.fullPath, mlv_play_current_filename, sizeof(current.fullPath));
    
    /* check next/prev */
    next = mlv_playlist_next(current);
    prev = mlv_playlist_prev(current);
    
    /* remove the currently played from the playlist */
    mlv_playlist_delete(current);

    /* delete the files */
    int ok = mlv_play_delete_work(current.fullPath);
    trace_write(mlv_play_trace_ctx, "[Delete] returned %s", ok ? "success" : "FAILURE");

    /* check which of the files is available and play it */
    if(strlen(next.fullPath))
    {
        strncpy(mlv_play_next_filename, next.fullPath, sizeof(mlv_play_next_filename));
    }
    else if(strlen(prev.fullPath))
    {
        strncpy(mlv_play_next_filename, prev.fullPath, sizeof(mlv_play_next_filename));
    }
    else
    {
        /* if none is available, just stop playback */
        mlv_play_render_abort = 1;
    }
    
    return ok;
}

static void mlv_play_delete_if_requested()
{
    if (mlv_play_delete_requested)
    {
        mlv_play_show_dlg(0, "Deleting...");
        int ok = mlv_play_delete();
        mlv_play_show_dlg(3000, ok ? "Deleted." : "Delete failed.");
        mlv_play_delete_requested = 0;
    }
}

static void mlv_play_osd_quality(char *msg, uint32_t msg_len, uint32_t selected)
{
    /* MLP test build: four steps, color / fast with the hardware 16-bit decoder output,
     * then color14 / fast14 with the old 14-bit packed output (LJ92 clips only) */
    if(selected)
    {
        /* MLP5: engine (hw resize) -> engine (cpu copy) -> color -> fast -> color14 -> fast14 -> ... */
        int cur = mlv_play_engine ? (mlv_play_hw_resize ? 0 : 1) : 2 + mlv_play_quality + (mlv_play_hw16 ? 0 : 2);
        int next = (cur + 1) % 6;
        mlv_play_engine = (next <= 1);
        mlv_play_hw_resize = (next == 0);
        if (mlv_play_engine && mlpe.ok < 0) mlpe.ok = 0;    /* try again */
        if (mlv_play_hw_resize && mlpr.ok < 0) mlpr.ok = 0;
        int state = next >= 2 ? next - 2 : 0;
        mlv_play_quality = state & 1;
        mlv_play_hw16 = (state & 2) ? 0 : 1;
    }
    
    if(msg)
    {
        if (mlv_play_engine)
            snprintf(msg, msg_len, "%s%s", mlpe.ok < 0 ? "engine(off)" : "engine",
                     !mlv_play_hw_resize ? " cpu" : mlpr.ok < 0 ? " rsz off" : " hw");
        else
            snprintf(msg, msg_len, "%s%s", mlv_play_quality?"fast":"color", mlv_play_hw16?"":"14");
    }
}

static void mlv_play_osd_exact(char *msg, uint32_t msg_len, uint32_t selected)
{
    if(selected)
    {
        mlv_play_exact_fps = MOD(mlv_play_exact_fps + 1, 2);
    }
    
    if(msg)
    {
        /* any idea for a meaningful text here? feature description in long: 
                if enabled: 
                  play at exact fps with dropping if necessary
                  grayscale might keep up with video rate, but color requires dropping for sure
                if disabled:
                  play frame by frame as fast as possible
       */
        snprintf(msg, msg_len, mlv_play_exact_fps?"exact":"all");
    }
}


static void mlv_play_osd_prev(char *msg, uint32_t msg_len, uint32_t selected)
{
    if(selected)
    {
        mlv_play_prev();
    }
    
    if(msg)
    {
        snprintf(msg, msg_len, "<<");
    }
}

static void mlv_play_osd_next(char *msg, uint32_t msg_len, uint32_t selected)
{
    if(selected)
    {
        mlv_play_next();
    }
    
    if(msg)
    {
        snprintf(msg, msg_len, ">>");
    }
}

static void mlv_play_osd_pause(char *msg, uint32_t msg_len, uint32_t selected)
{
    if(selected)
    {
        mlv_play_paused = MOD(mlv_play_paused + 1, 2);
    }
    
    if(msg)
    {
        snprintf(msg, msg_len, mlv_play_paused?"|>":"||");
    }
}

static void mlv_play_osd_quit(char *msg, uint32_t msg_len, uint32_t selected)
{
    if(selected)
    {
        mlv_play_render_abort = 1;
    }
    
    if(msg)
    {
        snprintf(msg, msg_len, "Exit");
    }
}

static uint32_t mlv_play_osd_delete_selected = 0;

static void mlv_play_osd_delete(char *msg, uint32_t msg_len, uint32_t selected)
{
    uint32_t max_time = 5000;

    if(selected)
    {
        if(!mlv_play_osd_delete_selected || selected == 2)
        {
            mlv_play_osd_force_redraw = 1;
            mlv_play_osd_delete_selected = get_ms_clock();
        }
        else
        {
            mlv_play_osd_force_redraw = 0;
            mlv_play_osd_delete_selected = 0;
            mlv_play_delete_request();
        }
    }
    
    if(msg)
    {
        uint32_t time_passed = get_ms_clock() - mlv_play_osd_delete_selected;
        uint32_t seconds = (max_time - time_passed) / 1000;
        
        if(mlv_play_osd_delete_selected && seconds > 0)
        {
            snprintf(msg, msg_len, "[delete? %ds]", seconds);
        }
        else
        {
            mlv_play_osd_delete_selected = 0;
            mlv_play_osd_force_redraw = 0;
            snprintf(msg, msg_len, "Del");
        }
    }
}

static void(*mlv_play_osd_items[])(char *, uint32_t,  uint32_t) = { &mlv_play_osd_prev, &mlv_play_osd_pause, &mlv_play_osd_next, &mlv_play_osd_quality, &mlv_play_osd_exact, &mlv_play_osd_delete, &mlv_play_osd_quit };

static uint32_t mlv_play_osd_handle(uint32_t msg)
{
    switch(msg)
    {
        case MODULE_KEY_PRESS_SET:
        case MODULE_KEY_JOY_CENTER:
        {
            /* execute menu item */
            mlv_play_osd_items[mlv_play_osd_item](NULL, 0, 1);
            break;
        }
        
        case MODULE_KEY_WHEEL_UP:
        //case MODULE_KEY_WHEEL_LEFT:
        case MODULE_KEY_PRESS_LEFT:
        {
            if(mlv_play_osd_item > 0)
            {
                mlv_play_osd_item--;
            }
            break;
        }
        
        case MODULE_KEY_WHEEL_DOWN:
        //case MODULE_KEY_WHEEL_RIGHT:
        case MODULE_KEY_PRESS_RIGHT:
        {
            if(mlv_play_osd_item < COUNT(mlv_play_osd_items) - 1)
            {
                mlv_play_osd_item++;
            }
            break;
        }
    }
    
    return 0;
}

static uint32_t mlv_play_osd_draw()
{
    uint32_t redraw = 0;
    uint32_t border = 4;
    uint32_t y_offset = 28;

    /* undraw last drawn OSD item */
    static char osd_line[128] = "";
    
    uint32_t w = bmp_string_width(FONT_LARGE, osd_line);
    uint32_t h = fontspec_height(FONT_LARGE);
    bmp_fill(COLOR_EMPTY, mlv_play_osd_x - w/2 - border, mlv_play_osd_y - border, w + 2 * border, h + 2 * border);
    
    /* handle animation */
    switch(mlv_play_osd_state)
    {
        case MLV_PLAY_MENU_SHOWN:
        {
            redraw = 0;
            break;
        }
        
        case MLV_PLAY_MENU_HIDDEN:
        case MLV_PLAY_MENU_IDLE:
        {
            mlv_play_osd_y = os.y_max + 1;
            redraw = 0;
            break;
        }
        
        case MLV_PLAY_MENU_FADEIN:
        {
            int y_top = os.y_max - font_large.height - y_offset;
            mlv_play_osd_y = MAX(mlv_play_osd_y - border, y_top);
            if(mlv_play_osd_y <= y_top)
            {
                mlv_play_osd_state = MLV_PLAY_MENU_SHOWN;
            }
            redraw = 1;
            break;
        }
        
        case MLV_PLAY_MENU_FADEOUT:
        {
            int y_bottom = os.y_max + 1;
            mlv_play_osd_y = MIN(mlv_play_osd_y + border, y_bottom);
            if(mlv_play_osd_y >= y_bottom)
            {
                mlv_play_osd_state = MLV_PLAY_MENU_HIDDEN;
            }
            redraw = 1;
            break;
        }
    }
    
    /* draw a line with all OSD buttons */
    char selected_item[64];
    uint32_t selected_x = 0;
    
    strcpy(osd_line, "");
    for(uint32_t pos = 0; pos < COUNT(mlv_play_osd_items); pos++)
    {
        char msg[64];
        mlv_play_osd_items[pos](msg, sizeof(msg), 0);
        
        /* if this is the selected one, keep the position for redrawing highlighted */
        if(pos == mlv_play_osd_item)
        {
            strcpy(selected_item, msg);
            selected_x = bmp_string_width(FONT_LARGE, osd_line);
        }
        
        strcat(osd_line, "  ");
        strcat(osd_line, msg);
        strcat(osd_line, "  ");
    }
    
    w = bmp_string_width(FONT_LARGE, osd_line);
    bmp_fill(COLOR_BG, mlv_play_osd_x - w/2 - border, mlv_play_osd_y - border, w + 2 * border, h + 2 * border);
    bmp_printf(FONT(FONT_LARGE,COLOR_WHITE,COLOR_BG), mlv_play_osd_x - w/2, mlv_play_osd_y, osd_line);
    
    /* draw selected item over with blue background */
    bmp_printf(FONT(FONT_LARGE,COLOR_WHITE,COLOR_BLUE), mlv_play_osd_x - w/2 + selected_x, mlv_play_osd_y, "  %s  ", selected_item);
    
    return redraw;
}

static void mlv_play_osd_act(void *handler)
{
    int entry = 0;
    
    for(entry = 0; entry < COUNT(mlv_play_osd_items); entry++)
    {
        if(mlv_play_osd_items[entry] == handler)
        {
            mlv_play_osd_item = entry;
            mlv_play_osd_state = MLV_PLAY_MENU_FADEIN;
            return;
        }
    }
}

#include "mlp_ui.h"

static void mlv_play_osd_task(void *priv)
{
    uint32_t next_render_time = get_ms_clock() + mlv_play_render_timestep;
 
    mlv_play_osd_state = MLV_PLAY_MENU_IDLE;
    mlv_play_osd_item = 1;
    mlv_play_paused = 0;   
    
    uint32_t last_keypress_time = get_ms_clock();
    TASK_LOOP
    {
        uint32_t key;
        uint32_t timeout = next_render_time - get_ms_clock();
        
        timeout = MIN(timeout, mlv_play_idle_timestep);
        
        if(!msg_queue_receive(mlv_play_queue_osd, &key, timeout))
        {
            /* there was a keypress */
            last_keypress_time = get_ms_clock();
            
            /* no matter which state - these are handled */
            switch(key)
            {
                case MODULE_KEY_WHEEL_LEFT:
                    mlv_play_prev();
                    if(mlv_play_osd_state != MLV_PLAY_MENU_SHOWN)
                    {
                        mlv_play_osd_state = MLV_PLAY_MENU_FADEIN;
                    }
                    break;
                    
                case MODULE_KEY_WHEEL_RIGHT:
                    mlv_play_next();
                    if(mlv_play_osd_state != MLV_PLAY_MENU_SHOWN)
                    {
                        mlv_play_osd_state = MLV_PLAY_MENU_FADEIN;
                    }
                    break;
                    
                case MODULE_KEY_TRASH:
                    mlv_play_osd_act(&mlv_play_osd_delete);
                    mlv_play_osd_delete(NULL, 0, 2);
                    break;

                case MODULE_KEY_PLAY:
                    mlv_play_osd_act(&mlv_play_osd_pause);
                    mlv_play_osd_pause(NULL, 0, 1);
                    break;

                case MODULE_KEY_PRESS_ZOOMIN:
                    mlv_play_osd_state = MLV_PLAY_MENU_HIDDEN;
                    mlv_play_zoom = (mlv_play_zoom + 1) % 4;
                    raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct);
                    break;
                    
                case MODULE_KEY_PRESS_UP:
                    mlv_play_zoom_y_pct = MAX(0, mlv_play_zoom_y_pct - 10);
                    raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct);
                    break;

                case MODULE_KEY_PRESS_DOWN:
                    mlv_play_zoom_y_pct = MIN(100, mlv_play_zoom_y_pct + 10);
                    raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct);
                    break;

                case MODULE_KEY_PRESS_LEFT:
                    mlv_play_zoom_x_pct = MAX(0, mlv_play_zoom_x_pct - 10);
                    raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct);
                    break;

                case MODULE_KEY_PRESS_RIGHT:
                    mlv_play_zoom_x_pct = MIN(100, mlv_play_zoom_x_pct + 10);
                    raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct);
                    break;
            }
            
            switch(mlv_play_osd_state)
            {
                case MLV_PLAY_MENU_SHOWN:
                case MLV_PLAY_MENU_FADEIN:
                {
                    if(key == MODULE_KEY_Q || key == MODULE_KEY_PICSTYLE)
                    {
                        if (!mlv_play_osd_force_redraw)
                        {
                            mlv_play_osd_state = MLV_PLAY_MENU_FADEOUT;
                        }
                    }
                    else
                    {
                        mlv_play_osd_handle(key);
                    }
                    break;
                }

                /* when fading out, still handle and fade back in */
                case MLV_PLAY_MENU_FADEOUT:
                {
                    if(!mlv_play_zoom)
                    {
                        mlv_play_osd_state = MLV_PLAY_MENU_FADEIN;
                        mlv_play_osd_handle(key);
                    }
                    break;
                }
                
                case MLV_PLAY_MENU_IDLE:
                case MLV_PLAY_MENU_HIDDEN:
                {
                    if(!mlv_play_zoom)
                    {
                        if (key == MODULE_KEY_PRESS_SET || key == MODULE_KEY_Q || key == MODULE_KEY_PICSTYLE)
                        {
                            mlv_play_osd_state = MLV_PLAY_MENU_FADEIN;
                        }
                        if (key == MODULE_KEY_INFO)
                        {
                            clrscr();
                            mlv_play_info = MOD(mlv_play_info + 1, 2) ? 2 : 0;
                        }
                    }
                    break;
                }
            }
        }
        uint32_t idle_time = get_ms_clock() - last_keypress_time;
        
        if(mlv_play_render_abort)
        {
            break;
        }
        
        if(mlv_play_osd_draw())
        {
            next_render_time = get_ms_clock() + mlv_play_render_timestep;
        }
        else
        {
            next_render_time = get_ms_clock() + mlv_play_idle_timestep;
            
            /* when redrawing is forced, keep OSD shown */
            if(mlv_play_osd_force_redraw)
            {
                mlv_play_osd_state = MLV_PLAY_MENU_SHOWN;
            }
            else if(idle_time > mlv_play_osd_idle && mlv_play_osd_state == MLV_PLAY_MENU_SHOWN)
            {
                mlv_play_osd_state = MLV_PLAY_MENU_FADEOUT;
            }
        }
        continue;
    }
}


static void mlv_play_xref_resize(frame_xref_t **table, uint32_t entries, uint32_t *allocated)
{
    /* make sure there is no crappy pointer before using */
    if(*allocated == 0)
    {
        *table = NULL;
    }
    
    /* only resize if the buffer is too small */
    if(entries * sizeof(frame_xref_t) > *allocated)
    {
        *allocated += (entries + 1) * sizeof(frame_xref_t);
        *table = realloc(*table, *allocated);
    }
}

static void mlv_play_xref_sort(frame_xref_t *table, uint32_t entries)
{
    if (!entries) return;
    
    uint32_t n = entries;
    do
    {
        uint32_t newn = 1;
        for (uint32_t i = 0; i < n-1; ++i)
        {
            if (table[i].frameTime > table[i+1].frameTime)
            {
                frame_xref_t tmp = table[i+1];
                table[i+1] = table[i];
                table[i] = tmp;
                newn = i + 1;
            }
        }
        n = newn;
    } while (n > 1);
}

static mlv_xref_hdr_t *mlv_play_load_index(char *base_filename)
{
    mlv_xref_hdr_t *block_hdr = NULL;
    char filename[128];
    FILE *in_file = NULL;

    /* MLP9: ML/DATA/MLPIDX first; an old index next to the clip is still used */
    mlp_meta_path(filename, sizeof(filename), base_filename, "MLPIDX", "IDX");
    in_file = FIO_OpenFile(filename, O_RDONLY | O_SYNC);
    if (!in_file)
    {
        strncpy(filename, base_filename, sizeof(filename));
        strcpy(&filename[strlen(filename) - 3], "IDX");
        in_file = FIO_OpenFile(filename, O_RDONLY | O_SYNC);
    }
    
    if (!in_file)
    {
        return NULL;
    }
    
    TASK_LOOP
    {
        mlv_hdr_t buf;
        int64_t position = 0;
        
        position = FIO_SeekSkipFile(in_file, 0, SEEK_CUR);
        
        if(FIO_ReadFile(in_file, &buf, sizeof(mlv_hdr_t)) != sizeof(mlv_hdr_t))
        {
            break;
        }
        
        /* jump back to the beginning of the block just read */
        FIO_SeekSkipFile(in_file, position, SEEK_SET);

        /* we should check the MLVI header for matching UID value to make sure its the right index... */
        if(!memcmp(buf.blockType, "XREF", 4))
        {
            block_hdr = fio_malloc(buf.blockSize);

            if(FIO_ReadFile(in_file, block_hdr, buf.blockSize) != (int32_t)buf.blockSize)
            {
                free(block_hdr);
                block_hdr = NULL;
            }
        }
        else
        {
            FIO_SeekSkipFile(in_file, position + buf.blockSize, SEEK_SET);
        }
        
        /* we are at the same position as before, so abort */
        if(position == FIO_SeekSkipFile(in_file, 0, SEEK_CUR))
        {
            break;
        }
    }
    
    FIO_CloseFile(in_file);
    
    return block_hdr;
}

static void mlv_play_save_index(char *base_filename, mlv_file_hdr_t *ref_file_hdr, int fileCount, frame_xref_t *index, int entries)
{
    char filename[128];
    FILE *out_file = NULL;

    /* MLP9: not next to the clips */
    mlp_meta_path(filename, sizeof(filename), base_filename, "MLPIDX", "IDX");
    
    out_file = FIO_CreateFile(filename);
    
    if (!out_file)
    {
        return;
    }
    
    /* first write MLVI header */
    mlv_file_hdr_t file_hdr = *ref_file_hdr;
    
    /* update fields */
    file_hdr.blockSize = sizeof(mlv_file_hdr_t);
    file_hdr.videoFrameCount = 0;
    file_hdr.audioFrameCount = 0;
    file_hdr.fileNum = fileCount + 1;
    
    FIO_WriteFile(out_file, &file_hdr, sizeof(mlv_file_hdr_t));

    /* now write XREF block */
    mlv_xref_hdr_t hdr;
    
    memset(&hdr, 0x00, sizeof(mlv_xref_hdr_t));
    memcpy(hdr.blockType, "XREF", 4);
    hdr.blockSize = sizeof(mlv_xref_hdr_t) + entries * sizeof(mlv_xref_t);
    hdr.entryCount = entries;
    
    if(FIO_WriteFile(out_file, &hdr, sizeof(mlv_xref_hdr_t)) != sizeof(mlv_xref_hdr_t))
    {
        FIO_CloseFile(out_file);
        return;
    }
    
    uint32_t last_pct = 0;
    mlv_play_progressbar(0, "");
    
    /* allocate at least 512 byte */
    uint32_t entry_count = (512 / sizeof(mlv_xref_t)) + 1;
    mlv_xref_t *buffer = malloc(sizeof(mlv_xref_t) * entry_count);
    
    if(!buffer)
    {
        FIO_CloseFile(out_file);
        return;
    }
    
    /* and then the single entries */
    for(int entry = 0; entry < entries; entry++)
    {
        uint32_t buffer_pos = entry % entry_count;
        mlv_xref_t *field = &buffer[buffer_pos];
        uint32_t pct = (entry * 100) / entries;
        
        if(last_pct != pct)
        {
            char msg[36];
            
            snprintf(msg, sizeof(msg), "Saving index (%d entries)...", entries);
            mlv_play_progressbar(pct, msg);
            last_pct = pct;
        }
        memset(field, 0x00, sizeof(mlv_xref_t));
        
        field->frameOffset = index[entry].frameOffset;
        field->fileNumber = index[entry].fileNumber;
        field->frameType = index[entry].frameType;
        
        if((buffer_pos + 1) == entry_count || ((entry + 1) == entries))
        {
            int32_t write_size = (buffer_pos + 1) * sizeof(mlv_xref_t);
            
            if(FIO_WriteFile(out_file, buffer, write_size) != write_size)
            {
                free(buffer);
                FIO_CloseFile(out_file);
                return;
            }
        }
    }
    
    free(buffer);
    FIO_CloseFile(out_file);
}

static void mlv_play_build_index(char *filename, FILE **chunk_files, uint32_t chunk_count)
{
    frame_xref_t *frame_xref_table = NULL;
    uint32_t frame_xref_entries = 0;
    uint32_t frame_xref_allocated = 0;
    mlv_file_hdr_t main_header;
    
    for(uint32_t chunk = 0; chunk < chunk_count; chunk++)
    {
        uint32_t last_pct = 0;
        int64_t size = 0;
        int64_t position = 0;
        
        size = FIO_SeekSkipFile(chunk_files[chunk], 0, SEEK_END);
        FIO_SeekSkipFile(chunk_files[chunk], 0, SEEK_SET);
        
        mlv_play_progressbar(0, "");
        
        while(1)
        {
            if(ml_shutdown_requested)
            {
                break;
            }
            
            mlv_hdr_t buf;
            uint64_t timestamp = 0;
            
            uint32_t pct = ((position / 10) / (size / 1000));
            
            if(last_pct != pct)
            {
                char msg[100];
                
                snprintf(msg, sizeof(msg), "Building index... (%d/%d)", chunk + 1, chunk_count);
                mlv_play_progressbar(pct, msg);
                last_pct = pct;
            }
            
            int read = FIO_ReadFile(chunk_files[chunk], &buf, sizeof(mlv_hdr_t));
            
            if(read != sizeof(mlv_hdr_t))
            {
                if(read <= 0)
                {
                    break;
                }
                else
                {
                    bmp_printf(FONT_MED, 30, 190, "File #%d ends prematurely, %d bytes read", chunk, read);
                    beep();
                    msleep(2000);
                    return;
                }
            }
            
            /* unexpected block header size? */
            if(buf.blockSize < sizeof(mlv_hdr_t) || buf.blockSize > 50 * 1024 * 1024)
            {
                bmp_printf(FONT_MED, 30, 190, "Invalid header size: %d bytes at 0x%08X", buf.blockSize, position);
                beep();
                msleep(2000);
                return;
            }

            /* file header */
            if(!memcmp(buf.blockType, "MLVI", 4))
            {
                mlv_file_hdr_t file_hdr;
                uint32_t hdr_size = MIN(sizeof(mlv_file_hdr_t), buf.blockSize);
                
                FIO_SeekSkipFile(chunk_files[chunk], position, SEEK_SET);
                
                /* read the whole header block, but limit size to either our local type size or the written block size */
                if(FIO_ReadFile(chunk_files[chunk], &file_hdr, hdr_size) != (int32_t)hdr_size)
                {
                    bmp_printf(FONT_MED, 30, 190, "File ends prematurely during MLVI");
                    beep();
                    msleep(2000);
                    return;
                }

                /* is this the first file? */
                if(file_hdr.fileNum == 0)
                {
                    memcpy(&main_header, &file_hdr, sizeof(mlv_file_hdr_t));
                }
                else
                {
                    /* no, its another chunk */
                    if(main_header.fileGuid != file_hdr.fileGuid)
                    {
                        bmp_printf(FONT_MED, 30, 190, "Error: GUID within the file chunks mismatch!");
                        beep();
                        msleep(2000);
                        return;
                    }
                }
                
                /* emulate timestamp zero (will overwrite version string) */
                timestamp = 0;
            }
            else
            {
                /* all other blocks have a timestamp */
                timestamp = buf.timestamp;
            }
            
            /* dont index NULL blocks */
            if(memcmp(buf.blockType, "NULL", 4))
            {
                mlv_play_xref_resize(&frame_xref_table, frame_xref_entries + 1, &frame_xref_allocated);
                
                /* add xref data */
                frame_xref_table[frame_xref_entries].frameTime = timestamp;
                frame_xref_table[frame_xref_entries].frameOffset = position;
                frame_xref_table[frame_xref_entries].fileNumber = chunk;
                frame_xref_table[frame_xref_entries].frameType =
                    !memcmp(buf.blockType, "VIDF", 4) ? MLV_FRAME_VIDF :
                    !memcmp(buf.blockType, "AUDF", 4) ? MLV_FRAME_AUDF :
                    MLV_FRAME_UNSPECIFIED;
                
                frame_xref_entries++;
            }
            
            position += buf.blockSize;
            FIO_SeekSkipFile(chunk_files[chunk], position, SEEK_SET);
        }
    }
    
    mlv_play_xref_sort(frame_xref_table, frame_xref_entries);
    mlv_play_save_index(filename, &main_header, chunk_count, frame_xref_table, frame_xref_entries);
}

static mlv_xref_hdr_t *mlv_play_get_index(char *filename, FILE **chunk_files, uint32_t chunk_count)
{
    mlv_xref_hdr_t *table = NULL;
    
    table = mlv_play_load_index(filename);
    if(table)
    {
        return table;
    }
    
    bmp_printf(FONT_LARGE, 30, 100, "Preparing:", filename);
    bmp_printf(FONT_MED, 40, 100 + font_large.height + 1, filename);
    mlv_play_build_index(filename, chunk_files, chunk_count);
    
    return mlv_play_load_index(filename);
}

static unsigned int mlv_play_is_raw(FILE *f)
{
    lv_rec_file_footer_t footer;

    /* get current position in file, seek to footer, read and go back where we were */
    int64_t old_pos = FIO_SeekSkipFile(f, 0, SEEK_CUR);
    FIO_SeekSkipFile(f, -(int64_t)sizeof(lv_rec_file_footer_t), SEEK_END);
    int read = FIO_ReadFile(f, &footer, sizeof(lv_rec_file_footer_t));
    FIO_SeekSkipFile(f, old_pos, SEEK_SET);

    /* check if the footer was read */
    if(read != sizeof(lv_rec_file_footer_t))
    {
        return 0;
    }
    
    /* check if the footer is in the right format */
    if(strncmp((char *)footer.magic, "RAWM", 4))
    {
        return 0;
    }
    
    return 1;
}

static unsigned int mlv_play_is_mlv(FILE *f)
{
    mlv_file_hdr_t header;

    /* get current position in file, seek to footer, read and go back where we were */
    int64_t old_pos = FIO_SeekSkipFile(f, 0, SEEK_CUR);
    FIO_SeekSkipFile(f, 0, SEEK_SET);
    int read = FIO_ReadFile(f, &header, sizeof(mlv_file_hdr_t));
    FIO_SeekSkipFile(f, old_pos, SEEK_SET);

    /* check if the footer was read */
    if(read != sizeof(mlv_file_hdr_t))
    {
        return 0;
    }
    
    /* check if the footer is in the right format */
    if(strncmp((char *)header.fileMagic, "MLVI", 4))
    {
        return 0;
    }
    
    return 1;
}

static unsigned int mlv_play_read_footer(FILE *f)
{
    lv_rec_file_footer_t footer;

    /* get current position in file, seek to footer, read and go back where we were */
    int64_t old_pos = FIO_SeekSkipFile(f, 0, SEEK_CUR);
    FIO_SeekSkipFile(f, - (int64_t)sizeof(lv_rec_file_footer_t), SEEK_END);
    int read = FIO_ReadFile(f, &footer, sizeof(lv_rec_file_footer_t));
    FIO_SeekSkipFile(f, old_pos, SEEK_SET);

    /* check if the footer was read */
    if(read != sizeof(lv_rec_file_footer_t))
    {
        bmp_printf(FONT_MED, 30, 190, "File position mismatch. Read %d", read);
        beep();
        msleep(1000);
    }
    
    /* check if the footer is in the right format */
    if(strncmp((char *)footer.magic, "RAWM", 4))
    {
        bmp_printf(FONT_MED, 30, 190, "Footer format mismatch");
        beep();
        msleep(1000);
        return 0;
    }
        
    /* update global variables with data from footer */
    res_x = footer.xRes;
    res_y = footer.yRes;
    frame_count = footer.frameCount + 1;
    frame_size = footer.frameSize;
    raw_info.white_level = footer.raw_info.white_level;
    raw_info.black_level = footer.raw_info.black_level;
    fps1000 = footer.sourceFpsx1000;
    
    return 1;
}


static FILE **mlv_play_load_chunks(char *base_filename, uint32_t *entries)
{
    uint32_t seq_number = 0;
    char filename[128];
    
    *entries = 0;
    
    strncpy(filename, base_filename, sizeof(filename));
    FILE **files = malloc(sizeof(FILE*));
    
    files[0] = FIO_OpenFile(filename, O_RDONLY | O_SYNC);
    if (!files[0])
    {
        return NULL;
    }
    
    (*entries)++;
    while(seq_number < 99)
    {
        files = realloc(files, (*entries + 1) * sizeof(FILE*));
        
        /* check for the next file M00, M01 etc */
        char seq_name[3];

        snprintf(seq_name, 3, "%02d", seq_number);
        seq_number++;

        strcpy(&filename[strlen(filename) - 2], seq_name);

        /* try to open from A: first*/
        filename[0] = 'A';
        files[*entries] = FIO_OpenFile(filename, O_RDONLY | O_SYNC);
        
        /* if failed, try B */
        if (!files[*entries])
        {
            filename[0] = 'B';
            files[*entries] = FIO_OpenFile(filename, O_RDONLY | O_SYNC);
        }
        
        /* when succeeded, check for next chunk, else abort */
        if (files[*entries])
        {
            (*entries)++;
        }
        else
        {
            break;
        }
    }
    return files;
}

static void mlv_play_close_chunks(FILE **chunk_files, uint32_t chunk_count)
{
    if(!chunk_files || !chunk_count || chunk_count > 100)
    {
        bmp_printf(FONT_MED, 30, 400, "mlv_play_close_chunks(): faulty parameters");
        beep();
        return;
    }
    
    for(uint32_t pos = 0; pos < chunk_count; pos++)
    {
        FIO_CloseFile(chunk_files[pos]);
    }
}

/* just don't run it on overexposed footage :) */
static void check_dup_frame(frame_buf_t *buffer)
{
    /* extremely unlikely to get identical values
     * in subsequent frames, because of the noise
     * exception: overexposed areas
     * checking a small number of pixels should be
     * enough for non-overexposed footage, and very fast */

    struct sample
    {
        int pixels[5][5];
    } __attribute__((packed));

    /* store a small sample from current frame and also last 3 frames */
    static struct sample prev_samples[4] = {
        { { { -1 } } },
        { { { -2 } } },
        { { { -3 } } },
        { { { -4 } } },
    };

    prev_samples[3] = prev_samples[2];
    prev_samples[2] = prev_samples[1];
    prev_samples[1] = prev_samples[0];

    /* sample the current frame (all channels) */
    for (int i = -2; i <= 2; i++)
    {
        for (int j = -2; j <= 2; j++)
        {
            prev_samples[0].pixels[i+2][j+2] = 
                raw_get_pixel_ex(
                    buffer->frameBufferAligned,
                    buffer->xRes / 2 + j * 49,
                    buffer->yRes / 2 + i * 49
                );
        }
    }

    /* compare current frame with past samples */
    for (int i = 1; i <= 3; i++)
    {
        if (memcmp(&prev_samples[0], &prev_samples[i], sizeof(prev_samples[0])) == 0)
        {
            printf("Duplicate frame (%d)\n", i);
        }
    }
}

/* MLP renderer state: tables rebuilt only when the geometry changes */
static struct mlp_lut mlp_lut;
static struct mlp_col *mlp_cols = NULL;
static int16_t *mlp_rows = NULL;
static struct
{
    int xres, yres, bpp;
    int width, height, pitch;
    int y1, y2;
    int sx, sy, tx, ty;
    void *vram;
} mlp_geo;

static void mlp_free_tables()
{
    if (mlp_cols)
    {
        free(mlp_cols);
        mlp_cols = NULL;
    }
    if (mlp_rows)
    {
        free(mlp_rows);
        mlp_rows = NULL;
    }
    memset(&mlp_geo, 0, sizeof(mlp_geo));
    mlp_lut.bpp = 0;
}

/* RAW (10/12/14 packed or 16-bit) -> LCD YUV buffer; returns 0 if it cannot render this frame */
static int mlp_render(frame_buf_t *buffer)
{
    int bpp = buffer->bitDepth;
    if (bpp != 10 && bpp != 12 && bpp != 14 && bpp != 16)
    {
        return 0;
    }

    struct vram_info *vram = get_yuv422_vram();
    if (!vram || !vram->vram || vram->width < 2 || vram->height < 1)
    {
        return 0;
    }

    int width = vram->width;
    int height = vram->height;
    int pitch = vram->pitch;
    int words = width / 2;
    int y1 = COERCE(BM2LV_Y(os.y0), 0, height);
    int y2 = COERCE(BM2LV_Y(os.y_max), 0, height);

    if (!mlp_cols || !mlp_rows ||
        mlp_geo.xres != buffer->xRes || mlp_geo.yres != buffer->yRes || mlp_geo.bpp != bpp ||
        mlp_geo.width != width || mlp_geo.height != height || mlp_geo.pitch != pitch ||
        mlp_geo.y1 != y1 || mlp_geo.y2 != y2 || mlp_geo.vram != vram->vram ||
        mlp_geo.sx != lv2raw.sx || mlp_geo.sy != lv2raw.sy ||
        mlp_geo.tx != lv2raw.tx || mlp_geo.ty != lv2raw.ty)
    {
        mlp_free_tables();

        mlp_cols = malloc(words * sizeof(struct mlp_col));
        mlp_rows = malloc(height * sizeof(int16_t));
        int *raw_x = malloc(words * sizeof(int));
        if (!mlp_cols || !mlp_rows || !raw_x)
        {
            if (raw_x) free(raw_x);
            mlp_free_tables();
            return 0;
        }

        /* one RGGB cell per UYVY word (two display pixels), as the core preview */
        for (int k = 0; k < words; k++)
        {
            raw_x[k] = LV2RAW_X(2 * k);
        }
        mlp_cols_build(mlp_cols, raw_x, words, buffer->xRes, bpp);
        free(raw_x);

        for (int y = 0; y < height; y++)
        {
            int yr = LV2RAW_Y(y) & ~1;
            mlp_rows[y] = (y >= y1 && y < y2 && yr >= 0 && yr <= buffer->yRes - 2) ? yr : -1;
        }

        /* black once; lines outside the picture are not touched again */
        memset(vram->vram, 0, height * pitch);

        mlp_geo.xres = buffer->xRes;
        mlp_geo.yres = buffer->yRes;
        mlp_geo.bpp = bpp;
        mlp_geo.width = width;
        mlp_geo.height = height;
        mlp_geo.pitch = pitch;
        mlp_geo.y1 = y1;
        mlp_geo.y2 = y2;
        mlp_geo.vram = vram->vram;
        mlp_geo.sx = lv2raw.sx;
        mlp_geo.sy = lv2raw.sy;
        mlp_geo.tx = lv2raw.tx;
        mlp_geo.ty = lv2raw.ty;
    }

    mlp_lut_update(&mlp_lut, bpp, buffer->blackLevel, buffer->whiteLevel, log2f);

    /* the frame was written by DMA (card or decoder): drop stale cache lines before reading it cached */
    sync_caches();

    const uint8_t *src = CACHEABLE(buffer->frameBufferAligned);
    uint32_t row_bytes = mlp_row_bytes(buffer->xRes, bpp);
    int gray = (mlv_play_quality == RAW_PREVIEW_GRAY_ULTRA_FAST);

    for (int y = y1; y < y2; y++)
    {
        int yr = mlp_rows[y];
        if (yr < 0)
        {
            continue;
        }
        const uint16_t *row0 = (const uint16_t *)(src + yr * row_bytes);
        const uint16_t *row1 = (const uint16_t *)(src + (yr + 1) * row_bytes);
        mlp_render_line((uint32_t *)(vram->vram + y * pitch), row0, row1, mlp_cols, words, bpp, &mlp_lut, gray);
    }

    /* write the YUV lines out for the display DMA */
    sync_caches();
    return 1;
}

/* MLP5: engine output -> LCD buffer on Canon's resizer (filtered, no CPU pass).
 * Returns 1 if the resizer wrote the picture. */
static int mlpe_blit_hw(frame_buf_t *buffer, struct vram_info *vram, int y1, int y2, int clear, uint32_t layout)
{
    int width = vram->width;
    int pitch = vram->pitch;
    uint8_t *base = vram->vram;
    if (pitch & 3) return 0;

    /* the visible part of the engine output: clip size, cut to whole strips.
     * MLP5c: d = 2 when the engine made a half size picture (raw coordinates / 2) */
    int d = mlpe.dec == 2 ? 2 : 1;
    int vis_w = MIN(buffer->xRes, mlpe.out_w * d);
    int vis_h = MIN(buffer->yRes, mlpe.out_h * d);
    if (d == 2) { vis_w = MIN(vis_w, mlpe.w * 2); vis_h = MIN(vis_h, mlpe.h * 2); }
    if (mlpe.valid_w) { vis_w = MIN(vis_w, mlpe.valid_w * d); vis_h = MIN(vis_h, mlpe.valid_h * d); }

    /* where the picture goes on the LCD; x in steps of 16 px (32 bytes) for the DMA */
    int dx0 = COERCE(RAW2LV_X(0), 0, width);
    int dx1 = COERCE(RAW2LV_X(vis_w), 0, width);
    int dy0 = COERCE(RAW2LV_Y(0), y1, y2);
    int dy1 = COERCE(RAW2LV_Y(vis_h), y1, y2);
    dx0 = (dx0 + 15) & ~15;
    dx1 &= ~15;
    if (dx1 - dx0 < 64 || dy1 - dy0 < 32) return 0;

    /* the matching source rectangle in engine output pixels (zoomed in: only part of the frame) */
    int ow = vis_w / d, oh = vis_h / d;
    int sx0 = (COERCE(LV2RAW_X(dx0), 0, vis_w) / d) & ~15;
    int sx1 = (COERCE(LV2RAW_X(dx1), 0, vis_w) / d) & ~1;
    int sy0 = COERCE(LV2RAW_Y(dy0), 0, vis_h) / d;
    int sy1 = COERCE(LV2RAW_Y(dy1), 0, vis_h) / d;

    /* MLP8: full screen: the whole picture as large as the LCD allows, aspect kept */
    if (mlv_play_fullscreen && !mlv_play_zoom)
    {
        int W = width, H = vram->height;
        uint64_t pw = (uint64_t) vis_w * MAX(buffer->aspectX, 1);
        uint64_t ph = (uint64_t) vis_h * MAX(buffer->aspectY, 1);
        int dw, dh;
        if (pw * H > ph * W) { dw = W; dh = (int)(ph * W / pw); }
        else { dh = H; dw = (int)(pw * H / ph); }
        dw &= ~15; dh &= ~1;
        dx0 = ((W - dw) / 2) & ~15; dx1 = dx0 + dw;
        dy0 = ((H - dh) / 2) & ~1;  dy1 = dy0 + dh;
        sx0 = 0; sx1 = ow & ~1; sy0 = 0; sy1 = oh;
        y1 = 0; y2 = H;
        if (dx1 - dx0 < 64 || dy1 - dy0 < 32) return 0;
    }
    sx1 = MIN(sx1, ow); sy1 = MIN(sy1, oh);
    if (sx1 - sx0 < 32 || sy1 - sy0 < 16) return 0;

    /* MLP7: into the buffer that is not on screen, then flip at the display's pace */
    int dbuf = 0;
    if (mlv_play_dbuf && mlpd.ok >= 0 && pitch == width * 2)
    {
        uint32_t *key = 0;
        uint8_t *back = mlpd_back(vram->vram, width, vram->height, &key);
        if (back)
        {
            base = back;
            dbuf = 1;
            if (!mlpd.active) { mlpd.key[0] = mlpd.key[1] = 0; }
            clear = (*key != layout) || (layout == 0);
            *key = layout;
        }
    }
    if (!dbuf) mlpd_stop();

    if (clear)
    {
        /* black around the picture, once per layout and buffer; written back before the DMA */
        if (dbuf)
        {
            memset(base, 0, vram->height * pitch);
        }
        else for (int y = y1; y < y2; y++)
        {
            memset(base + y * pitch, 0, width * 2);
        }
        sync_caches();
    }

    uint8_t *src = (uint8_t *) mlpe.out + sy0 * mlpe.out_pitch + sx0 * 2;
    uint8_t *dst = base + dy0 * pitch + dx0 * 2;
    if (!mlpr_resize(src, mlpe.out_pitch / 2, sx1 - sx0, sy1 - sy0, dst, pitch / 2, dx1 - dx0, dy1 - dy0))
    {
        return 0;
    }
    if (dbuf) mlpd_flip();
    return 1;
}

/* MLP4: engine output (UYVY, signed chroma like the LCD) -> LCD buffer;
 * MLP5: on Canon's resizer when it works, else nearest neighbour on the CPU */
static int mlpe_blit(frame_buf_t *buffer)
{
    struct vram_info *vram = get_yuv422_vram();
    if (!vram || !vram->vram || vram->width < 2 || vram->height < 1)
    {
        return 0;
    }
    int width = vram->width;
    int height = vram->height;
    int pitch = vram->pitch;
    int words = width / 2;
    int y1 = COERCE(BM2LV_Y(os.y0), 0, height);
    int y2 = COERCE(BM2LV_Y(os.y_max), 0, height);

    /* black outside the picture: only when the layout changes (MLP4e) */
    static uint32_t last_key = 0;
    static int last_hw = -1;
    if (mlv_play_fullscreen && !mlv_play_zoom && mlv_play_hw_resize) { y1 = 0; y2 = height; }
    uint32_t layout = (mlv_play_fullscreen << 30) ^ (buffer->xRes << 20) ^ (buffer->yRes << 8) ^ y1 ^ (y2 << 12) ^ lv2raw.sy ^ lv2raw.tx ^ (lv2raw.ty << 4) ^ (mlpe.dec << 28) ^ (mlpe.valid_w << 14) ^ (mlpe.valid_h << 2);
    uint32_t key = (uint32_t) vram->vram ^ layout;
    int clear = (key != last_key);
    last_key = key;

    if (mlv_play_hw_resize && mlpr.ok >= 0)
    {
        if (mlpe_blit_hw(buffer, vram, y1, y2, clear || last_hw != 1, layout))
        {
            last_hw = 1;
            return 1;
        }
    }
    /* the CPU copy draws into Canon's buffer: show that one again */
    mlpd_stop();
    if (last_hw != 0) clear = 1;
    last_hw = 0;

    static int16_t col[1024];
    if (words > (int) COUNT(col)) words = COUNT(col);
    int d = mlpe.dec == 2 ? 2 : 1;
    int out_words = (d == 2 ? mlpe.w : mlpe.out_w) / 2;
    out_words = MIN(out_words, mlpe.out_w / 2);
    if (mlpe.valid_w) out_words = MIN(out_words, mlpe.valid_w / 2);
    for (int k = 0; k < words; k++)
    {
        int x = LV2RAW_X(2 * k) / 2 / d;
        col[k] = (x >= 0 && x < out_words && 2 * x * d < buffer->xRes) ? x : -1;
    }

    const uint32_t *src = CACHEABLE(mlpe.out);
    int src_pitch_words = mlpe.out_pitch / 4;
    sync_caches();      /* the engine wrote by DMA */
    for (int y = y1; y < y2; y++)
    {
        uint32_t *dst_row = (uint32_t *)(vram->vram + y * pitch);
        int yr = LV2RAW_Y(y);
        if (yr >= 0) yr /= d;
        if (yr < 0 || yr * d >= buffer->yRes || yr >= mlpe.out_h || (mlpe.valid_h && yr >= mlpe.valid_h))
        {
            if (clear) memset(dst_row, 0, words * 4);
            continue;
        }
        const uint32_t *s = src + yr * src_pitch_words;
        for (int k = 0; k < words; k++)
        {
            int x = col[k];
            dst_row[k] = (x >= 0) ? s[x] : 0;
        }
    }
    sync_caches();
    return 1;
}

static void mlv_play_render_frame(frame_buf_t *buffer, int count)
{
    raw_info.buffer = buffer->frameBufferAligned;
    raw_info.bits_per_pixel = buffer->bitDepth;
    raw_info.black_level = buffer->blackLevel;
    raw_info.white_level = buffer->whiteLevel;
    raw_set_geometry(buffer->xRes, buffer->yRes, 0, 0, 0, 0);

    /* MLP: aspect ratio from the RAWC block (1:1 if the clip has none) */
    raw_force_aspect_ratio(MAX(buffer->aspectX, 1), MAX(buffer->aspectY, 1));

    uint64_t t0 = get_us_clock();

    if(raw_twk_available())
    {
        mlpd_stop();
        raw_twk_render_ex(buffer->frameBufferAligned, buffer->xRes, buffer->yRes, buffer->bitDepth, mlv_play_quality, buffer->blackLevel);
        mlp_stats.renderer = MLP_RENDERER_TWK;
    }
    else
    {
        int engine_done = 0;
        if (mlv_play_engine && mlpe.ok >= 0)
        {
            if (mlpe_develop(buffer->frameBufferAligned, buffer->xRes, buffer->yRes, buffer->bitDepth, buffer->blackLevel, buffer->whiteLevel))
            {
                uint64_t tb = get_us_clock();
                engine_done = mlpe_blit(buffer);
                if (count)
                {
                    mlp_stats.eng_n++;
                    mlp_stats.eng_pack_us += mlpe.t_pack;
                    mlp_stats.eng_job_us += mlpe.t_job;
                    mlp_stats.eng_job_max = MAX(mlp_stats.eng_job_max, mlpe.t_job);
                    mlp_stats.eng_blit_us += mlp_us_since(tb);
                }
            }
        }

        if (engine_done)
        {
            mlp_stats.renderer = MLP_RENDERER_ENGINE;
        }
        else if (mlpd_stop(), mlp_render(buffer))
        {
            mlp_stats.renderer = MLP_RENDERER_MLP;
        }
        else
        {
            /* old path (14-bit only) */
            raw_preview_fast_ex((void*)-1,(void*)-1,-1,-1,mlv_play_quality);
            mlp_stats.renderer = 0;
        }

        /* raw_get_pixel_ex() only understands 14-bit packed data */
        if (!mlv_play_paused && buffer->bitDepth == 14)
        {
            check_dup_frame(buffer);
        }
    }

    if (count)
    {
        uint32_t dt = mlp_us_since(t0);
        mlp_stats.last_render = dt;
        mlp_stats.render_us += dt;
        mlp_stats.render_max = MAX(mlp_stats.render_max, dt);
        mlp_stats.frames_shown++;
        mlp_stats.last_shown_us = get_us_clock();
    }
}

/* MLP8: clip info text; only drawn while paused (it cost frames while playing) */
static void mlp_draw_info(const screen_msg_t *m)
{
    const int left = 25, right = 696, width = right - left;
    const int meta_step = fontspec_height(FONT_MED) + 3;
    const int stats_step = fontspec_height(FONT_MONO_20) + 3;
    int meta_y = 43;
    int split_metadata = bmp_string_width(FONT_MED, m->botLeft) +
                         bmp_string_width(FONT_MED, m->botRight) + 16 > width;
    int next_y = meta_y + meta_step * (split_metadata ? 2 : 1);
    char stats[96] = "";
    const char *stats_tail = NULL;
    if (mlv_play_stats)
    {
        mlp_stats_line(stats, sizeof(stats));
        int end = bmp_strlen_clipped(FONT_MONO_20, stats, width);
        if (end > 0 && stats[end])
        {
            /* Wrap at a word boundary instead of losing performance data. */
            int cut = end;
            while (cut > 0 && stats[cut] != ' ') cut--;
            if (cut > 0)
            {
                stats[cut] = 0;
                stats_tail = stats + cut + 1;
                while (*stats_tail == ' ') stats_tail++;
                if (!*stats_tail) stats_tail = NULL;
            }
        }
        next_y += stats_step * (stats_tail ? 2 : 1);
    }
    int ph = next_y + 7;
    /* A long lens name or stats row can make this card taller only on one clip. */
    if (mlpu_info_shown > ph) bmp_fill(COLOR_EMPTY, 0, ph, 720, mlpu_info_shown - ph);
    mlpu_card(MLPU_SURFACE, 12, 5, 696, ph - 5);
    mlpu_card(MLPU_ACCENT, 24, 15, 70, 24);
    bmp_printf(FONT(FONT_SMALL, COLOR_BLACK, MLPU_ACCENT) | FONT_ALIGN_CENTER, 59, 21, "PAUSED");
    mlpu_print_clipped(FONT(FONT_MED, COLOR_WHITE, MLPU_SURFACE), 106, 14, 333, m->topLeft);
    mlpu_print_clipped(FONT(FONT_MONO_20, MLPU_MUTED, MLPU_SURFACE) | FONT_ALIGN_RIGHT, right, 15, 246, m->topRight);
    mlpu_print_clipped(FONT(FONT_MED, COLOR_WHITE, MLPU_SURFACE), left, meta_y, width, m->botLeft);
    mlpu_print_clipped(FONT(FONT_MED, COLOR_WHITE, MLPU_SURFACE) | FONT_ALIGN_RIGHT,
                       right, meta_y + (split_metadata ? meta_step : 0), width, m->botRight);
    if (mlv_play_stats)
    {
        int stats_y = meta_y + meta_step * (split_metadata ? 2 : 1);
        mlpu_print_clipped(FONT(FONT_MONO_20, COLOR_GRAY(85), MLPU_SURFACE), left, stats_y, width, stats);
        if (stats_tail)
            mlpu_print_clipped(FONT(FONT_MONO_20, COLOR_GRAY(85), MLPU_SURFACE), left, stats_y + stats_step, width, stats_tail);
    }
    mlpu_info_shown = ph;
}

static void mlp_clear_info(void)
{
    if (!mlpu_info_shown) return;
    bmp_fill(COLOR_EMPTY, 0, 0, 720, mlpu_info_shown);
    mlpu_info_shown = 0;
}

static void mlv_play_render_task(uint32_t priv)
{
    frame_buf_t *buffer_paused = NULL;
    frame_buf_t *paused_shown = NULL;      /* MLP10d: buffer_paused is on screen */
    uint32_t paused_t = 0;
    
    TASK_LOOP
    {
        frame_buf_t *buffer;
        
        /* signal to stop rendering */
        if(mlv_play_render_abort)
        {
            break;
        }
        
        /* user exited from playback */
        if(gui_state != GUISTATE_PLAYMENU)
        {
            break;
        }

        /* MLP8: the grid view uses the screen and the engine */
        if (mlpu_grid_active)
        {
            if (buffer_paused)
            {
                msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer_paused);
                buffer_paused = NULL;
            }
            mlpd_stop();
            paused_shown = NULL;
            mlpu_render_parked = 1;
            msleep(20);
            continue;
        }
        mlpu_render_parked = 0;

        /* MLP8: a seek while paused: show the frame from the new position */
        if (buffer_paused && buffer_paused->seekGen != mlv_play_seek_gen)
        {
            msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer_paused);
            buffer_paused = NULL;
        }
        
        if(mlv_play_paused && !mlv_play_should_stop() && buffer_paused)
        {
            /* MLP10d: drawn once (again only if the screen was cleared); the OSD task draws all text */
            if (paused_shown != buffer_paused || mlpu_video_dirty || get_ms_clock() - paused_t > 1000)
            {
                mlpu_video_dirty = 0;
                mlv_play_render_frame(buffer_paused, 0);
                mlpu_publish(buffer_paused);
                paused_shown = buffer_paused;
                paused_t = get_ms_clock();
            }
            msleep(20);
            continue;
        }
        
        /* is there something to render? */
        uint64_t mlp_t_rq = get_us_clock();
        if(msg_queue_receive(mlv_play_queue_render, &buffer, 50))
        {
            mlp_stats.rq_us += mlp_us_since(mlp_t_rq);
            continue;
        }
        mlp_stats.rq_us += mlp_us_since(mlp_t_rq);

        /* MLP8: frames read before a seek are dropped */
        if (buffer->seekGen != mlv_play_seek_gen)
        {
            msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
            continue;
        }
        
        /* if in pause mode, fetch a buffer for pause display and keep it */
        if(mlv_play_paused)
        {
            /* MLP10d: give back the one held so far (it leaked when frames
             * arrived while switching clips paused: buffers ran out, playback died) */
            if (buffer_paused) msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer_paused);
            buffer_paused = buffer;
            paused_shown = NULL;
            continue;
        }
        else if(buffer_paused)
        {
            /* free the pause display buffer */
            msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer_paused);
            buffer_paused = NULL;
        }

        if(!buffer->frameBuffer)
        {
            bmp_printf(FONT_MED, 30, 400, "buffer empty");
            beep();
            msleep(1000);
            msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
            break;
        }

        mlv_play_render_frame(buffer, 1);
        uint64_t mlp_t_osd = get_us_clock();
        mlpu_publish(buffer);
        mlp_stats.osd_us += mlp_us_since(mlp_t_osd);

        /* finished displaying, requeue frame buffer for refilling */
        msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
    }
    
    if(buffer_paused)
    {
        msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer_paused);
    }
    
    /* only this task uses the MLP tables and the engine buffers */
    mlp_free_tables();
    mlpd_shutdown();
    mlpe_shutdown();
    mlpr_shutdown();
    mlv_play_rendering = 0;
}

static uint32_t mlv_play_should_stop()
{
    /* powering off the camera is for sure a good reason to stop any playback */
    if(ml_shutdown_requested)
    {
        return 1;
    }
    
    /* not playing anymore because user left the current GUI state somehow */
    if(gui_state != GUISTATE_PLAYMENU)
    {
        return 1;
    }
    
    /* suddenly the render task exited, it makes no more sense to play */
    if(!mlv_play_rendering)
    {
        return 1;
    }
    
    /* the current file playback is requested to be stopped. reason might be a file change */
    if(mlv_play_stopfile)
    {
        return 1;
    }
    
    /* should the current file be deleted? stop playback first */
    if (mlv_play_delete_requested)
    {
        return 1;
    }
    
    return 0;
}

static void mlv_play_clear_screen()
{
    /* clear anything */
    vram_clear_lv();
    clrscr();
    
    /* MLP10d: the OSD task redraws text and bar, the render task the paused frame */
    mlpu_video_dirty = 1;
    msg_queue_post(mlv_play_queue_osd, (uint32_t) 0);
}

static void mlv_play_fps_tick(int expiry_value, void *priv)
{
    uint32_t offset = mlv_play_frame_dividers[mlv_play_frame_div_pos];
    mlv_play_frame_div_pos = (mlv_play_frame_div_pos + 1) % 3;

    if(mlv_play_timer_stop)
    {
        mlv_play_timer_stop = 0;
        return;
    }

    /* MLP10c: no ticks while paused: a long pause filled the queue (100 ticks) and
     * "All frames" off then skipped that many frames on resume, often to the end
     * of the clip, which pauses again - the clip seemed not to resume */
    if (!mlv_play_paused)
    {
        msg_queue_post(mlv_play_queue_fps, 0);
    }

    SetHPTimerNextTick(expiry_value, offset, &mlv_play_fps_tick, &mlv_play_fps_tick, NULL);
}

static void mlv_play_stop_fps_timer()
{
    mlv_play_timer_stop = 1;
    while(mlv_play_timer_stop)
    {
        msleep(20);
    }
}

static void mlv_play_start_fps_timer(uint32_t fps_nom, uint32_t fps_denom)
{
    if (fps_nom == 0 || fps_nom < 2 * fps_denom)
    {
        /* fps too low or bad metadata? play at 24 fps */
        fps_denom = MAX(fps_denom, 1);
        fps_nom = 24 * fps_denom;
    }
    
    uint32_t three_frames = 3 * 1000000 * fps_denom / fps_nom;

    mlv_play_frame_dividers[0] = mlv_play_frame_dividers[1] = mlv_play_frame_dividers[2] = three_frames / 3;
    switch(three_frames % 3)
    {
        case 2:
            mlv_play_frame_dividers[1]++;
            // SJE this falls through.  Is it supposed to?  It's always
            // been this way, there are no comments, so I don't know.
            // I do want to stop the GCC warning though.  So:
            //
            // fall through
        case 1:
            mlv_play_frame_dividers[0]++;
        default:
            break;
    }

    /* ensure the queue is empty */
    mlv_play_flush_queue(mlv_play_queue_fps);
    
    /* reset counters */
    mlv_play_frame_div_pos = 0;
    mlv_play_timer_stop = 0;
    mlv_play_frames_skipped = 0;
    
    /* and finally start timer in 1 us */
    SetHPTimerAfterNow(1, &mlv_play_fps_tick, &mlv_play_fps_tick, NULL);
}


/* MLP6: LJ92 decoding in its own task, so the card read of the next frame runs while
 * Canon's decoder works on this one (they were one after the other in the reader: 25 + 20 ms).
 * Two compressed buffers (slots); a slot's semaphore is held from the card read until the
 * decoder has finished with it. Frames reach the render queue in order (one decoder task). */
struct mlp_dec_job
{
    frame_buf_t *buffer;
    struct memSuite *suite;
    int slot, out_bpp, xres, yres, bpp_in, black, white;
};
static struct mlp_dec_job mlp_dec_jobs[2];
static struct msg_queue *mlp_dec_queue = NULL;
static struct semaphore *mlp_dec_slot_sem[2] = { NULL, NULL };
static volatile int mlp_dec_task_state = 0;   /* 0 none, 1 running, 2 finished */

static void mlp_dec_post_render(frame_buf_t *buffer)
{
    uint64_t t = get_us_clock();
    while (1)
    {
        if (msg_queue_post(mlv_play_queue_render, (uint32_t) buffer))
        {
            if (mlv_play_should_stop())
            {
                msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
                break;
            }
            msleep(10);
        }
        else
        {
            break;
        }
    }
    mlp_stats.post_us += mlp_us_since(t);
}

static volatile int mlp_dec_broken = 0;       /* MLP6b: decoder task failed once: decode in the reader again */

static void mlp_dec_task(void *unused)
{
    mlp_dec_task_state = 3;     /* alive */
    while (1)
    {
        uint32_t msg = 0;
        if (msg_queue_receive(mlp_dec_queue, &msg, 200))
        {
            continue;
        }
        if (msg == 0 || msg > 2) break;     /* 0: quit */
        struct mlp_dec_job job = mlp_dec_jobs[msg - 1];   /* copy: the reader refills the slot once it is given back */
        struct mlp_dec_job *j = &job;
        frame_buf_t *buffer = j->buffer;

        uint64_t t = get_us_clock();
        /* MLP5b: not while the engine job runs (shared C0F37xxx block) */
        int hw_locked = mlp_hw_sem && take_semaphore(mlp_hw_sem, 1000) == 0;
        lossless_decompress_raw(j->suite, buffer->frameBufferAligned, j->xres, j->yres, j->out_bpp);
        if (hw_locked) give_semaphore(mlp_hw_sem);
        give_semaphore(mlp_dec_slot_sem[j->slot]);
        uint32_t dt = mlp_us_since(t);
        mlp_stats.last_decode = dt;
        mlp_stats.decode_us += dt;
        mlp_stats.decode_max = MAX(mlp_stats.decode_max, dt);
        mlp_stats.out_bpp = j->out_bpp;

        if (j->out_bpp == 16)
        {
            buffer->blackLevel = j->black << (16 - j->bpp_in);
            buffer->whiteLevel = j->white << (16 - j->bpp_in);
            buffer->bitDepth = 16;
        }

        if (mlv_play_should_stop())
        {
            msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
        }
        else
        {
            mlp_dec_post_render(buffer);
        }
    }
    mlp_dec_task_state = 2;
}

/* start once per file; returns 1 if the decoder task runs */
static int mlp_dec_start(void)
{
    if (mlp_dec_broken) return 0;
    if (mlp_dec_task_state == 1 || mlp_dec_task_state == 3) return 1;
    if (!mlp_dec_queue) mlp_dec_queue = msg_queue_create("mlp_dec_q", 4);
    for (int i = 0; i < 2; i++)
        if (!mlp_dec_slot_sem[i]) mlp_dec_slot_sem[i] = create_named_semaphore("mlp_dec_slot", SEM_CREATE_UNLOCKED);
    if (!mlp_dec_queue || !mlp_dec_slot_sem[0] || !mlp_dec_slot_sem[1]) return 0;
    /* empty the queue (left over from a stopped file) */
    uint32_t m;
    while (!msg_queue_receive(mlp_dec_queue, &m, 1));
    mlp_dec_task_state = 1;
    /* MLP6b: Canon's decoder calls need a real stack (0x1000 was too small) */
    task_create("mlp_dec_task", 0x1d, 0x4000, mlp_dec_task, NULL);
    for (int i = 0; i < 50 && mlp_dec_task_state != 3; i++) msleep(10);
    if (mlp_dec_task_state != 3)
    {
        mlp_dec_broken = 1;
        return 0;
    }
    return 1;
}

/* wait until every queued frame is decoded and handed on, then end the task */
static void mlp_dec_stop(void)
{
    if (mlp_dec_task_state != 3) { mlp_dec_task_state = 0; return; }
    msg_queue_post(mlp_dec_queue, 0);
    for (int i = 0; i < 300 && mlp_dec_task_state == 3; i++) msleep(10);
    if (mlp_dec_task_state == 3) mlp_dec_broken = 1;
    mlp_dec_task_state = 0;
}

#include "mlp_audio.h"

static void mlv_play_mlv(char *filename, FILE **chunk_files, uint32_t chunk_count)
{
    uint32_t fps_timer_started = 0;
    uint32_t frame_size = 0;
    uint32_t frame_count = 0;
    mlv_xref_hdr_t *block_xref = NULL;
    mlv_lens_hdr_t lens_block = {0};
    mlv_rawi_hdr_t rawi_block = {0};
    mlv_wavi_hdr_t wavi_block = {0};
    mlv_rtci_hdr_t rtci_block = {0};
    mlv_file_hdr_t main_header = {0};

    void *mlv_play_decomp_buf = NULL;
    struct memSuite *mlv_play_decomp_suite = NULL;
    void *mlp_decomp_buf2 = NULL;               /* MLP6: second compressed buffer */
    struct memSuite *mlp_decomp_suite2 = NULL;
    int mlp_async = 0, mlp_slot = 0;
    int mlp_force_p14 = 0;
    int mlp_aspect_x = 1, mlp_aspect_y = 1;

    /* read footer information and update global variables, will seek automatically */
    if(chunk_count < 1 || !mlv_play_is_mlv(chunk_files[0]))
    {
        bmp_printf(FONT_LARGE, 30, 100, "Invalid MLV:", filename);
        bmp_printf(FONT_MED, 40, 100 + font_large.height + 1, filename);
        return;
    }
    
    /* load or create index file */
    block_xref = mlv_play_get_index(filename, chunk_files, chunk_count);
    if (!block_xref)
    {
        bmp_printf(FONT_LARGE, 30, 100, "Index error:", filename);
        bmp_printf(FONT_MED, 40, 100 + font_large.height + 1, filename);
        return;
    }

    mlv_xref_t *xrefs = (mlv_xref_t *)&(((uint8_t*)block_xref)[sizeof(mlv_xref_hdr_t)]);
    
    /* index building would print on screen */
    mlv_play_clear_screen();
    mlp_stats_reset();
    if (mlpa.ok >= 0) { snprintf(mlpa.why, sizeof(mlpa.why), "clip has no sound"); mlpa.starts = mlpa.buffers = 0; }
    
    /* The index is time-sorted: WAVI need not precede the first VIDF. */
    if (mlv_play_sound)
        mlpa_prepare(filename, chunk_files, chunk_count, xrefs, block_xref->entryCount);

    uint32_t block_xref_pos = 0;
    while(1)
    {
        /* after playback is finished, return to beginning and put into pause */
        if (block_xref_pos == block_xref->entryCount)
        {
            /* MLP: one log line per complete pass, then start counting again */
            mlp_stats_log(filename);
            mlp_stats_reset();

            /* reset counter */
            block_xref_pos = 0;

            /* miscellaneous cleanup */
            mlv_play_flush_queue(mlv_play_queue_fps);
            mlv_play_info = (mlv_play_info == 1 ? 2 : mlv_play_info);

            mlv_play_paused = 1;
        }

        /* MLP9c: seek to a video frame (timeline handle moved with the keys) */
        if (mlv_play_seek_frame)
        {
            uint32_t want = mlv_play_seek_frame - 1, n = 0, target = block_xref->entryCount;
            mlv_play_seek_frame = 0;
            for (uint32_t i = 0; i < block_xref->entryCount; i++)
            {
                if (xrefs[i].frameType != MLV_FRAME_VIDF) continue;
                if (n++ == want) { target = i; break; }
            }
            if (target < block_xref->entryCount)
            {
                block_xref_pos = target;
                mlv_play_seek_gen++;
                mlv_play_flush_queue(mlv_play_queue_fps);
            }
        }

        /* MLP8: seek from the timeline: next video frame at or after that point */
        if (mlv_play_seek_req)
        {
            uint32_t pm = mlv_play_seek_req - 1;
            mlv_play_seek_req = 0;
            uint32_t target = (uint32_t)((uint64_t) block_xref->entryCount * pm / 1000);
            while (target < block_xref->entryCount && xrefs[target].frameType != MLV_FRAME_VIDF) target++;
            if (target < block_xref->entryCount)
            {
                block_xref_pos = target;
                mlv_play_seek_gen++;
                mlv_play_flush_queue(mlv_play_queue_fps);
            }
        }

        /* no not pause reader anymore, the renderer might still need a frame */
        //while(mlv_play_paused && !mlv_play_should_stop())
        //{
        //    msleep(100);
        //}

        /* there are various reasons why this read/play task should get stopped */
        if(mlv_play_should_stop())
        {
            break;
        }

        /* Pace audio clips even before SoundDev starts, so the first pass cannot outrun it. */
        if(mlv_play_exact_fps || (mlv_play_sound && mlpa.clip && mlpa_phase == 2))
        {
            if (xrefs[block_xref_pos].frameType == MLV_FRAME_VIDF)
            {
                uint32_t frames_to_skip = 0;
                msg_queue_count(mlv_play_queue_fps, &frames_to_skip);

                /* skip this frame if we are behind */
                if(frames_to_skip > 0)
                {
                    uint32_t temp = 0;
                    msg_queue_receive(mlv_play_queue_fps, &temp, 50);

                    mlv_play_frames_skipped++;
                    block_xref_pos++;
                    continue;
                }
            }
        }
        else
        {
            /* if not, just keep the queue clean */
            mlv_play_flush_queue(mlv_play_queue_fps);
        }

        /* get the file and position of the next block */
        uint32_t in_file_num = xrefs[block_xref_pos].fileNumber;
        int64_t position = xrefs[block_xref_pos].frameOffset;
        
        /* select file and seek to the right position */
        FILE *in_file = chunk_files[in_file_num];
        
        /* use the common header structure to get file size */
        /* MLP4d: read a whole VIDF header with the block header (one seek and one read less per frame) */
        union { mlv_hdr_t hdr; mlv_vidf_hdr_t vidf; } hb;
        mlv_hdr_t buf;
        int have_vidf = 0;
        
        mlp_stats.blk_t0 = get_us_clock();
        FIO_SeekSkipFile(in_file, position, SEEK_SET);
        if(FIO_ReadFile(in_file, &hb, sizeof(hb)) == sizeof(hb))
        {
            buf = hb.hdr;
            have_vidf = !memcmp(buf.blockType, "VIDF", 4);
        }
        else
        {
            FIO_SeekSkipFile(in_file, position, SEEK_SET);
            if(FIO_ReadFile(in_file, &buf, sizeof(mlv_hdr_t)) != sizeof(mlv_hdr_t))
            {
                bmp_printf(FONT_MED, 30, 190, "File ends prematurely during block header");
                beep();
                msleep(1000);
                break;
            }
        }
        if (!have_vidf)
        {
            FIO_SeekSkipFile(in_file, position, SEEK_SET);
        }
        
        /* special case: if first block read, reset frame count as all MLVI blocks frame count will get accumulated */
        if(block_xref_pos == 0)
        {
            frame_count = 0;
        }
        
        /* file header */
        if(!memcmp(buf.blockType, "MLVI", 4))
        {
            mlv_file_hdr_t file_hdr;
            uint32_t hdr_size = MIN(sizeof(mlv_file_hdr_t), buf.blockSize);

            /* read the whole header block, but limit size to either our local type size or the written block size */
            if(FIO_ReadFile(in_file, &file_hdr, hdr_size) != (int32_t)hdr_size)
            {
                bmp_printf(FONT_MED, 30, 190, "File ends prematurely during MLVI");
                beep();
                msleep(1000);
                break;
            }

            frame_count += file_hdr.videoFrameCount;
            
            /* is this the first file? */
            if(file_hdr.fileNum == 0)
            {
                memcpy(&main_header, &file_hdr, sizeof(mlv_file_hdr_t));
            }
            else
            {
                /* no, its another chunk */
                if(main_header.fileGuid != file_hdr.fileGuid)
                {
                    bmp_printf(FONT_MED, 30, 190, "Error: GUID within the file chunks mismatch!");
                    beep();
                    msleep(1000);
                    break;
                }
            }
        }
        else if(!memcmp(buf.blockType, "LENS", 4))
        {
            if(FIO_ReadFile(in_file, &lens_block, sizeof(mlv_lens_hdr_t)) != sizeof(mlv_lens_hdr_t))
            {
                bmp_printf(FONT_MED, 30, 190, "File ends prematurely during LENS");
                beep();
                msleep(1000);
                break;
            }
        }
        else if(!memcmp(buf.blockType, "RTCI", 4))
        {
            if(FIO_ReadFile(in_file, &rtci_block, sizeof(mlv_rtci_hdr_t)) != sizeof(mlv_rtci_hdr_t))
            {
                bmp_printf(FONT_MED, 30, 190, "File ends prematurely during RTCI");
                beep();
                msleep(1000);
                break;
            }
        }
        else if(!memcmp(buf.blockType, "RAWI", 4))
        {
            if(FIO_ReadFile(in_file, &rawi_block, sizeof(mlv_rawi_hdr_t)) != sizeof(mlv_rawi_hdr_t))
            {
                bmp_printf(FONT_MED, 30, 190, "File ends prematurely during RAWI");
                beep();
                msleep(1000);
                break;
            }
            
            frame_size = rawi_block.xRes * rawi_block.yRes * rawi_block.raw_info.bits_per_pixel / 8;
            bits_per_pixel = rawi_block.raw_info.bits_per_pixel;
        }
        else if(!memcmp(buf.blockType, "RAWC", 4))
        {
            /* MLP: binning/skipping, so anamorphic or line-skipped clips get the right shape */
            mlv_rawc_hdr_t rawc_block;
            if(FIO_ReadFile(in_file, &rawc_block, sizeof(mlv_rawc_hdr_t)) == sizeof(mlv_rawc_hdr_t))
            {
                int ax = rawc_block.binning_x + rawc_block.skipping_x;
                int ay = rawc_block.binning_y + rawc_block.skipping_y;
                if (ax >= 1 && ay >= 1 && ax <= 8 && ay <= 8)
                {
                    mlp_aspect_x = ax;
                    mlp_aspect_y = ay;
                }
            }
        }
        else if(!memcmp(buf.blockType, "WAVI", 4))
        {
            if(FIO_ReadFile(in_file, &wavi_block, sizeof(mlv_wavi_hdr_t)) != sizeof(mlv_wavi_hdr_t))
            {
                bmp_printf(FONT_MED, 30, 190, "File ends prematurely during WAVI");
                beep();
                msleep(1000);
                break;
            }
            /* MLP11: the clip has sound */
            if (!mlpa.clip) mlpa_clip_open(filename, xrefs, block_xref->entryCount, &wavi_block);
        }
        else if(!memcmp(buf.blockType, "AUDF", 4))
        {
            /* ToDo: new sound system calls here as soon its merged into unified */
        }
        else if(!memcmp(buf.blockType, "VIDF", 4))
        {
            mlv_vidf_hdr_t vidf_block = hb.vidf;
            
            if(!have_vidf && FIO_ReadFile(in_file, &vidf_block, sizeof(mlv_vidf_hdr_t)) != sizeof(mlv_vidf_hdr_t))
            {
                bmp_printf(FONT_MED, 30, 190, "File ends prematurely during VIDF");
                beep();
                msleep(1000);
                break;
            }
        
            frame_buf_t *buffer = NULL;
            
            /* now get a buffer from the queue */
            uint64_t mlp_t_wait = get_us_clock();
            mlp_stats.hdr_us += (uint32_t)(mlp_t_wait - mlp_stats.blk_t0);
            int mlp_got = 0;
            while (!(mlp_got = !msg_queue_receive(mlv_play_queue_empty, &buffer, 100)) && !mlv_play_should_stop()
                   && !mlv_play_seek_frame && !mlv_play_seek_req);
            mlp_stats.wait_us += mlp_us_since(mlp_t_wait);

            /* MLP9d: paused (all buffers held): a seek must not wait for a free buffer */
            if (!mlp_got && !mlv_play_should_stop())
            {
                continue;
            }

            if (mlv_play_should_stop())
            {
                /* if we also got a buffer, play nicely and give it back */
                if(buffer)
                {
                    msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
                }
                break;
            }
            
            uint64_t mlp_t_read = get_us_clock();

            /* LJ92: Canon's decoder may write 16 bits per pixel (MLP hw16), so make room for that */
            uint32_t alloc_size = frame_size * 16 / 14;
            if ((main_header.videoClass & MLV_VIDEO_CLASS_FLAG_LJ92) && !mlp_force_p14)
            {
                alloc_size = MAX(alloc_size, (uint32_t) rawi_block.xRes * rawi_block.yRes * 2);
            }

            /* check if the queued buffer has the correct size */
            if(buffer->frameSize != frame_size || buffer->allocSize < alloc_size)
            {
                /* the first few queued don't have anything allocated, so don't free */
                if(buffer->frameBuffer)
                {
                    fio_free(buffer->frameBuffer);
                }
                
                buffer->frameSize = frame_size;
                buffer->allocSize = alloc_size;
                buffer->frameBuffer = fio_malloc(alloc_size + 0x1000);

                /* MLP: not enough memory for 16-bit decoder output? use the old size and 14-bit output for this file */
                if (!buffer->frameBuffer && alloc_size > frame_size * 16 / 14)
                {
                    alloc_size = frame_size * 16 / 14;
                    buffer->allocSize = alloc_size;
                    buffer->frameBuffer = fio_malloc(alloc_size + 0x1000);
                    mlp_force_p14 = 1;
                }
                buffer->frameBufferAligned = (void *) (((uint32_t)buffer->frameBuffer + 0x1000) & ~0xFFF);
            }

            if(!buffer->frameBuffer)
            {
                bmp_printf(FONT_MED, 30, 400, "allocation failed (%d KB)", (alloc_size + 0x1000) / 1024);
                beep();
                msleep(1000);
                break;
            }
            
            int32_t read_size = MIN(frame_size, vidf_block.blockSize - (sizeof(mlv_vidf_hdr_t) + vidf_block.frameSpace));
            void *read_buffer = buffer->frameBufferAligned;
            
            /* when we have LJ92 compressed video, read into a different buffer, decompressor will store it in the other one */
            if(main_header.videoClass & MLV_VIDEO_CLASS_FLAG_LJ92)
            {
                /* none allocated yet? do so */
                if(!mlv_play_decomp_buf)
                {
                    int mem_size = (buffer->frameSize + 0x1000) & ~0xFFF;
                    
                    /* keep in mind the address must be aligned, alloc a few k more */
                    mlv_play_decomp_buf = fio_malloc(mem_size + 0x1000);
                    if(!mlv_play_decomp_buf)
                    {
                        bmp_printf(FONT_MED, 20, 100, "failed to alloc mlv_play_decomp_buf");
                        msleep(10000);
                        mlpa_clip_close();
                        return;
                    }
                    
                    mlv_play_decomp_suite = CreateMemorySuite(mlv_play_decomp_buf, mem_size, 0);
                    if(!mlv_play_decomp_suite)
                    {
                        bmp_printf(FONT_MED, 20, 100, "(failed inSuite)");
                        msleep(10000);
                        mlpa_clip_close();
                        return;
                    }
                }
                
                /* reading into this one */
                read_buffer = mlv_play_decomp_buf;

                /* MLP6: second buffer and decoder task (otherwise decode here, as before) */
                if (!mlp_async && !mlp_decomp_buf2 && mlv_play_engine)
                {
                    int mem_size = (buffer->frameSize + 0x1000) & ~0xFFF;
                    mlp_decomp_buf2 = fio_malloc(mem_size + 0x1000);
                    if (mlp_decomp_buf2) mlp_decomp_suite2 = CreateMemorySuite(mlp_decomp_buf2, mem_size, 0);
                    if (mlp_decomp_suite2 && mlp_dec_start()) mlp_async = 1;
                }
                if (mlp_async)
                {
                    /* wait until the decoder is done with this slot's previous frame */
                    int waited = 0;
                    while (take_semaphore(mlp_dec_slot_sem[mlp_slot], 100) && !mlv_play_should_stop() && ++waited < 30);
                    if (waited >= 30)
                    {
                        /* MLP6b: the decoder stopped working: end this clip, decode in the reader from now on */
                        mlp_dec_broken = 1;
                        msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
                        break;
                    }
                    if (mlv_play_should_stop())
                    {
                        give_semaphore(mlp_dec_slot_sem[mlp_slot]);
                        msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
                        break;
                    }
                    read_buffer = mlp_slot ? mlp_decomp_buf2 : mlv_play_decomp_buf;
                }
            }
            
            /* safety check to make sure the format matches, but allow the saved block to be larger (some dummy data at the end of frame is allowed) */
            if((uint32_t)read_size > buffer->frameSize)
            {
                bmp_printf(FONT_MED, 30, 400, "ERROR 0x%X 0x%X 0x%X 0x%X 0x%X", read_size, frame_size, buffer->frameSize, vidf_block.frameSpace, vidf_block.blockSize);
                beep();
                msleep(10000);
                break;
            } 
            
            /* skip frame space */
            FIO_SeekSkipFile(in_file, position + sizeof(mlv_vidf_hdr_t) + vidf_block.frameSpace, SEEK_SET);

            /* finally read the raw data */
            if(FIO_ReadFile(in_file, read_buffer, read_size) != (int32_t)read_size)
            {
                if (mlp_async && (main_header.videoClass & MLV_VIDEO_CLASS_FLAG_LJ92)) give_semaphore(mlp_dec_slot_sem[mlp_slot]);
                bmp_printf(FONT_MED, 30, 190, "File ends prematurely during VIDF raw data");
                beep();
                msleep(1000);
                break;
            }

            {
                uint32_t dt = mlp_us_since(mlp_t_read);
                mlp_stats.last_read = dt;
                mlp_stats.read_us += dt;
                mlp_stats.read_max = MAX(mlp_stats.read_max, dt);
                mlp_stats.read_bytes += read_size;
                mlp_stats.frames_read++;
                mlp_stats.xres = rawi_block.xRes;
                mlp_stats.yres = rawi_block.yRes;
                mlp_stats.bpp = rawi_block.raw_info.bits_per_pixel;
                mlp_stats.lj92 = (main_header.videoClass & MLV_VIDEO_CLASS_FLAG_LJ92) ? 1 : 0;
                mlp_stats.out_bpp = mlp_stats.bpp;
            }
        
            /* update dimensions */
            buffer->xRes = rawi_block.xRes;
            buffer->yRes = rawi_block.yRes;
            buffer->frameNo = vidf_block.frameNumber;
            buffer->frameTotal = frame_count;
            buffer->fps1000 = main_header.sourceFpsDenom ? (uint32_t)((uint64_t) main_header.sourceFpsNom * 1000 / main_header.sourceFpsDenom) : 0;
            buffer->seekGen = mlv_play_seek_gen;
            buffer->aspectX = mlp_aspect_x;
            buffer->aspectY = mlp_aspect_y;
            buffer->bitDepth = rawi_block.raw_info.bits_per_pixel;
            buffer->blackLevel = rawi_block.raw_info.black_level;
            buffer->whiteLevel = rawi_block.raw_info.white_level;

            if(main_header.videoClass & MLV_VIDEO_CLASS_FLAG_LJ92)
            {
                /* hw16: the decoder unpacks to 16 bits per pixel in hardware, the renderer reads plain words */
                int output_bpp = (raw_twk_available() || (mlv_play_hw16 && !mlp_force_p14)) ? 16 : 14;
                /* MLP4e: 14-bit LJ92 for the engine: let the decoder write 14-bit packed, the engine reads it in place */
                /* (not for reduced white level clips: those need the level LUT of the 16-bit path, MLP4f) */
                if (mlv_play_engine && mlpe.ok >= 0 && rawi_block.raw_info.bits_per_pixel == 14 && !raw_twk_available()
                    && (!mlpe_needs_gain(rawi_block.raw_info.black_level, rawi_block.raw_info.white_level)
                        || mlpe_hw_gain_ready(rawi_block.raw_info.black_level, rawi_block.raw_info.white_level)))
                {
                    output_bpp = 14;
                }
                if (mlp_async)
                {
                    struct mlp_dec_job *j = &mlp_dec_jobs[mlp_slot];
                    j->buffer = buffer;
                    j->suite = mlp_slot ? mlp_decomp_suite2 : mlv_play_decomp_suite;
                    j->slot = mlp_slot;
                    j->out_bpp = output_bpp;
                    j->xres = rawi_block.xRes;
                    j->yres = rawi_block.yRes;
                    j->bpp_in = rawi_block.raw_info.bits_per_pixel;
                    j->black = rawi_block.raw_info.black_level;
                    j->white = rawi_block.raw_info.white_level;
                }
                else
                {
                uint64_t mlp_t_dec = get_us_clock();
                /* MLP5b: not while the engine job runs (shared C0F37xxx block) */
                int hw_locked = mlp_hw_sem && take_semaphore(mlp_hw_sem, 1000) == 0;
                int r = lossless_decompress_raw(
                    mlv_play_decomp_suite, buffer->frameBufferAligned,
                    rawi_block.xRes, rawi_block.yRes, 
                    output_bpp
                );
                if (hw_locked) give_semaphore(mlp_hw_sem);
                uint32_t mlp_dt_dec = mlp_us_since(mlp_t_dec);
                mlp_stats.last_decode = mlp_dt_dec;
                mlp_stats.decode_us += mlp_dt_dec;
                mlp_stats.decode_max = MAX(mlp_stats.decode_max, mlp_dt_dec);
                mlp_stats.out_bpp = output_bpp;

                if (r == -1)
                {
                    bmp_printf(FONT_MED, 20, 300, "(no decompression on this model)");
                }

                /* when we have lossless data, we decompressed it already to 16 bpp for raw_twk */
                if (output_bpp == 16)
                {
                    /* also raise black and white levels */
                    buffer->blackLevel = rawi_block.raw_info.black_level << (16 - rawi_block.raw_info.bits_per_pixel);
                    buffer->whiteLevel = rawi_block.raw_info.white_level << (16 - rawi_block.raw_info.bits_per_pixel);
                    buffer->bitDepth = 16;
                }
                }
            }
            
            if((main_header.videoClass & 0x0F) != MLV_VIDEO_CLASS_RAW)
            {
                bmp_printf(FONT_MED, 20, 300, "(format not supported)");
            }
            else
            {
                /* fill strings to display */
                snprintf(buffer->messages.topLeft, SCREEN_MSG_LEN, "");
                snprintf(buffer->messages.topRight, SCREEN_MSG_LEN, "");
                snprintf(buffer->messages.botRight, SCREEN_MSG_LEN, "");

                if(lens_block.timestamp)
                {
                    char *focusMode;
                    
                    if((lens_block.autofocusMode & 0x0F) != AF_MODE_MANUAL_FOCUS)
                    {
                        focusMode = "AF";
                    }
                    else
                    {
                        focusMode = "MF";
                    }
                    
                    /* MLP9: shorter, for the new info panel */
                    snprintf(buffer->messages.botRight, SCREEN_MSG_LEN, "%s   %dmm   %s", lens_block.lensName, lens_block.focalLength, focusMode);
                }
                    
                if(rtci_block.timestamp)
                {
                    snprintf(buffer->messages.topRight, SCREEN_MSG_LEN, "%02d.%02d.%04d  %02d:%02d", rtci_block.tm_mday, rtci_block.tm_mon + 1, 1900 + rtci_block.tm_year, rtci_block.tm_hour, rtci_block.tm_min);
                }
                
                {
                    /* MLP9 info panel: name / date, then format / lens */
                    const char *base = strrchr(filename, '/');
                    snprintf(buffer->messages.topLeft, SCREEN_MSG_LEN, "%s", base ? base + 1 : filename);
                    char *dot = strrchr(buffer->messages.topLeft, '.');
                    if (dot) *dot = 0;
                    uint32_t fps100 = main_header.sourceFpsDenom ? (uint32_t)((uint64_t) main_header.sourceFpsNom * 100 / main_header.sourceFpsDenom) : 0;
                    snprintf(buffer->messages.botLeft, SCREEN_MSG_LEN, "%dx%d   %d-bit%s   %d.%02d fps", rawi_block.xRes, rawi_block.yRes,
                             rawi_block.raw_info.bits_per_pixel, (main_header.videoClass & MLV_VIDEO_CLASS_FLAG_LJ92) ? " lossless" : "",
                             fps100 / 100, fps100 % 100);
                }
                
                
                if (mlv_play_exact_fps || (mlv_play_sound && mlpa.clip && mlpa_phase == 2))
                {
                    if (!fps_timer_started)
                    {
                        mlv_play_start_fps_timer(main_header.sourceFpsNom, main_header.sourceFpsDenom);
                        fps_timer_started = 1;
                    }
                    
                    if (fps_timer_started)
                    {
                        /* wait till it is time to render; MLP10e: not while paused (no ticks
                         * then since MLP10c: the first frame of a clip opened paused never came) */
                        uint32_t temp = 0;
                        while(msg_queue_receive(mlv_play_queue_fps, &temp, 50))
                        {
                            if(mlv_play_should_stop() || mlv_play_paused)
                            {
                                break;
                            }
                        }
                    }
                }
                
                /* MLP6: LJ92 frames go to the decoder task, which passes them on to rendering */
                if (mlp_async && (main_header.videoClass & MLV_VIDEO_CLASS_FLAG_LJ92))
                {
                    msg_queue_post(mlp_dec_queue, mlp_slot + 1);
                    mlp_slot ^= 1;
                    block_xref_pos++;
                    continue;
                }

                /* queue frame buffer for rendering, retry if queue is full (happens in pause or for slow rendering) */
                uint64_t mlp_t_post = get_us_clock();
                while(1)
                {
                    if(msg_queue_post(mlv_play_queue_render, (uint32_t) buffer))
                    {
                        /* in case we could not pass the buffer and stop is requested, gibe back buffer here also */
                        if(mlv_play_should_stop())
                        {
                            msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
                        }
                        else
                        {
                            msleep(10);
                        }
                    }
                    else
                    {
                        break;
                    }
                }
                mlp_stats.post_us += mlp_us_since(mlp_t_post);
            }
        }
        block_xref_pos++;
    }
    
    if(fps_timer_started)
    {
        mlv_play_stop_fps_timer();
    }
    /* MLP6: let the decoder finish (and hand on or give back) its frames first */
    if (mlp_async)
    {
        mlp_dec_stop();
        for (int i = 0; i < 2; i++)
        {
            /* slots are free once the task ended; reset them for the next file */
            while (!take_semaphore(mlp_dec_slot_sem[i], 1));
            give_semaphore(mlp_dec_slot_sem[i]);
        }
    }
    if (mlp_decomp_suite2) { DeleteMemorySuite(mlp_decomp_suite2); mlp_decomp_suite2 = NULL; }
    if (mlp_decomp_buf2) { fio_free(mlp_decomp_buf2); mlp_decomp_buf2 = NULL; }

    mlpa_clip_close();
    mlp_stats_log(filename);
    free(block_xref);
    
    /* free decompression stuff if needed */
    if(mlv_play_decomp_buf)
    {
        free(mlv_play_decomp_buf);
        mlv_play_decomp_buf = NULL;
    }
    
    if(mlv_play_decomp_suite)
    {
        DeleteMemorySuite(mlv_play_decomp_suite);
        mlv_play_decomp_suite = NULL;
    }
}

static void mlv_play_raw(char *filename, FILE **chunk_files, uint32_t chunk_count)
{
    uint32_t fps_timer_started = 0;
    uint32_t chunk_num = 0;
    
    /* read footer information and update global variables, will seek automatically */
    if(chunk_count < 1 || !mlv_play_is_raw(chunk_files[chunk_count-1]))
    {
        bmp_printf(FONT_LARGE, 30, 100, "Invalid RAW:", filename);
        bmp_printf(FONT_MED, 40, 100 + font_large.height + 1, filename);
        return;
    }
    mlv_play_read_footer(chunk_files[chunk_count-1]);
    
    /* update OSD */
    msg_queue_post(mlv_play_queue_osd, (uint32_t) 0);
    
    int i = 0;
    while(1)
    {
        /* after playback is finished, return to beginning and put into pause */
        if (i == frame_count - 1)
        {
            /* reset counters */
            i = 0;
            chunk_num = 0;

            /* reset file pointers */
            for(uint32_t j = 0; j < chunk_count; j++)
            {
                FIO_SeekSkipFile(chunk_files[j], 0, SEEK_SET);
            }

            /* miscellaneous cleanup */
            mlv_play_flush_queue(mlv_play_queue_fps);
            mlv_play_info = (mlv_play_info == 1 ? 2 : mlv_play_info);

            mlv_play_paused = 1;
        }

        /* check if we are too slow */
        if(mlv_play_exact_fps)
        {
            uint32_t frames_to_skip = 0;
            msg_queue_count(mlv_play_queue_fps, &frames_to_skip);

            /* skip frame if we should play at exact fps and we already should be one frame farther */
            if(frames_to_skip > 0)
            {
                uint32_t temp = 0;
                msg_queue_receive(mlv_play_queue_fps, &temp, 50);

                int64_t here = FIO_SeekSkipFile(chunk_files[chunk_num], 0, SEEK_CUR);
                int64_t end  = FIO_SeekSkipFile(chunk_files[chunk_num], 0, SEEK_END);
                int64_t next = here + frame_size;
                if (next >= end)
                {
                    chunk_num++;
                    if (chunk_num < chunk_count)
                    {
                        FIO_SeekSkipFile(chunk_files[chunk_num], next - end, SEEK_SET);
                    }
                    else
                    {
                        break;
                    }
                }
                else
                {
                    FIO_SeekSkipFile(chunk_files[chunk_num], next, SEEK_SET);
                }

                mlv_play_frames_skipped++;
                i++;
                continue;
            }
        }
        else
        {
            /* if not, just keep the queue clean */
            mlv_play_flush_queue(mlv_play_queue_fps);
        }

        /* there are various reasons why this read/play task should get stopped */
        if(mlv_play_should_stop())
        {
            break;
        }
        
        frame_buf_t *buffer = NULL;
        
        /* A paused RAW clip still needs its first frame on screen. */
        while(i != 0 && mlv_play_paused && !mlv_play_should_stop())
        {
            msleep(100);
        }
        
        /* now get a buffer from the queue */
        while (msg_queue_receive(mlv_play_queue_empty, &buffer, 100) && !mlv_play_should_stop());
        
        if (mlv_play_should_stop())
        {
            break;
        }
        
        /* check if the queued buffer has the correct size */
        if((int32_t)buffer->frameSize != frame_size)
        {
            /* the first few queued dont have anything allocated, so dont free */
            if(buffer->frameBuffer)
            {
                free(buffer->frameBuffer);
            }
            
            buffer->frameSize = frame_size;
            buffer->frameBuffer = fio_malloc(buffer->frameSize);
        }

        if(!buffer->frameBuffer)
        {
            bmp_printf(FONT_MED, 30, 400, "allocation failed");
            beep();
            msleep(1000);
            break;
        }
        
        int32_t r = FIO_ReadFile(chunk_files[chunk_num], buffer->frameBuffer, frame_size);
        
        /* reading failed */
        if(r < 0)
        {
            bmp_printf(FONT_MED, 30, 400, "reading failed");
            beep();
            msleep(1000);
            break;
        }
        
        /* end of chunk reached */
        if (r != frame_size)
        {
            /* no more chunks to play */
            if((chunk_num + 1) >= chunk_count)
            {
                break;
            }
            
            /* read remaining block from next chunk */
            chunk_num++;
            int remain = frame_size - r;
            r = FIO_ReadFile(chunk_files[chunk_num], (void*)((uint32_t)buffer->frameBuffer + r), remain);
            
            /* it doesnt have enough data. thats enough errors... */
            if(r != remain)
            {
                bmp_printf(FONT_MED, 30, 400, "reading failed again");
                beep();
                msleep(1000);
                break;
            }
        }

        /* fill strings to display */
        snprintf(buffer->messages.topLeft, SCREEN_MSG_LEN, "");
        snprintf(buffer->messages.topRight, SCREEN_MSG_LEN, "");
            
        snprintf(buffer->messages.botLeft, SCREEN_MSG_LEN, "%s: %dx%d", filename, res_x, res_y);
        snprintf(buffer->messages.botRight, SCREEN_MSG_LEN, "%d/%d",  i+1, frame_count-1);
        
        
        /* update dimensions */
        buffer->xRes = res_x;
        buffer->yRes = res_y;
        buffer->seekGen = mlv_play_seek_gen;
        buffer->frameNo = i;
        buffer->frameTotal = frame_count - 1;
        buffer->fps1000 = fps1000;
        buffer->aspectX = 1;
        buffer->aspectY = 1;
        buffer->bitDepth = 14;
        buffer->blackLevel = raw_info.black_level;
        buffer->whiteLevel = raw_info.white_level;
        
        if (mlv_play_exact_fps)
        {
            if (!fps_timer_started)
            {
                mlv_play_start_fps_timer(fps1000, 1000);
                fps_timer_started = 1;
            }

            if (fps_timer_started)
            {
                /* wait till it is time to render */
                uint32_t temp = 0;
                while(msg_queue_receive(mlv_play_queue_fps, &temp, 50))
                {
                    if(mlv_play_should_stop() || mlv_play_paused)
                    {
                        break;
                    }
                }
            }
        }

        /* requeue frame buffer for rendering */
        msg_queue_post(mlv_play_queue_render, (uint32_t) buffer);

        i++;
    }

    if(fps_timer_started)
    {
        mlv_play_stop_fps_timer();
    }
}

static void mlv_play(char *filename, FILE **chunk_files, uint32_t chunk_count)
{
    mlv_play_stopfile = 0;
    /* MLP10b: a frame of the previous clip held while paused is let go, and
     * the paused view shows this clip's first frame with its info */
    mlv_play_seek_gen++;
    if (mlv_play_paused && mlv_play_info == 1) mlv_play_info = 2;
    
    if(mlv_play_is_mlv(chunk_files[0]))
    {
        mlv_play_mlv(filename, chunk_files, chunk_count);
    }
    else
    {
        mlv_play_raw(filename, chunk_files, chunk_count);
    }
}

/* MLP: a finished .MLV with exactly one video frame is a silent picture (photo) */
static int mlv_playlist_is_photo(const char *path)
{
    FILE *f = FIO_OpenFile(path, O_RDONLY | O_SYNC);
    if (!f)
    {
        return 0;
    }
    mlv_file_hdr_t header;
    int read = FIO_ReadFile(f, &header, sizeof(header));
    FIO_CloseFile(f);
    return read == sizeof(header)
        && !strncmp((char *) header.fileMagic, "MLVI", 4)
        && header.videoFrameCount == 1;
}

static void mlv_playlist_build_path(char *directory)
{
    struct fio_file *file = alloc_fio_file();
    struct fio_dirent *dirent = NULL;

    dirent = FIO_FindFirstEx(directory, file);
    if(IS_ERROR(dirent))
    {
        free(file);
        return;
    }
    
    char *full_path = malloc(MAX_PATH);

    do
    {
        struct file_info file_info = convert_fio_file_info(file);
        if(file_info.name[0] == '.')
        {
            continue;
        }

        snprintf(full_path, MAX_PATH, "%s%s", directory, file_info.name);
        
        /* do not recurse here, but enqueue next directory */
        if(file_info.mode & ATTR_DIRECTORY)
        {
            strcat(full_path, "/");
            
            msg_queue_post(mlv_playlist_scan_queue, (uint32_t) strdup(full_path));
        }
        else
        {
            char *suffix = &file_info.name[strlen(file_info.name) - 3];
            
            /* MLP: full-res silent pictures are single-frame .MLV files; they are photos, not videos */
            if(!strcmp("MLV", suffix) && mlv_playlist_is_photo(full_path))
            {
                continue;
            }

            if(!strcmp("RAW", suffix) || !strcmp("MLV", suffix))
            {
                playlist_entry_t *entry = malloc(sizeof(playlist_entry_t));
                
                strncpy(entry->fullPath, full_path, sizeof(entry->fullPath));
                entry->fileSize = file_info.size;
                entry->timestamp = file_info.timestamp;
                
                /* update playlist */
                msg_queue_post(mlv_playlist_queue, (uint32_t) entry);
            }
        }
    }
    while(FIO_FindNextEx(dirent, file) == 0);
    free(file);
    
    FIO_FindClose(dirent);
    free(full_path);
}

static void mlv_playlist_free()
{
    /* clear the playlist */
    mlv_playlist_entries = 0;
    if(mlv_playlist)
    {
        free(mlv_playlist);
    }
    mlv_playlist = NULL;
    
    /* clear items in queues */
    void *entry = NULL;
    while(!msg_queue_receive(mlv_playlist_queue, &entry, 50))
    {
        free(entry);
    }
    while(!msg_queue_receive(mlv_playlist_scan_queue, &entry, 50))
    {
        free(entry);
    }
}

static void mlv_playlist_build(uint32_t priv)
{
    playlist_entry_t *entry = NULL;
    
    /* clear the playlist */
    mlv_playlist_free();
    
    /* set up initial directories to scan. try to not recurse, but use scan and result queues */
    msg_queue_post(mlv_playlist_scan_queue, (uint32_t) strdup("A:/"));
    msg_queue_post(mlv_playlist_scan_queue, (uint32_t) strdup("B:/"));
    
    char *directory = NULL;
    while(!msg_queue_receive(mlv_playlist_scan_queue, &directory, 50))
    {
        mlv_playlist_build_path(directory);
        free(directory);
    }
    
    /* pre-allocate the number of enqueued playlist items */
    uint32_t msg_count = 0;
    msg_queue_count(mlv_playlist_queue, &msg_count);
    playlist_entry_t *playlist = malloc(msg_count * sizeof(playlist_entry_t));
    
    /* add all items */
    while(!msg_queue_receive(mlv_playlist_queue, &entry, 50))
    {
        playlist[mlv_playlist_entries++] = *entry;
        free(entry);
    }
    
    mlv_playlist = playlist;
}

static int32_t mlv_playlist_find(playlist_entry_t current)
{
    for(uint32_t pos = 0; pos < mlv_playlist_entries; pos++)
    {
        if(!strcmp(current.fullPath, mlv_playlist[pos].fullPath))
        {
            return pos;
        }
    }
    
    return -1;
}

static void mlv_playlist_delete(playlist_entry_t current)
{
    int32_t pos = mlv_playlist_find(current);
    
    if(pos >= 0)
    {
        uint32_t remaining = mlv_playlist_entries - pos - 1;
        memcpy(&mlv_playlist[pos], &mlv_playlist[pos+1], remaining * sizeof(playlist_entry_t));
        mlv_playlist_entries--;
    }
}

static playlist_entry_t mlv_playlist_next(playlist_entry_t current)
{
    playlist_entry_t ret;
    
    strcpy(ret.fullPath, "");
    
    int32_t pos = mlv_playlist_find(current);
    
    if(pos >= 0 && (uint32_t)(pos + 1) < mlv_playlist_entries)
    {
        ret = mlv_playlist[pos + 1];
    }
    
    return ret;
}

static playlist_entry_t mlv_playlist_prev(playlist_entry_t current)
{
    playlist_entry_t ret;
    
    strcpy(ret.fullPath, "");
    
    int32_t pos = mlv_playlist_find(current);
    
    if(pos > 0)
    {
        ret = mlv_playlist[pos - 1];
    }
    
    return ret;
}

static void mlv_play_leave_playback()
{
    mlv_play_render_abort = 1;
    
    while(mlv_play_rendering)
    {
        info_led_blink(1, 100, 100);
    }
    
    /* clean up buffers - free memories and all buffers */
    while(1)
    {
        frame_buf_t *buffer = NULL;
        
        if(msg_queue_receive(mlv_play_queue_render, &buffer, 50) && msg_queue_receive(mlv_play_queue_empty, &buffer, 50))
        {
            break;
        }
        
        /* free allocated buffers */
        if(buffer->frameBuffer)
        {
            fio_free(buffer->frameBuffer);
        }
        
        free(buffer);
    }
    

    mlpu_thumbs_free();
    vram_clear_lv();
    exit_play_qr_mode();
}

static void mlv_play_enter_playback(int start_paused)
{
    /* prepare display */
    NotifyBoxHide();
    enter_play_mode();
    
    /* render task is slave and controlled via these variables */
    mlv_play_render_abort = 0;
    /* Set the initial state before either playback task can consume it. */
    mlv_play_paused = start_paused;
    mlv_play_flush_queue(mlv_play_queue_fps);
    mlv_play_rendering = 1;
    /* MLP4g: render below the reader (0x1e). The reader only needs the CPU to start each card read
     * (then DMA runs), so it starts the next read before a frame is rendered: reading and
     * rendering overlap instead of taking turns. */
    task_create("mlv_play_render", 0x1f, 0x4000, mlv_play_render_task, NULL);
    task_create("mlv_play_osd_task", 0x15, 0x4000, mlpu_osd_task, 0);

    
    mlv_play_zoom = 0;
    mlv_play_zoom_x_pct = 0;
    mlv_play_zoom_y_pct = 0;
    raw_twk_set_zoom(mlv_play_zoom, mlv_play_zoom_x_pct, mlv_play_zoom_y_pct);
    
    /* queue a few buffers that are not allocated yet */
    for(int num = 0; num < 3; num++)
    {
        frame_buf_t *buffer = malloc(sizeof(frame_buf_t));
        if (buffer)
        {
            buffer->frameSize = 0;
            buffer->allocSize = 0;
            buffer->frameBuffer = NULL;
            
            msg_queue_post(mlv_play_queue_empty, (uint32_t) buffer);
        }
    }
    
    /* clear anything on screen */
    mlv_play_clear_screen();
}

static struct semaphore * mlv_play_sem = 0;

static void mlv_play_task(void *priv)
{
    /* we will later restore that value */
    int old_black_level = raw_info.black_level;
    int old_white_level = raw_info.white_level;
    int old_bits_per_pixel = raw_info.bits_per_pixel;
    
    if (take_semaphore(mlv_play_sem, 100))
    {
        NotifyBox(2000, "mlv_play already running");
        beep();
        return;
    }
    
    FILE **chunk_files = NULL;
    uint32_t chunk_count = 0;
    char *filename = (char *)priv;
    
    /* playback at last recorded file */
    if(!filename)
    {
        if(mlv_movie_filename && strlen(mlv_movie_filename))
        {
            filename = mlv_movie_filename;
        }
        else if(raw_movie_filename && strlen(raw_movie_filename))
        {
            filename = raw_movie_filename;
        }
    }

    /* The camera PLAY button opens the last clip without autoplay. */
    mlv_play_enter_playback(priv == NULL);

    /* create playlist */
    mlv_play_show_dlg(0, "Building playlist...");
    mlv_playlist_build(0);
    mlv_play_show_dlg(0, 0);
    
    if (filename)
    {
        uint32_t size = 0;
        /* is this file still available? if not, show dialog and return */
        
        if(FIO_GetFileSize(filename, &size))
        {
            char msg[50];
            snprintf(msg, sizeof(msg), "%s\nnot found", strrchr(filename, '/')+1);
            mlv_play_show_dlg(4000, msg);
            
            /* try to play the first file instead */
            filename = 0;
        }
        else
        {
            strcpy(mlv_play_current_filename, filename);
        }
    }

    /* if called with NULL, or the requested file was not found, play last file found when building playlist */
    if(!filename)
    {
        if(mlv_playlist_entries <= 0)
        {
            mlv_play_show_dlg(2000, "No videos found");
            goto cleanup;
        }
        
        strncpy(mlv_play_current_filename, mlv_playlist[mlv_playlist_entries-1].fullPath, sizeof(mlv_play_current_filename));
    }
    
    do
    {
        if(!strlen(mlv_play_current_filename))
        {
            goto cleanup;
        }
        
        strcpy(mlv_play_next_filename, "");
        
        /* open all chunks of that movie file */
        chunk_files = mlv_play_load_chunks(mlv_play_current_filename, &chunk_count);

        if(!chunk_files || !chunk_count)
        {
            bmp_printf(FONT_MED, 30, 190, "failed to load chunks");
            beep();
            msleep(1000);
            goto cleanup;
        }
        
        /* clear anything on screen */
        mlv_play_clear_screen();
        
        /* ok now start real playback routines */
        mlv_play(mlv_play_current_filename, chunk_files, chunk_count);
        mlv_play_close_chunks(chunk_files, chunk_count);
        
        /* all files closed, anything to delete? */
        mlv_play_delete_if_requested();

        /* MLP8: Grid button: choose the next clip from the thumbnails */
        if (mlv_play_grid_req)
        {
            mlv_play_grid_req = 0;
            mlv_play_stopfile = 0;
            char pick[MAX_PATH] = "";
            if (mlpu_grid_run(pick, sizeof(pick)))
            {
                strncpy(mlv_play_next_filename, pick, sizeof(mlv_play_next_filename));
            }
            else if (!mlv_play_render_abort && gui_state == GUISTATE_PLAYMENU && strlen(mlv_play_current_filename))
            {
                /* MLP9b: the grid could not open: keep playing instead of leaving the player */
                strncpy(mlv_play_next_filename, mlv_play_current_filename, sizeof(mlv_play_next_filename));
            }
            else
            {
                mlv_play_render_abort = 1;
                break;
            }
        }
        
        /* playback finished. wait until... hmm.. something happens */
        while(!strlen(mlv_play_next_filename) && !mlv_play_should_stop())
        {
            msleep(100);
        }

        /* anything more to delete? */
        mlv_play_delete_if_requested();

        strncpy(mlv_play_current_filename, mlv_play_next_filename, sizeof(mlv_play_next_filename));

        /* stop file request was handled, if there was any */
        mlv_play_stopfile = 0;

    } while(!mlv_play_should_stop());
    
cleanup:
    mlv_playlist_free();
    mlv_play_leave_playback();
    mlv_play_delete_requested = 0;
    mlv_play_osd_delete_selected = 0;
    give_semaphore(mlv_play_sem);
    
    /* undo black and white level change */
    raw_info.black_level = old_black_level;
    raw_info.white_level = old_white_level;
    raw_info.bits_per_pixel = old_bits_per_pixel;
}


void mlv_play_file(char *filename)
{
    gui_stop_menu();
    
    task_create("mlv_play_task", 0x1e, 0x4000, mlv_play_task, (void*)filename);
}

FILETYPE_HANDLER(mlv_play_filehandler)
{
    /* there is no header and clean interface yet */
    switch(cmd)
    {
        case FILEMAN_CMD_INFO:
        {
            FILE* f = FIO_OpenFile( filename, O_RDONLY | O_SYNC );
            if (!f)
            {
                return 0;
            }
            
            if(mlv_play_is_mlv(f))
            {
                strcpy(data, "A MLV v2.0 Video");
            }
            else if(mlv_play_is_raw(f))
            {
                strcpy(data, "A RAW Video");
            }
            else
            {
                strcpy(data, "Invalid RAW video format");
            }
            return 1;
        }
        
        case FILEMAN_CMD_VIEW_OUTSIDE_MENU:
        {
            mlv_play_file(filename);
            return 1;
        }
    }
    
    return 0; /* command not handled */
}

static unsigned int mlv_play_keypress_cbr(unsigned int key)
{
    if (mlv_play_rendering)
    {
        switch(key)
        {
            case MODULE_KEY_UNPRESS_SET:
            {
                return 0;
            }

            case MODULE_KEY_PLAY:
                mlv_play_render_abort = 1;
                return 0;

            case MODULE_KEY_PRESS_SET:
            case MODULE_KEY_WHEEL_UP:
            case MODULE_KEY_WHEEL_DOWN:
            case MODULE_KEY_WHEEL_LEFT:
            case MODULE_KEY_WHEEL_RIGHT:
            case MODULE_KEY_JOY_CENTER:
            case MODULE_KEY_PRESS_UP:
            case MODULE_KEY_PRESS_UP_RIGHT:
            case MODULE_KEY_PRESS_UP_LEFT:
            case MODULE_KEY_PRESS_RIGHT:
            case MODULE_KEY_PRESS_LEFT:
            case MODULE_KEY_PRESS_DOWN_RIGHT:
            case MODULE_KEY_PRESS_DOWN_LEFT:
            case MODULE_KEY_PRESS_DOWN:
            case MODULE_KEY_UNPRESS_UDLR:
            case MODULE_KEY_INFO:
            case MODULE_KEY_Q:
            case MODULE_KEY_PICSTYLE:
            case MODULE_KEY_PRESS_DP:
            case MODULE_KEY_UNPRESS_DP:
            case MODULE_KEY_RATE:
            case MODULE_KEY_TRASH:
            case MODULE_KEY_MENU:
            case MODULE_KEY_PRESS_ZOOMIN:
            case MODULE_KEY_TOUCH_1_FINGER:
            case MODULE_KEY_UNTOUCH_1_FINGER:
            {
                msg_queue_post(mlv_play_queue_osd, (uint32_t) key);
                return 0;
            }

            /* MLP8: other touch events: not handled, but they must not end playback */
            case MODULE_KEY_TOUCH_2_FINGER:
            case MODULE_KEY_UNTOUCH_2_FINGER:
            {
                return 0;
            }

            /* ignore zero keycodes. pass through or not? */
            case 0:
            {
                return 0;
            }
            
            /* any other key aborts playback */
            default:
            {
                /*
                int loops = 0;
                while(loops < 50)
                {
                    bmp_printf(FONT_MED, 30, 400, "key 0x%02X not handled, exiting", key);
                    loops++;
                }
                */
                mlv_play_render_abort = 1;
                return 0;
            }
        }
    }
    else if(raw_video_enabled || mlv_video_enabled)
    {
        if (!is_movie_mode())
            return 1;

        if (!liveview_display_idle())
            return 1;
        
        if (RECORDING)
            return 1;
        
        switch(key)
        {
            case MODULE_KEY_PLAY:
            {
                task_create("mlv_play_task", 0x1e, 0x4000, mlv_play_task, NULL);
                return 0;
            }
        }
        
    }
    
    return 1;
}

static unsigned int mlv_play_init()
{
    /* setup log file */
    mlv_play_trace_ctx = trace_start("mlv_play", "mlv_play.log");
    trace_set_flushrate(mlv_play_trace_ctx, 500);
    trace_format(mlv_play_trace_ctx, TRACE_FMT_TIME_REL | TRACE_FMT_COMMENT, ' ');
    
    /* setup queues for frame buffers */
    mlv_play_queue_empty = (struct msg_queue *) msg_queue_create("mlv_play_queue_empty", 10);
    mlv_play_queue_render = (struct msg_queue *) msg_queue_create("mlv_play_queue_render", 10);
    mlv_play_queue_osd = (struct msg_queue *) msg_queue_create("mlv_play_queue_osd", 10);
    mlv_play_queue_fps = (struct msg_queue *) msg_queue_create("mlv_play_queue_fps", 100);
    
    mlv_playlist_queue = (struct msg_queue *) msg_queue_create("mlv_playlist_queue", 500);
    mlv_playlist_scan_queue = (struct msg_queue *) msg_queue_create("mlv_playlist_scan_queue", 500);
    
    fileman_register_type("RAW", "RAW Video", mlv_play_filehandler);
    fileman_register_type("MLV", "MLV Video", mlv_play_filehandler);
    
    mlv_play_sem = create_named_semaphore("mlv_play_running", SEM_CREATE_UNLOCKED);
    mlp_hw_sem = create_named_semaphore("mlp_hw", SEM_CREATE_UNLOCKED);
    
    return 0;
}

static unsigned int mlv_play_deinit()
{
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(mlv_play_init)
    MODULE_DEINIT(mlv_play_deinit)
MODULE_INFO_END()

MODULE_CBRS_START()
    MODULE_CBR(CBR_KEYPRESS, mlv_play_keypress_cbr, 0)
MODULE_CBRS_END()

MODULE_PROPHANDLERS_START()
MODULE_PROPHANDLERS_END()

MODULE_CONFIGS_START()
    MODULE_CONFIG(mlv_play_quality)
    MODULE_CONFIG(mlv_play_exact_fps)
    MODULE_CONFIG(mlv_play_sound)
    MODULE_CONFIG(mlv_play_volume)
    MODULE_CONFIG(mlv_play_hw16)
    MODULE_CONFIG(mlv_play_engine)
    MODULE_CONFIG(mlv_play_hw_resize)
    MODULE_CONFIG(mlv_play_dbuf)
    MODULE_CONFIG(mlv_play_fullscreen)
    MODULE_CONFIG(mlv_play_stats)
MODULE_CONFIGS_END()
