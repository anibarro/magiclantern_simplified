#include <dryos.h>
#include <module.h>
#include <config.h>
#include <menu.h>
#include <beep.h>
#include <property.h>
#include <patch.h>
#include <bmp.h>
#include <lvinfo.h>
#include <powersave.h>
#include <raw.h>
#include <fps.h>
#include <shoot.h>
#include "crop_chain_1100d.h"

#undef CROP_DEBUG

#ifdef CROP_DEBUG
#define dbg_printf(fmt,...) { printf(fmt, ## __VA_ARGS__); }
#else
#define dbg_printf(fmt,...) {}
#endif

static int is_5D3 = 0;
static int is_6D = 0;
static int is_EOSM = 0;
static int is_basic = 0;
static int is_1100D = 0;

static CONFIG_INT("crop.preset", crop_preset_index, 0);
static CONFIG_INT("crop.shutter_range", shutter_range, 0);
/* 1100D x5 modes: step timer B for the exact rate (T3-M49) */
static CONFIG_INT("crop.x5_exact", x5_exact, 1);

enum crop_preset {
    CROP_PRESET_OFF = 0,
    CROP_PRESET_3X,
    CROP_PRESET_3X_TALL,
    CROP_PRESET_3K,
    CROP_PRESET_4K_HFPS,
    CROP_PRESET_UHD,
    CROP_PRESET_FULLRES_LV,
    CROP_PRESET_3x3_1X,
    CROP_PRESET_3x3_1X_48p,
    CROP_PRESET_1x3,
    CROP_PRESET_3x1,
    CROP_PRESET_40_FPS,
    CROP_PRESET_CENTER_Z,
    CROP_PRESET_1100D_X5_FPS,
    CROP_PRESET_1100D_X5_WIDE,
    NUM_CROP_PRESETS
};

/* presets are not enabled right away (we need to go to play mode and back)
 * so we keep two variables: what's selected in menu and what's actually used.
 * note: the menu choices are camera-dependent */
static enum crop_preset crop_preset = 0;

/* must be assigned in crop_rec_init */
static enum crop_preset * crop_presets = 0;

/* current menu selection (*/
#define CROP_PRESET_MENU crop_presets[crop_preset_index]

/* menu choices for 5D3 */
static enum crop_preset crop_presets_5d3[] = {
    CROP_PRESET_OFF,
    CROP_PRESET_3X,
    CROP_PRESET_3X_TALL,
    CROP_PRESET_3x3_1X,
    CROP_PRESET_3x3_1X_48p,
    CROP_PRESET_3K,
    CROP_PRESET_UHD,
    CROP_PRESET_4K_HFPS,
    CROP_PRESET_CENTER_Z,
    CROP_PRESET_FULLRES_LV,
  //CROP_PRESET_1x3,
  //CROP_PRESET_3x1,
  //CROP_PRESET_40_FPS,
};

static const char * crop_choices_5d3[] = {
    "OFF",
    "1920 1:1",
    "1920 1:1 tall",
    "1920 50/60 3x3",
    "1080p45/1040p48 3x3",
    "3K 1:1",
    "UHD 1:1",
    "4K 1:1 half-fps",
    "3.5K 1:1 centered x5",
    "Full-res LiveView",
  //"1x3 binning",
  //"3x1 binning",      /* doesn't work well */
  //"40 fps",
};

static const char crop_choices_help_5d3[] =
    "Change 1080p and 720p movie modes into crop modes (select one)";

static const char crop_choices_help2_5d3[] =
    "\n"
    "1:1 sensor readout (square raw pixels, 3x crop, good preview in 1080p)\n"
    "1:1 crop, higher vertical resolution (1920x1920 @ 24p, cropped preview)\n"
    "1920x960 @ 50p, 1920x800 @ 60p (3x3 binning, cropped preview)\n"
    "1920x1080 @ 45p, 1920x1040 @ 48p, 3x3 binning (50/60 FPS in Canon menu)\n"
    "1:1 3K crop (3072x1920 @ 24p, square raw pixels, preview broken)\n"
    "1:1 4K UHD crop (3840x1600 @ 24p, square raw pixels, preview broken)\n"
    "1:1 4K crop (4096x3072 @ 12.5 fps, half frame rate, preview broken)\n"
    "1:1 readout in x5 zoom mode (centered raw, high res, cropped preview)\n"
    "Full resolution LiveView (5796x3870 @ 7.4 fps, 5784x3864, preview broken)\n"
    "1x3 binning: read all lines, bin every 3 columns (extreme anamorphic)\n"
    "3x1 binning: bin every 3 lines, read all columns (extreme anamorphic)\n"
    "FPS override test\n";

/* menu choices for cameras that only have the basic 3x3 crop_rec option */
static enum crop_preset crop_presets_basic[] = {
    CROP_PRESET_OFF,
    CROP_PRESET_3x3_1X,
};

static const char * crop_choices_basic[] = {
    "OFF",
    "3x3 720p",
};

static const char crop_choices_help_basic[] =
    "Change 1080p and 720p movie modes into crop modes (one choice)";

static const char crop_choices_help2_basic[] =
    "3x3 binning in 720p (square pixels in RAW, vertical crop)";


/* menu choices for 1100D: 1:1 modes in x5 zoom (prototype, T3-M48) */
static enum crop_preset crop_presets_1100d[] = {
    CROP_PRESET_OFF,
    CROP_PRESET_1100D_X5_FPS,
    CROP_PRESET_1100D_X5_WIDE,
};

static const char * crop_choices_1100d[] = {
    "OFF",
    "x5 at movie FPS",
    "x5 wide",
};

static const char crop_choices_help_1100d[] =
    "1:1 modes in x5 zoom, at the frame rate of Canon's movie mode.";

static const char crop_choices_help2_1100d[] =
    "\n"
    "x5 at movie FPS: Canon's x5, 2160x716, at 25 or 29.97 fps\n"
    "x5 wide: 2536x716, for 25 fps (PAL)\n";


/* camera-specific parameters */
static uint32_t CMOS_WRITE      = 0;
static uint32_t MEM_CMOS_WRITE  = 0;
static uint32_t ADTG_WRITE      = 0;
static uint32_t MEM_ADTG_WRITE  = 0;
static uint32_t ENGIO_WRITE     = 0;
static uint32_t MEM_ENGIO_WRITE = 0;

/* video modes */
/* note: zoom mode is identified by checking registers directly */

static int is_1080p()
{
    /* note: on 5D2 and 5D3 (maybe also 6D, not sure),
     * sensor configuration in photo mode is identical to 1080p.
     * other cameras may be different */
    return !is_movie_mode() || video_mode_resolution == 0;
}

static int is_720p()
{
    if (is_EOSM)
    {
        if (lv_dispsize == 1 && !RECORDING_H264)
        {
            return 1;
        }
    }

    return is_movie_mode() && video_mode_resolution == 1;
}

static int is_supported_mode()
{
    if (!lv) return 0;

    switch (crop_preset)
    {
        /* note: zoom check is also covered by check_cmos_vidmode */
        /* (we need to apply CMOS settings before PROP_LV_DISPSIZE fires) */
        case CROP_PRESET_CENTER_Z:
            return 1;

        case CROP_PRESET_1100D_X5_FPS:
        case CROP_PRESET_1100D_X5_WIDE:
            return is_movie_mode();

        default:
            return is_1080p() || is_720p();
    }
}

static int32_t  target_yres = 0;
static int32_t  delta_adtg0 = 0;
static int32_t  delta_adtg1 = 0;
static int32_t  delta_head3 = 0;
static int32_t  delta_head4 = 0;
static uint32_t cmos1_lo = 0, cmos1_hi = 0;
static uint32_t cmos2 = 0;

/* helper to allow indexing various properties of Canon's video modes */
static inline int get_video_mode_index()
{
    if (lv_dispsize > 1)
    {
        return 5;
    }

    return
        (video_mode_fps == 24) ?  0 :
        (video_mode_fps == 25) ?  1 :
        (video_mode_fps == 30) ?  2 :
        (video_mode_fps == 50) ?  3 :
     /* (video_mode_fps == 60) */ 4 ;
}

/* optical black area sizes */
/* not sure how to adjust them from registers, so... hardcode them here */
static inline void FAST calc_skip_offsets(int * p_skip_left, int * p_skip_right, int * p_skip_top, int * p_skip_bottom)
{
    /* start from LiveView values */
    int skip_left       = 146;
    int skip_right      = 2;
    int skip_top        = 28;
    int skip_bottom     = 0;

    switch (crop_preset)
    {
        case CROP_PRESET_FULLRES_LV:
            /* photo mode values */
            skip_left       = 138;
            skip_right      = 2;
            skip_top        = 60;   /* fixme: this is different, why? */
            break;

        case CROP_PRESET_3K:
        case CROP_PRESET_UHD:
        case CROP_PRESET_4K_HFPS:
            skip_right      = 0;    /* required for 3840 - tight fit */
            /* fall-through */
        
        case CROP_PRESET_3X_TALL:
            skip_top        = 30;
            break;

        case CROP_PRESET_3X:
        case CROP_PRESET_1x3:
            skip_top        = 60;
            break;

        case CROP_PRESET_3x3_1X:
        case CROP_PRESET_3x3_1X_48p:
            if (is_720p()) skip_top = 0;
            break;
        default:
            break;
    }

    if (p_skip_left)   *p_skip_left    = skip_left;
    if (p_skip_right)  *p_skip_right   = skip_right;
    if (p_skip_top)    *p_skip_top     = skip_top;
    if (p_skip_bottom) *p_skip_bottom  = skip_bottom;
}

/* to be in sync with 0xC0F06800 */
static int get_top_bar_adjustment()
{
    switch (crop_preset)
    {
        case CROP_PRESET_FULLRES_LV:
            return 0;                   /* 0x10018: photo mode value, unchanged */
        case CROP_PRESET_3x3_1X:
        case CROP_PRESET_3x3_1X_48p:
            if (is_720p()) return 28;   /* 0x1D0017 from 0x10017 */
            /* fall through */
        default:
            return 30;                  /* 0x1F0017 from 0x10017 */
    }
}

/* Vertical resolution from current unmodified video mode */
/* (active area only, as seen by mlv_lite) */
static inline int get_default_yres()
{
    return 
        (video_mode_fps <= 30) ? 1290 : 672;
}

/* skip_top from unmodified video mode (raw.c, LiveView skip offsets) */
static inline int get_default_skip_top()
{
    return 
        (video_mode_fps <= 30) ? 28 : 20;
}

/* max resolution for each video mode (trial and error) */
/* it's usually possible to push the numbers a few pixels further,
 * at the risk of corrupted frames */
static int max_resolutions[NUM_CROP_PRESETS][6] = {
                                /*   24p   25p   30p   50p   60p   x5 */
    [CROP_PRESET_3X_TALL]       = { 1920, 1728, 1536,  960,  800, 1320 },
    [CROP_PRESET_3x3_1X]        = { 1290, 1290, 1290,  960,  800, 1320 },
    [CROP_PRESET_3x3_1X_48p]    = { 1290, 1290, 1290, 1080, 1040, 1320 }, /* 1080p45/48 */
    [CROP_PRESET_3K]            = { 1920, 1728, 1504,  760,  680, 1320 },
    [CROP_PRESET_UHD]           = { 1536, 1472, 1120,  640,  540, 1320 },
    [CROP_PRESET_4K_HFPS]       = { 3072, 3072, 2500, 1440, 1200, 1320 },
    [CROP_PRESET_FULLRES_LV]    = { 3870, 3870, 3870, 3870, 3870, 1320 },
};

/* 5D3 vertical resolution increments over default configuration */
/* note that first scanline may be moved down by 30 px (see reg_override_top_bar) */
static inline int FAST calc_yres_delta()
{
    int desired_yres = (target_yres) ? target_yres
        : max_resolutions[crop_preset][get_video_mode_index()];

    if (desired_yres)
    {
        /* user override */
        int skip_top;
        calc_skip_offsets(0, 0, &skip_top, 0);
        int default_yres = get_default_yres();
        int default_skip_top = get_default_skip_top();
        int top_adj = get_top_bar_adjustment();
        return desired_yres - default_yres + skip_top - default_skip_top + top_adj;
    }

    ASSERT(0);
    return 0;
}

#define YRES_DELTA calc_yres_delta()


static int cmos_vidmode_ok = 0;

/* return value:
 *  1: registers checked and appear OK (1080p/720p video mode)
 *  0: registers checked and they are not OK (other video mode)
 * -1: registers not checked
 */
static int FAST check_cmos_vidmode(uint16_t* data_buf)
{
    int ok = 1;
    int found = 1;
    while (*data_buf != 0xFFFF)
    {
        int reg = (*data_buf) >> 12;
        int value = (*data_buf) & 0xFFF;
        
        if (is_5D3)
        {
            if (reg == 1)
            {
                found = 1;

                switch (crop_preset)
                {
                    case CROP_PRESET_CENTER_Z:
                    {
                        /* detecting the zoom mode is tricky;
                         * let's just exclude 1080p and 720p for now ... */
                        if (value == 0x800 ||
                            value == 0xBC2)
                        {
                            ok = 0;
                        }
                        break;
                    }

                    default:
                    {
                        if (value != 0x800 &&   /* not 1080p? */
                            value != 0xBC2)     /* not 720p? */
                        {
                            ok = 0;
                        }
                        break;
                    }
                }
            }
        }
        
        if (is_basic && !is_6D)
        {
            if (reg == 7)
            {
                found = 1;
                /* prevent running in 600D hack crop mode */
                if (value != 0x800) 
                {
                    ok = 0;
                }
            }
        }
        
        data_buf++;
    }
    
    if (found) return ok;
    
    return -1;
}

/* pack two 6-bit values into a 12-bit one */
#define PACK12(lo,hi) ((((lo) & 0x3F) | ((hi) << 6)) & 0xFFF)

/* pack two 16-bit values into a 32-bit one */
#define PACK32(lo,hi) (((uint32_t)(lo) & 0xFFFF) | ((uint32_t)(hi) << 16))

/* pack two 16-bit values into a 32-bit one */
#define PACK32(lo,hi) (((uint32_t)(lo) & 0xFFFF) | ((uint32_t)(hi) << 16))

static void FAST cmos_hook(uint32_t* regs, uint32_t* stack, uint32_t pc)
{
    /* make sure we are in 1080p/720p mode */
    if (!is_supported_mode())
    {
        /* looks like checking properties works fine for detecting
         * changes in video mode, but not for detecting the zoom change */
        return;
    }
    
    /* also check CMOS registers; in zoom mode, we get different values
     * and this check is instant (no delays).
     * 
     * on 5D3, the 640x480 acts like 1080p during standby,
     * so properties are our only option for that one.
     */
     
    uint16_t* data_buf = (uint16_t*) regs[0];
    int ret = check_cmos_vidmode(data_buf);
    
    if (ret >= 0)
    {
        cmos_vidmode_ok = ret;
    }
    
    if (ret != 1)
    {
        return;
    }

    int cmos_new[10] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    
    if (is_5D3)
    {
        switch (crop_preset)
        {
            /* 1:1 (3x) */
            case CROP_PRESET_3X:
                /* start/stop scanning line, very large increments */
                /* note: these are two values, 6 bit each, trial and error */
                cmos_new[1] = (is_720p())
                    ? PACK12(13,10)     /* 720p,  almost centered */
                    : PACK12(11,11);    /* 1080p, almost centered */
                
                cmos_new[2] = 0x10E;    /* read every column, centered crop */
                cmos_new[6] = 0x170;    /* pink highlights without this */
                break;
            
            case CROP_PRESET_3X_TALL:
                cmos_new[1] =           /* vertical centering (trial and error) */
                    (video_mode_fps == 24) ? PACK12(8,13)  :
                    (video_mode_fps == 25) ? PACK12(8,12)  :
                    (video_mode_fps == 30) ? PACK12(9,11)  :
                    (video_mode_fps == 50) ? PACK12(12,10) :
                    (video_mode_fps == 60) ? PACK12(13,10) :
                                             (uint32_t) -1 ;
                cmos_new[2] = 0x10E;    /* horizontal centering (trial and error) */
                cmos_new[6] = 0x170;    /* pink highlights without this */
                break;

            /* 3x3 binning in 720p */
            /* 1080p it's already 3x3, don't change it */
            case CROP_PRESET_3x3_1X:
            case CROP_PRESET_3x3_1X_48p:
                if (is_720p())
                {
                    /* start/stop scanning line, very large increments */
                    cmos_new[1] =
                        (crop_preset == CROP_PRESET_3x3_1X_48p) ? PACK12(3,15) :
                        (video_mode_fps == 50)                  ? PACK12(4,14) :
                        (video_mode_fps == 60)                  ? PACK12(6,14) :
                                                                 (uint32_t) -1 ;
                    cmos_new[6] = 0x370;    /* pink highlights without this */
                }
                break;

            case CROP_PRESET_3K:
                cmos_new[1] =           /* vertical centering (trial and error) */
                    (video_mode_fps == 24) ? PACK12(8,12)  :
                    (video_mode_fps == 25) ? PACK12(8,12)  :
                    (video_mode_fps == 30) ? PACK12(9,11)  :
                    (video_mode_fps == 50) ? PACK12(13,10) :
                    (video_mode_fps == 60) ? PACK12(14,10) :    /* 13,10 has better centering, but overflows */
                                             (uint32_t) -1 ;
                cmos_new[2] = 0x0BE;    /* horizontal centering (trial and error) */
                cmos_new[6] = 0x170;    /* pink highlights without this */
                break;

            case CROP_PRESET_UHD:
                cmos_new[1] =
                    (video_mode_fps == 24) ? PACK12(4,9)  :
                    (video_mode_fps == 25) ? PACK12(4,9)  :
                    (video_mode_fps == 30) ? PACK12(5,8)  :
                    (video_mode_fps == 50) ? PACK12(12,9) :
                    (video_mode_fps == 60) ? PACK12(13,9) :
                                            (uint32_t) -1 ;
                cmos_new[2] = 0x08E;    /* horizontal centering (trial and error) */
                cmos_new[6] = 0x170;    /* pink highlights without this */
                break;

            case CROP_PRESET_4K_HFPS:
                cmos_new[1] =
                    (video_mode_fps == 24) ? PACK12(4,15)  :
                    (video_mode_fps == 25) ? PACK12(4,15)  :
                    (video_mode_fps == 30) ? PACK12(6,14)  :
                    (video_mode_fps == 50) ? PACK12(10,11) :
                    (video_mode_fps == 60) ? PACK12(12,11) :
                                             (uint32_t) -1 ;
                cmos_new[2] = 0x07E;    /* horizontal centering (trial and error) */
                cmos_new[6] = 0x170;    /* pink highlights without this */
                break;

            case CROP_PRESET_FULLRES_LV:
                cmos_new[1] = 0x800;    /* from photo mode */
                cmos_new[2] = 0x00E;    /* 8 in photo mode; E enables shutter speed control from ADTG 805E */
                cmos_new[6] = 0x170;    /* pink highlights without this */
                break;

            /* 1x3 binning (read every line, bin every 3 columns) */
            case CROP_PRESET_1x3:
                /* start/stop scanning line, very large increments */
                cmos_new[1] = (is_720p())
                    ? PACK12(14,10)     /* 720p,  almost centered */
                    : PACK12(11,11);    /* 1080p, almost centered */
                
                cmos_new[6] = 0x170;    /* pink highlights without this */
                break;

            /* 3x1 binning (bin every 3 lines, read every column) */
            case CROP_PRESET_3x1:
                cmos_new[2] = 0x10E;    /* read every column, centered crop */
                break;

            /* raw buffer centered in zoom mode */
            case CROP_PRESET_CENTER_Z:
                cmos_new[1] = PACK12(9+2,42+1); /* vertical (first|last) */
                cmos_new[2] = 0x09E;            /* horizontal offset (mask 0xFF0) */
                break;
            default:
                break;
        }
    }

    if (is_basic)
    {
        switch (crop_preset)
        {
            case CROP_PRESET_3x3_1X:
                /* start/stop scanning line, very large increments */
                cmos_new[7] = (is_6D) ? PACK12(37,10) : PACK12(6,29);
                break;            
            default:
                break;
        }
    }

    /* menu overrides */
    if (cmos1_lo || cmos1_hi)
    {
        cmos_new[1] = PACK12(cmos1_lo,cmos1_hi);
    }

    if (cmos2)
    {
        cmos_new[2] = cmos2;
    }

    /* copy data into a buffer, to make the override temporary */
    /* that means: as soon as we stop executing the hooks, values are back to normal */
    static uint16_t copy[512];
    uint16_t* copy_end = &copy[COUNT(copy)];
    uint16_t* copy_ptr = copy;

    while (*data_buf != 0xFFFF)
    {
        *copy_ptr = *data_buf;

        int reg = (*data_buf) >> 12;
        if (cmos_new[reg] != -1)
        {
            *copy_ptr = (reg << 12) | cmos_new[reg];
            dbg_printf("CMOS[%x] = %x\n", reg, cmos_new[reg]);
        }

        data_buf++;
        copy_ptr++;
        if (copy_ptr > copy_end) while(1);
    }
    *copy_ptr = 0xFFFF;

    /* pass our modified register list to cmos_write */
    regs[0] = (uint32_t) copy;
}

static uint32_t nrzi_encode( uint32_t in_val )
{
    uint32_t out_val = 0;
    uint32_t old_bit = 0;
    for (int num = 0; num < 31; num++)
    {
        uint32_t bit = in_val & 1<<(30-num) ? 1 : 0;
        if (bit != old_bit)
            out_val |= (1 << (30-num));
        old_bit = bit;
    }
    return out_val;
}

static uint32_t nrzi_decode( uint32_t in_val )
{
    uint32_t val = 0;
    if (in_val & 0x8000)
        val |= 0x8000;
    for (int num = 0; num < 31; num++)
    {
        uint32_t old_bit = (val & 1<<(30-num+1)) >> 1;
        val |= old_bit ^ (in_val & 1<<(30-num));
    }
    return val;
}

static int FAST adtg_lookup(uint32_t* data_buf, int reg_needle)
{
    while(*data_buf != 0xFFFFFFFF)
    {
        int reg = (*data_buf) >> 16;
        if (reg == reg_needle)
        {
            return *(uint16_t*)data_buf;
        }
    }
    return -1;
}

/* from SENSOR_TIMING_TABLE (fps-engio.c) */
/* hardcoded for 5D3 */
const int default_timerA[] = { 0x1B8, 0x1E0, 0x1B8, 0x1E0, 0x1B8, 0x206 };
const int default_timerB[] = { 0x8E3, 0x7D0, 0x71C, 0x3E8, 0x38E, 0x614 };
const int default_fps_1k[] = { 23976, 25000, 29970, 50000, 59940, 29776 };

/* adapted from fps_override_shutter_blanking in fps-engio.c */
static int adjust_shutter_blanking(int old)
{
    /* sensor duty cycle: range 0 ... timer B */
    int current_blanking = nrzi_decode(old);

    int video_mode = get_video_mode_index();

    /* what value Canon firmware assumes for timer B? */
    int fps_timer_b_orig = default_timerB[video_mode];

    int current_exposure = fps_timer_b_orig - current_blanking;
    
    /* wrong assumptions? */
    if (current_exposure < 0)
    {
        return old;
    }

    int default_fps = default_fps_1k[video_mode];
    int current_fps = fps_get_current_x1000();

    dbg_printf("FPS %d->%d\n", default_fps, current_fps);

    float frame_duration_orig = 1000.0 / default_fps;
    float frame_duration_current = 1000.0 / current_fps;

    float orig_shutter = frame_duration_orig * current_exposure / fps_timer_b_orig;

    float new_shutter =
        (shutter_range == 0) ?
        ({
            /* original shutter speed from the altered video mode */
            orig_shutter;
        }) :
        ({
            /* map the available range of 1/4000...1/30 (24-30p) or 1/4000...1/60 (50-60p)
             * from minimum allowed (1/15000 with full-res LV) to 1/fps */
            int max_fps_shutter = (video_mode_fps <= 30) ? 33333 : 64000;
            int default_fps_adj = 1e9 / (1e9 / max_fps_shutter - 250);
            (orig_shutter - 250e-6) * default_fps_adj / current_fps;
        });

    /* what value is actually used for timer B? (possibly after our overrides) */
    int fps_timer_b = (shamem_read(0xC0F06014) & 0xFFFF) + 1;

    dbg_printf("Timer B %d->%d\n", fps_timer_b_orig, fps_timer_b);

    int new_exposure = new_shutter * fps_timer_b / frame_duration_current;
    int new_blanking = COERCE(fps_timer_b - new_exposure, 10, fps_timer_b - 2);

    dbg_printf("Exposure %d->%d (timer B units)\n", current_exposure, new_exposure);

#ifdef CROP_DEBUG
    float chk_shutter = frame_duration_current * new_exposure / fps_timer_b;
    dbg_printf("Shutter %d->%d us\n", (int)(orig_shutter*1e6), (int)(chk_shutter*1e6));
#endif

    dbg_printf("Blanking %d->%d\n", current_blanking, new_blanking);

    return nrzi_encode(new_blanking);
}

extern WEAK_FUNC(ret_0) void fps_override_shutter_blanking();

static void FAST adtg_hook(uint32_t* regs, uint32_t* stack, uint32_t pc)
{
    if (!is_supported_mode() || !cmos_vidmode_ok)
    {
        /* don't patch other video modes */
        return;
    }
    

    if (!is_720p())
    {
        if (crop_preset == CROP_PRESET_3x3_1X ||
            crop_preset == CROP_PRESET_3x3_1X_48p)
        {
            /* these presets only have effect in 720p mode */
            return;
        }
    }

    /* This hook is called from the DebugMsg's in adtg_write,
     * so if we change the register list address, it won't be able to override them.
     * Workaround: let's call it here. */
    fps_override_shutter_blanking();

    uint32_t cs = regs[0];
    uint32_t *data_buf = (uint32_t *) regs[1];
    int dst = cs & 0xF;
    
    /* copy data into a buffer, to make the override temporary */
    /* that means: as soon as we stop executing the hooks, values are back to normal */
    static uint32_t copy[512];
    uint32_t* copy_end = &copy[COUNT(copy)];
    uint32_t* copy_ptr = copy;
    
    struct adtg_new
    {
        int dst;
        int reg;
        int val;
    };
    
    /* expand this as required */
    struct adtg_new adtg_new[13] = {{0}};

    /* scan for shutter blanking and make both zoom and non-zoom value equal */
    /* (the values are different when using FPS override with ADTG shutter override) */
    /* (fixme: might be better to handle this in ML core?) */
    int shutter_blanking = 0;
    int adtg_blanking_reg = (lv_dispsize == 1) ? 0x8060 : 0x805E;
    for (uint32_t * buf = data_buf; *buf != 0xFFFFFFFF; buf++)
    {
        int reg = (*buf) >> 16;
        if (reg == adtg_blanking_reg)
        {
            int val = (*buf) & 0xFFFF;
            shutter_blanking = val;
        }
    }

    /* some modes may need adjustments to maintain exposure */
    if (shutter_blanking)
    {
        /* FIXME: remove this kind of hardcoded conditions */
        if ((crop_preset == CROP_PRESET_CENTER_Z && lv_dispsize != 1) ||
            (crop_preset != CROP_PRESET_CENTER_Z && lv_dispsize == 1))
        {
            shutter_blanking = adjust_shutter_blanking(shutter_blanking);
        }
    }

    /* should probably be made generic */
    if (is_5D3)
    {
        /* all modes may want to override shutter speed */
        /* ADTG[0x8060]: shutter blanking for 3x3 mode  */
        /* ADTG[0x805E]: shutter blanking for zoom mode  */
        adtg_new[0] = (struct adtg_new) {6, 0x8060, shutter_blanking};
        adtg_new[1] = (struct adtg_new) {6, 0x805E, shutter_blanking};
    }

    /* hopefully generic; to be tested later */
    if (1)
    {
        switch (crop_preset)
        {
            /* all 1:1 modes (3x, 3K, 4K...) */
            case CROP_PRESET_3X:
            case CROP_PRESET_3X_TALL:
            case CROP_PRESET_3K:
            case CROP_PRESET_UHD:
            case CROP_PRESET_4K_HFPS:
            case CROP_PRESET_FULLRES_LV:
                /* ADTG2/4[0x8000] = 5 (set in one call) */
                /* ADTG2[0x8806] = 0x6088 on 5D3 (artifacts without it) */
                adtg_new[2] = (struct adtg_new) {6, 0x8000, 5};
                if (is_5D3) {
                    /* this register is model-specific */
                    adtg_new[3] = (struct adtg_new) {2, 0x8806, 0x6088};
                }
                break;

            /* 3x3 binning in 720p (in 1080p it's already 3x3) */
            case CROP_PRESET_3x3_1X:
            case CROP_PRESET_3x3_1X_48p:
                /* ADTG2/4[0x800C] = 2: vertical binning factor = 3 */
                adtg_new[2] = (struct adtg_new) {6, 0x800C, 2};
                break;

            /* 1x3 binning (read every line, bin every 3 columns) */
            case CROP_PRESET_1x3:
                /* ADTG2/4[0x800C] = 0: read every line */
                adtg_new[2] = (struct adtg_new) {6, 0x800C, 0};
                break;

            /* 3x1 binning (bin every 3 lines, read every column) */
            /* doesn't work well, figure out why */
            case CROP_PRESET_3x1:
                /* ADTG2/4[0x800C] = 2: vertical binning factor = 3 */
                /* ADTG2[0x8806] = 0x6088 on 5D3 (artifacts worse without it) */
                adtg_new[2] = (struct adtg_new) {6, 0x800C, 2};
                if (is_5D3) {
                    /* this register is model-specific */
                    adtg_new[3] = (struct adtg_new) {2, 0x8806, 0x6088};
                }
                break;
            default:
                break;
        }

        /* PowerSaveTiming & ReadOutTiming registers */
        /* these need changing in all modes with higher vertical resolution */
        switch (crop_preset)
        {
            case CROP_PRESET_3X_TALL:
            case CROP_PRESET_3x3_1X:
            case CROP_PRESET_3x3_1X_48p:
            case CROP_PRESET_3K:
            case CROP_PRESET_UHD:
            case CROP_PRESET_4K_HFPS:
            case CROP_PRESET_FULLRES_LV:
            case CROP_PRESET_40_FPS:
            {
                /* assuming FPS timer B was overridden before this */
                int fps_timer_b = (shamem_read(0xC0F06014) & 0xFFFF) + 1;
                int readout_end = shamem_read(0xC0F06804) >> 16;    /* fixme: D5 only */

                /* PowerSaveTiming registers */
                /* after readout is finished, we can turn off the sensor until the next frame */
                /* we could also set these to 0; it will work, but the sensor will run a bit hotter */
                /* to be tested to find out exactly how much */
                adtg_new[4]  = (struct adtg_new) {6, 0x8172, nrzi_encode(readout_end + 1) }; /* PowerSaveTiming ON (6D/700D) */
                adtg_new[5]  = (struct adtg_new) {6, 0x8178, nrzi_encode(readout_end + 1) }; /* PowerSaveTiming ON (5D3/6D/700D) */
                adtg_new[6]  = (struct adtg_new) {6, 0x8196, nrzi_encode(readout_end + 1) }; /* PowerSaveTiming ON (5D3) */

                adtg_new[7]  = (struct adtg_new) {6, 0x8173, nrzi_encode(fps_timer_b - 1) }; /* PowerSaveTiming OFF (6D/700D) */
                adtg_new[8]  = (struct adtg_new) {6, 0x8179, nrzi_encode(fps_timer_b - 1) }; /* PowerSaveTiming OFF (5D3/6D/700D) */
                adtg_new[9]  = (struct adtg_new) {6, 0x8197, nrzi_encode(fps_timer_b - 1) }; /* PowerSaveTiming OFF (5D3) */

                adtg_new[10] = (struct adtg_new) {6, 0x82B6, nrzi_encode(readout_end - 1) }; /* PowerSaveTiming ON? (700D); 2 units below the "ON" timing from above */

                /* ReadOutTiming registers */
                /* these shouldn't be 0, as they affect the image */
                adtg_new[11] = (struct adtg_new) {6, 0x82F8, nrzi_encode(readout_end + 1) }; /* ReadOutTiming */
                adtg_new[12] = (struct adtg_new) {6, 0x82F9, nrzi_encode(fps_timer_b - 1) }; /* ReadOutTiming end? */
                break;
            }
            default:
                break;
        }
    }

    while(*data_buf != 0xFFFFFFFF)
    {
        *copy_ptr = *data_buf;
        int reg = (*data_buf) >> 16;
        for (int i = 0; i < COUNT(adtg_new); i++)
        {
            if ((reg == adtg_new[i].reg) && (dst & adtg_new[i].dst))
            {
                int new_value = adtg_new[i].val;
                dbg_printf("ADTG%x[%x] = %x\n", dst, reg, new_value);
                *(uint16_t*)copy_ptr = new_value;

                if (reg == 0x805E || reg == 0x8060)
                {
                    /* also override in original data structure */
                    /* to be picked up on the screen indicators */
                    *(uint16_t*)data_buf = new_value;
                }
            }
        }
        data_buf++;
        copy_ptr++;
        if (copy_ptr >= copy_end) while(1);
    }
    *copy_ptr = 0xFFFFFFFF;
    
    /* pass our modified register list to adtg_write */
    regs[1] = (uint32_t) copy;
}

/* this is used to cover the black bar at the top of the image in 1:1 modes */
/* (used in most other presets) */
static inline uint32_t reg_override_top_bar(uint32_t reg, uint32_t old_val)
{
    switch (reg)
    {
        /* raw start line/column */
        /* move start line down by 30 pixels */
        /* not sure where this offset comes from */
        case 0xC0F06800:
            return 0x1F0017;
    }

    return 0;
}

/* these are required for increasing vertical resolution */
/* (used in most other presets) */
static inline uint32_t reg_override_HEAD34(uint32_t reg, uint32_t old_val)
{
    switch (reg)
    {
        /* HEAD3 timer */
        case 0xC0F0713C:
            return old_val + YRES_DELTA + delta_head3;

        /* HEAD4 timer */
        case 0xC0F07150:
            return old_val + YRES_DELTA + delta_head4;
    }

    return 0;
}

static inline uint32_t reg_override_common(uint32_t reg, uint32_t old_val)
{
    uint32_t a = reg_override_top_bar(reg, old_val);
    if (a) return a;

    uint32_t b = reg_override_HEAD34(reg, old_val);
    if (b) return b;

    return 0;
}

static inline uint32_t reg_override_fps(uint32_t reg, uint32_t timerA, uint32_t timerB, uint32_t old_val)
{
    /* hardware register requires timer-1 */
    timerA--;
    timerB--;

    /* only override FPS registers if the old value is what we expect
     * otherwise we may be in some different video mode for a short time
     * this race condition is enough to lock up LiveView in some cases
     * e.g. 5D3 3x3 50/60p when going from photo mode to video mode
     */

    switch (reg)
    {
        case 0xC0F06824:
        case 0xC0F06828:
        case 0xC0F0682C:
        case 0xC0F06830:
        case 0xC0F06010:
        {
            uint32_t expected = default_timerA[get_video_mode_index()] - 1;

            if (old_val == expected)
            {
                return timerA;
            }

            break;
        }
        
        case 0xC0F06008:
        case 0xC0F0600C:
        {
            uint32_t expected = default_timerA[get_video_mode_index()] - 1;
            expected |= (expected << 16);

            if (old_val == expected)
            {
                return timerA | (timerA << 16);
            }

            break;
        }

        case 0xC0F06014:
        {
            uint32_t expected = default_timerB[get_video_mode_index()] - 1;

            if (old_val == expected)
            {
                return timerB;
            }

            break;
        }
    }

    return 0;
}

static inline uint32_t reg_override_3X_tall(uint32_t reg, uint32_t old_val)
{
    /* change FPS timers to increase vertical resolution */
    if (video_mode_fps >= 50)
    {
        int timerA = 400;

        int timerB =
            (video_mode_fps == 50) ? 1200 :
            (video_mode_fps == 60) ? 1001 :
                                       -1 ;

        int a = reg_override_fps(reg, timerA, timerB, old_val);
        if (a) return a;
    }

    /* fine-tuning head timers appears to help
     * pushing the resolution a tiny bit further */
    int head_adj =
        (video_mode_fps == 50) ? -30 :
        (video_mode_fps == 60) ? -20 :
                                   0 ;

    switch (reg)
    {
        /* raw resolution (end line/column) */
        case 0xC0F06804:
            return old_val + (YRES_DELTA << 16);

        /* HEAD3 timer */
        case 0xC0F0713C:
            return old_val + YRES_DELTA + delta_head3 + head_adj;

        /* HEAD4 timer */
        case 0xC0F07150:
            return old_val + YRES_DELTA + delta_head4 + head_adj;
    }

    return reg_override_common(reg, old_val);
}

static inline uint32_t reg_override_3x3_tall(uint32_t reg, uint32_t old_val)
{
    if (!is_720p())
    {
        /* 1080p not patched in 3x3 */
        return 0;
    }

    /* change FPS timers to increase vertical resolution */
    if (video_mode_fps >= 50)
    {
        int timerA = 400;

        int timerB =
            (video_mode_fps == 50) ? 1200 :
            (video_mode_fps == 60) ? 1001 :
                                       -1 ;

        int a = reg_override_fps(reg, timerA, timerB, old_val);
        if (a) return a;
    }

    /* fine-tuning head timers appears to help
     * pushing the resolution a tiny bit further */
    int head_adj =
        (video_mode_fps == 50) ? -10 :
        (video_mode_fps == 60) ? -20 :
                                   0 ;

    switch (reg)
    {
        /* for some reason, top bar disappears with the common overrides */
        /* very tight fit - every pixel counts here */
        case 0xC0F06800:
            return 0x1D0017;

        /* raw resolution (end line/column) */
        case 0xC0F06804:
            return old_val + (YRES_DELTA << 16);

        /* HEAD3 timer */
        case 0xC0F0713C:
            return old_val + YRES_DELTA + delta_head3 + head_adj;

        /* HEAD4 timer */
        case 0xC0F07150:
            return old_val + YRES_DELTA + delta_head4 + head_adj;
    }

    return reg_override_common(reg, old_val);
}

static inline uint32_t reg_override_3x3_48p(uint32_t reg, uint32_t old_val)
{
    if (!is_720p())
    {
        /* 1080p not patched in 3x3 */
        return 0;
    }

    /* change FPS timers to increase vertical resolution */
    if (video_mode_fps >= 50)
    {
        int timerA =
            (video_mode_fps == 50) ? 401 :
            (video_mode_fps == 60) ? 400 :
                                      -1 ;
        int timerB =
            (video_mode_fps == 50) ? 1330 : /* 45p */
            (video_mode_fps == 60) ? 1250 : /* 48p */
                                       -1 ;

        int a = reg_override_fps(reg, timerA, timerB, old_val);
        if (a) return a;
    }

    switch (reg)
    {
        /* for some reason, top bar disappears with the common overrides */
        /* very tight fit - every pixel counts here */
        case 0xC0F06800:
            return 0x1D0017;

        /* raw resolution (end line/column) */
        case 0xC0F06804:
            return old_val + (YRES_DELTA << 16);

        /* HEAD3 timer */
        /* 2E6 in 50p, 2B4 in 60p */
        case 0xC0F0713C:
            return 0x2B4 + YRES_DELTA + delta_head3;

        /* HEAD4 timer */
        /* 2B4 in 50p, 26D in 60p */
        case 0xC0F07150:
            return 0x26D + YRES_DELTA + delta_head4;
    }

    return reg_override_common(reg, old_val);
}

static inline uint32_t reg_override_3K(uint32_t reg, uint32_t old_val)
{
    /* FPS timer A, for increasing horizontal resolution */
    /* 25p uses 480 (OK), 24p uses 440 (too small); */
    /* only override in 24p, 30p and 60p modes */
    if (video_mode_fps != 25 && video_mode_fps !=  50)
    {
        int timerA = 455;
        int timerB =
            (video_mode_fps == 24) ? 2200 :
            (video_mode_fps == 30) ? 1760 :
            (video_mode_fps == 60) ?  880 :
                                       -1 ;

        int a = reg_override_fps(reg, timerA, timerB, old_val);
        if (a) return a;
    }

    switch (reg)
    {
        /* raw resolution (end line/column) */
        /* X: (3072+140)/8 + 0x17, adjusted for 3072 in raw_rec */
        case 0xC0F06804:
            return (old_val & 0xFFFF0000) + 0x1AA + (YRES_DELTA << 16);

    }

    return reg_override_common(reg, old_val);
}

static inline uint32_t reg_override_4K_hfps(uint32_t reg, uint32_t old_val)
{
    /* FPS timer A, for increasing horizontal resolution */
    /* trial and error to allow 4096; 572 is too low, 576 looks fine */
    /* pick some values with small roundoff error */
    int timerA =
        (video_mode_fps < 30)  ?  585 : /* for 23.976/2 and 25/2 fps */
                                  579 ; /* for all others */

    /* FPS timer B, tuned to get half of the frame rate from Canon menu */
    int timerB =
        (video_mode_fps == 24) ? 3422 :
        (video_mode_fps == 25) ? 3282 :
        (video_mode_fps == 30) ? 2766 :
        (video_mode_fps == 50) ? 1658 :
        (video_mode_fps == 60) ? 1383 :
                                   -1 ;

    int a = reg_override_fps(reg, timerA, timerB, old_val);
    if (a) return a;

    switch (reg)
    {
        /* raw resolution (end line/column) */
        /* X: (4096+140)/8 + 0x18, adjusted for 4096 in raw_rec */
        case 0xC0F06804:
            return (old_val & 0xFFFF0000) + 0x22A + (YRES_DELTA << 16);
    }

    return reg_override_common(reg, old_val);
}

static inline uint32_t reg_override_UHD(uint32_t reg, uint32_t old_val)
{
    /* FPS timer A, for increasing horizontal resolution */
    /* trial and error to allow 3840; 536 is too low */
    int timerA = 
        (video_mode_fps == 25) ? 547 :
        (video_mode_fps == 50) ? 546 :
                                 550 ;
    int timerB =
        (video_mode_fps == 24) ? 1820 :
        (video_mode_fps == 25) ? 1755 :
        (video_mode_fps == 30) ? 1456 :
        (video_mode_fps == 50) ?  879 :
        (video_mode_fps == 60) ?  728 :
                                   -1 ;

    int a = reg_override_fps(reg, timerA, timerB, old_val);
    if (a) return a;

    switch (reg)
    {
        /* raw resolution (end line/column) */
        /* X: (3840+140)/8 + 0x18, adjusted for 3840 in raw_rec */
        case 0xC0F06804:
            return (old_val & 0xFFFF0000) + 0x20A + (YRES_DELTA << 16);
    }

    return reg_override_common(reg, old_val);
}

static inline uint32_t reg_override_fullres_lv(uint32_t reg, uint32_t old_val)
{
    switch (reg)
    {
        case 0xC0F06800:
            return 0x10018;         /* raw start line/column, from photo mode */
        
        case 0xC0F06804:            /* 1080p 0x528011B, photo 0xF6E02FE */
            return (old_val & 0xFFFF0000) + 0x2FE + (YRES_DELTA << 16);
        
        case 0xC0F06824:
        case 0xC0F06828:
        case 0xC0F0682C:
        case 0xC0F06830:
            return 0x312;           /* from photo mode */
        
        case 0xC0F06010:            /* FPS timer A, for increasing horizontal resolution */
            return 0x317;           /* from photo mode; lower values give black border on the right */
        
        case 0xC0F06008:
        case 0xC0F0600C:
            return 0x3170317;

        case 0xC0F06014:
            return (video_mode_fps > 30 ? 856 : 1482) + YRES_DELTA;   /* up to 7.4 fps */
    }

    /* no need to adjust the black bar */
    return reg_override_HEAD34(reg, old_val);
}

/* just for testing */
/* (might be useful for FPS override on e.g. 70D) */
static inline uint32_t reg_override_40_fps(uint32_t reg, uint32_t old_val)
{
    switch (reg)
    {
        case 0xC0F06824:
        case 0xC0F06828:
        case 0xC0F0682C:
        case 0xC0F06830:
        case 0xC0F06010:
            return 0x18F;
        
        case 0xC0F06008:
        case 0xC0F0600C:
            return 0x18F018F;

        case 0xC0F06014:
            return 0x5DB;
    }

    return 0;
}

static inline uint32_t reg_override_fps_nocheck(uint32_t reg, uint32_t timerA, uint32_t timerB, uint32_t old_val)
{
    /* hardware register requires timer-1 */
    timerA--;
    timerB--;

    switch (reg)
    {
        case 0xC0F06824:
        case 0xC0F06828:
        case 0xC0F0682C:
        case 0xC0F06830:
        case 0xC0F06010:
        {
            return timerA;
        }
        
        case 0xC0F06008:
        case 0xC0F0600C:
        {
            return timerA | (timerA << 16);
        }

        case 0xC0F06014:
        {
            return timerB;
        }
    }

    return 0;
}

static inline uint32_t reg_override_zoom_fps(uint32_t reg, uint32_t old_val)
{
    /* attempt to reconfigure the x5 zoom at the FPS selected in Canon menu */
    int timerA = 
        (video_mode_fps == 24) ? 512 :
        (video_mode_fps == 25) ? 512 :
        (video_mode_fps == 30) ? 520 :
        (video_mode_fps == 50) ? 512 :  /* cannot get 50, use 25 */
        (video_mode_fps == 60) ? 520 :  /* cannot get 60, use 30 */
                                  -1 ;
    int timerB =
        (video_mode_fps == 24) ? 1955 :
        (video_mode_fps == 25) ? 1875 :
        (video_mode_fps == 30) ? 1540 :
        (video_mode_fps == 50) ? 1875 :
        (video_mode_fps == 60) ? 1540 :
                                   -1 ;

    return reg_override_fps_nocheck(reg, timerA, timerB, old_val);
}

static int engio_vidmode_ok = 0;

static void * get_engio_reg_override_func()
{
    uint32_t (*reg_override_func)(uint32_t, uint32_t) = 
      //(crop_preset == CROP_PRESET_3X)         ? reg_override_top_bar     : /* fixme: corrupted image */
        (crop_preset == CROP_PRESET_3X_TALL)    ? reg_override_3X_tall    :
        (crop_preset == CROP_PRESET_3x3_1X)     ? reg_override_3x3_tall   :
        (crop_preset == CROP_PRESET_3x3_1X_48p) ? reg_override_3x3_48p    :
        (crop_preset == CROP_PRESET_3K)         ? reg_override_3K         :
        (crop_preset == CROP_PRESET_4K_HFPS)    ? reg_override_4K_hfps    :
        (crop_preset == CROP_PRESET_UHD)        ? reg_override_UHD        :
        (crop_preset == CROP_PRESET_40_FPS)     ? reg_override_40_fps     :
        (crop_preset == CROP_PRESET_FULLRES_LV) ? reg_override_fullres_lv :
        (crop_preset == CROP_PRESET_CENTER_Z)   ? reg_override_zoom_fps   :
                                                  0                       ;
    return reg_override_func;
}

static void FAST engio_write_hook(uint32_t* regs, uint32_t* stack, uint32_t pc)
{
    uint32_t (*reg_override_func)(uint32_t, uint32_t) = 
        get_engio_reg_override_func();

    if (!reg_override_func)
    {
        return;
    }

    /* cmos_vidmode_ok doesn't help;
     * we can identify the current video mode from 0xC0F06804 */
    for (uint32_t * buf = (uint32_t *) regs[0]; *buf != 0xFFFFFFFF; buf += 2)
    {
        uint32_t reg = *buf;
        uint32_t old = *(buf+1);
        if (reg == 0xC0F06804)
        {
            engio_vidmode_ok = (crop_preset == CROP_PRESET_CENTER_Z)
                ? (old == 0x56601EB)                        /* x5 zoom */
                : (old == 0x528011B || old == 0x2B6011B);   /* 1080p or 720p */
        }
    }

    if (!is_supported_mode() || !engio_vidmode_ok)
    {
        /* don't patch other video modes */
        return;
    }

    for (uint32_t * buf = (uint32_t *) regs[0]; *buf != 0xFFFFFFFF; buf += 2)
    {
        uint32_t reg = *buf;
        uint32_t old = *(buf+1);
        
        int new = reg_override_func(reg, old);
        if (new)
        {
            dbg_printf("[%x] %x: %x -> %x\n", regs[0], reg, old, new);
            *(buf+1) = new;
        }
    }
}

/* 1100D (DIGIC 4): 1:1 modes in x5 zoom.
 *
 * FIXME AB: prototype written by an LLM (Claude), for camera tests
 * T3-M48 / T3-M49; not for a pull request as it is (LLM_POLICY.md).
 *
 * Canon's x5 reads 2232x765 at 30 fps whatever the movie mode (timer A
 * 956, B 1116; doc/1100D/X5_RESOLUTION.md).  The sensor's x5 mode reads
 * exactly 766 rows (T3-M46, T3-M47), but a longer line period reads more
 * columns: 3128 at 25 fps with A 1400 (T3-M47).  What changes:
 * - timer A / B (C0F06008 / C0F06014) and, for the wide mode, the raw
 *   window (C0F06088), from the vsync callback: Canon writes them when
 *   it enters x5, ML writes its own once Canon's are there;
 * - in Canon's ADTG list: the DFE's last column 88CA / 88D2 (wide), and
 *   the power save OFF line 8173 / 8179 = B - 48000 / A - 1 (Canon's
 *   PowerSaveTiming formula, FF3C7428);
 * - not the CMOS list: CMOS[3] stays Canon's.  Moving both its block
 *   fields left (to centre the wider read) did not move the picture
 *   left but up, about 144 rows a block: 288 rows at 25 fps (2 blocks),
 *   146 at 29.97 (1), against x5 at movie FPS (T3-M52, T3-M55); with
 *   Canon's CMOS[3], A 1400 reads the same rows as x5 (T3-M47 W1).  So
 *   the wide read extends to the right of the zoom box.
 * Values are replaced only where they equal Canon's x5 ones, so 1x lists
 * pass unchanged.
 *
 * Frame rate.  Audio (mlv_snd, 48 kHz) and the MLV header's frame rate
 * only stay in sync if the sensor's frame period is exactly the nominal
 * one: 1 / 25 s, 1001 / 24000 s, 1001 / 30000 s.  A frame lasts A x B
 * clocks of 32 MHz (Canon's 1x 25p: 1000 x 1280 = 1 280 000).  No single
 * pair gives 23.976 or 29.97, and few give 25 with the line period a
 * width needs.  So A stays fixed and B is chosen per frame, B or B + 1,
 * so that the clocks add up exactly (an integer accumulator, in units of
 * 1/3 clock): the average period is exact, a single frame is off by less
 * than one line (about 45 us).  ML is told the nominal rate
 * (fps_set_nominal_x1000), which goes into the MLV header. */

#define X5_W            2232            /* Canon's x5 raw width */
#define X5_WIN_A        0x000202FA      /* C0F06084: first line | column */
#define X5_WIN_B        0x02FF0756      /* C0F06088: last line | column */
#define X5_TIMER_A      956
#define X5_TIMER_B      1116
#define X5_DFE_END      0x4C9           /* 88CA / 88D2, 2-column units */
#define X5_PS_OFF       1065            /* 8173 / 8179, before NRZI */
#define X5_PREPRO_MAX_W 3072            /* PREPRO's line limit (T3-M52) */
/* x5 at movie FPS: the sensor stream X5_TALL_N lines taller than
 * Canon's, Canon's raw window left as it is, so that mlv_lite's lossless
 * recording can move the window down past the 46 border rows and keep
 * Canon's display running (mlv_lite, LIVE_X5_TALL; T3-M67, T3-M68).  The
 * taller stream (T3-M45, lltest's sl_adtg_hook): the
 * timing generator's last line (DFE 88C6 / 88CE plain, ADTG 82B6 NRZI)
 * and power save ON (8172 / 8178, NRZI) in Canon's x5 list, and the
 * HEAD3 / HEAD4 timers (C0F0713C / C0F07150, applied with C0F07008 = 1);
 * Canon's x5 values from T3-M44 / T3-M45.  T3-M45: 957 and 1149 lines
 * ran, the lines past the sensor's 766 rows white, Canon's display
 * running (13 and 20 Evf errors in its phases).  48 lines: the 46
 * border rows the window moves past, plus 2. */
#define X5_LAST         765
#define X5_PS_ON        768
#define X5_HEAD3        0x2DC
#define X5_HEAD4        0x2FE
#define X5_TALL_N       48

struct x5_timing
{
    int timer_a;
    int width;
    uint32_t num;       /* frame period: num / den clocks */
    uint32_t den;
    int fps_x1000;      /* nominal, for ML */
};

/* frames in a row with timers neither Canon's nor ours: a few at every
 * LiveView or zoom change are normal, only a lasting run is worth a
 * warning */
static volatile int x5_foreign_run = 0;
#define X5_FOREIGN_WARN 10
static uint32_t x5_acc = 0;             /* clocks x den not yet used */
static int x5_nominal = 0;              /* reported to ML */

static int x5_mode_wanted()
{
    return is_1100D && is_movie_mode()
        && (crop_preset == CROP_PRESET_1100D_X5_FPS
            || crop_preset == CROP_PRESET_1100D_X5_WIDE);
}

/* Movie mode frame rates (50 / 60 fps modes, 720p, as 25 / 30): the
 * nominal period in clocks of 32 MHz.  x5 at the movie frame rate keeps
 * Canon's A (T3-M47 W0: B 1339 at 25 fps clean).  The wide mode's line
 * period sets its width: 2232 columns in 956 clocks (Canon) and 3128 in
 * 1400 (T3-M47) work, so the read is at least as fast as the line
 * through these two points (2.02 columns a clock); the widths below are
 * on or under it.
 *
 * Wide at 25 fps was 3128 columns (A 1400, B 914: 766 rows and 148
 * blank lines).  It failed with short exposures (T3-M72; 2026-12-09
 * evening, M09-2141: 1/8000 brighter than 1/40) whenever the reset line
 * fell 22..145 lines (1..6.3 ms) after the readout's last row, while x5
 * at movie FPS (B 1338) exposed right with it 440 lines (13 ms) after
 * (M09-1705, 84 lines).  Why is not known.  So 25 fps now takes the
 * 29.97 line period: 2536 columns recorded, B 1096 (330 blank lines,
 * 12 ms; Canon's own x5 at 30 fps has 350).
 *
 * 29.97 keeps B 914 and has the same fault: M10-1536 (1/250, reset line
 * 41 lines after the last row).  x5 always reads 766 rows, so 330 blank
 * lines there would leave A 974, about 2200 columns recorded: no gain
 * over x5 at movie FPS.  Only good while the reset line falls within the
 * readout, 1/160 and slower; the menu says so. */
static void x5_get_timing(struct x5_timing * t)
{
    /* the 1100D films at 25 (PAL) or 30 fps (NTSC); Canon's 30 is 29.97
     * exactly: A 960, B 1112 with 1114 every 9th frame (T3-M50) */
    static const struct x5_timing at_fps[2] = {
        { 956,  X5_W, 1280000, 1, 25000 },
        { 956,  X5_W, 3203200, 3, 29970 },
    };
    static const struct x5_timing wide[2] = {
        { 1168, 2608, 1280000, 1, 25000 },
        { 1168, 2608, 3203200, 3, 29970 },
    };
    int i = (video_mode_fps == 25) ? 0 : 1;
    *t = (crop_preset == CROP_PRESET_1100D_X5_WIDE) ? wide[i] : at_fps[i];
}

static int x5_timer_b_min(const struct x5_timing * t)
{
    return t->num / (t->den * t->timer_a);
}

/* ADTG writer FF2DBB28: regs[0] chip select, regs[1] list of
 * reg << 16 | value, ending with 0xFFFFFFFF.  Changes a copy, never
 * Canon's list (some are in ROM).  Runs in Canon's task: no waits. */
/* The electronic shutter: Canon sends ADTG 805F / 8061 at every frame
 * (FF3C5BC8): nrzi(VDFrame - exposure lines), the line at which the
 * sensor's reset runs, VDFrame being its own frame length in lines
 * (SetVDFrameLiveViewDevice, RAM 0xE160 + 0x4C; 1116 in x5).  With our
 * timers the lines are longer (wide) and the frame has another count,
 * so Canon's value gave the wrong exposure: x5 at movie FPS (B 1339) 223
 * lines too long; wide (A 1400, B 914) another length, and once the
 * reset line was past our frame's end, every other frame black and the
 * others too bright (T3-M53).  So the exposure time Canon chose is kept:
 * Canon's exposure lines x its line period (X5_TIMER_A), in lines of
 * the timers running now (shadow of C0F06008 / C0F06014), from the end
 * of our frame.  Bounds as crop_rec's adjust_shutter_blanking (5D3).
 * Returns Canon's value when Canon is not in its x5 frame. */
static uint32_t x5_shutter(uint32_t canon_val)
{
    int vd_frame = MEM(0xE160 + 0x4C);
    if (vd_frame != X5_TIMER_B)
    {
        return canon_val;
    }
    int exposure = vd_frame - (int) nrzi_decode(canon_val);
    if (exposure < 0)
    {
        return canon_val;
    }
    int a = (shamem_read(0xC0F06008) & 0xFFFF) + 1;
    int b = (shamem_read(0xC0F06014) & 0xFFFF) + 1;
    int exposure_new = (exposure * X5_TIMER_A + a / 2) / a;
    int blanking = COERCE(b - exposure_new, 10, b - 2);
    return nrzi_encode(blanking);
}

static uint32_t x5_adtg_copy[256];
static void x5_adtg_hook(uint32_t* regs, uint32_t* stack, uint32_t pc)
{
    if (!x5_mode_wanted())
    {
        return;
    }
    const uint32_t * l = (const uint32_t *) regs[1];
    int n = 0;
    while (n < 250 && l[n] != 0xFFFFFFFF)
    {
        n++;
    }
    if (n >= 250)
    {
        return;
    }

    struct x5_timing t;
    x5_get_timing(&t);
    /* for the shorter of the two frame lengths: power comes back one
     * line early on the longer ones */
    int b = x5_timer_b_min(&t);
    uint32_t off_canon = nrzi_encode(X5_PS_OFF);
    uint32_t off_new = nrzi_encode(b - 48000 / t.timer_a - 1);
    uint32_t dfe_new = X5_DFE_END + (t.width - X5_W) / 2;
    int tall = (crop_preset == CROP_PRESET_1100D_X5_FPS);
    int changed = 0;
    for (int i = 0; i < n + 2; i++)
    {
        uint32_t w = l[i];
        uint32_t reg = w >> 16, val = w & 0xFFFF;
        if (i < n && (reg == 0x88CA || reg == 0x88D2) && val == X5_DFE_END)
        {
            w = (reg << 16) | dfe_new;
        }
        else if (i < n && (reg == 0x8173 || reg == 0x8179) && val == off_canon)
        {
            w = (reg << 16) | off_new;
        }
        else if (i < n && tall && (reg == 0x88C6 || reg == 0x88CE) && val == X5_LAST)
        {
            w = (reg << 16) | (X5_LAST + X5_TALL_N);
        }
        else if (i < n && tall && reg == 0x82B6 && val == nrzi_encode(X5_LAST))
        {
            w = (reg << 16) | nrzi_encode(X5_LAST + X5_TALL_N);
        }
        else if (i < n && tall && (reg == 0x8172 || reg == 0x8178) && val == nrzi_encode(X5_PS_ON))
        {
            w = (reg << 16) | nrzi_encode(X5_PS_ON + X5_TALL_N);
        }
        else if (i < n && (reg == 0x805F || reg == 0x8061))
        {
            w = (reg << 16) | (x5_shutter(val) & 0xFFFF);
        }
        changed += (w != l[i]);
        x5_adtg_copy[i] = w;
    }
    if (changed)
    {
        regs[1] = (uint32_t) x5_adtg_copy;
    }
}

static void x5_set_nominal(int fps_x1000)
{
    if (x5_nominal != fps_x1000)
    {
        x5_nominal = fps_x1000;
        fps_set_nominal_x1000(fps_x1000);
    }
}

/* PREPRO's frame size in the wide mode.
 *
 * T3-M51: every wide frame given to the encoder held the first 2232 x 766
 * pixels of one sensor frame, then the start of the next (M07-1054,
 * 3056 wide: break at row 559, column 1408; M07-1052, 2560 wide: row
 * 667, column 2192; both 1,709,712 pixels), so each clip frame took two
 * sensor frames.  2232 x 766 is the frame size in Canon's x5 PREPRO list
 * (FF625E30, FF629588), written by its LiveView path code with
 * engio_write when x5 is entered: the defect block (C0F080B0, YB_XB),
 * HIV (C0F08184 lines; 8188 / 8194 / 8198 columns) and the 0x540 block
 * (C0F08548), all (last line << 16 | last column); the display's block
 * has it too (C0F08518).  ML's raw copy, another PREPRO output, is not
 * cut (T3-M47: 3128 wide).  Which block cuts the encoder's input is not
 * known, so the columns of all of them are set to the wide raw window's
 * (rows stay: the wide mode reads Canon's 766), at most 3072: with 3128
 * (T3-M52), pixels 3072-3127 of each 3128-pixel line of the stream were
 * garbage (a dash in every recorded row, moving 72 columns per row), so
 * one of these blocks holds 3072 pixels per line.  A size larger than
 * the frame is harmless, and the blocks' lines need not match the
 * recorded ones: x5 at movie FPS gives the encoder 2160 x 716 against
 * 2232 x 766, and the 29.97 wide mode 2536 x 716 against 2608 x 766;
 * both clean, every frame whole.
 *
 * Canon's list is in ROM: it is copied with the new values and
 * engio_write is given the copy, so Canon applies it in its own order
 * (blocks stopped, set, started; start list FF626240). */
static uint32_t x5_prepro_copy[2 * 200 + 2];

/* HIV's IR shading table in the wide mode.
 *
 * T3-M78 (x5 wide clips): thin horizontal lines in flat areas, a gain
 * error of up to 6% at columns 2240-2607 of every other 2608-pixel line
 * of the stream, straight between points 64 columns apart.
 *
 * Canon's x5 / x10 PREPRO code (FF49F8B4, FF4A1460) loads that table:
 * list 13A5C / 13BDC (C0F081A0 = 1: load; C0F08200: address; C0F081B8 /
 * 81BC: start of the even / odd sensor rows), 144 words to C0F08204,
 * then list 13A9C / 13C1C (C0F081A0 = 0).  One word per point, even and
 * odd columns in turn: 36 points per row, enough for 2232 columns.  A
 * longer line reads past its row's points.
 *
 * The table is loaded again with the last point of each row repeated, as
 * Canon's tables end.  The memory is large enough: for photos, Canon
 * loads 2 x 140 words (FF6EB8C0). */
#define X5_IR_LOAD      0x13A5C
#define X10_IR_LOAD     0x13BDC
#define X5_IR_DONE      0x13A9C
#define X10_IR_DONE     0x13C1C
#define X5_IR_ROW       72      /* words per row in Canon's table */

static uint32_t x5_ir_copy[2 * 16 + 2];
static int x5_ir_row = 0;       /* words per row being loaded, 0: Canon's */

/* returns 1 if the list was one of the table's */
static int FAST x5_ir_table(uint32_t* regs, int width)
{
    uint32_t list = regs[0];

    if (list == X5_IR_LOAD || list == X10_IR_LOAD)
    {
        const uint32_t * l = (const uint32_t *) list;
        int n = 0;
        x5_ir_row = 0;
        while (n < 16 && l[2 * n] != 0xFFFFFFFF)
        {
            x5_ir_copy[2 * n] = l[2 * n];
            x5_ir_copy[2 * n + 1] = l[2 * n + 1];
            if (l[2 * n] == 0xC0F081BC && l[2 * n + 1] == X5_IR_ROW)
            {
                /* a point every 64 columns, and one after the last column */
                x5_ir_row = MAX(X5_IR_ROW, 2 * ((width + 63) / 64 + 1));
                x5_ir_copy[2 * n + 1] = x5_ir_row;
            }
            n++;
        }
        if (n >= 16 || !x5_ir_row)
        {
            x5_ir_row = 0;
            return 1;
        }
        x5_ir_copy[2 * n] = 0xFFFFFFFF;
        x5_ir_copy[2 * n + 1] = 0xFFFFFFFF;
        regs[0] = (uint32_t) x5_ir_copy;
        return 1;
    }

    if (list == X5_IR_DONE || list == X10_IR_DONE)
    {
        /* Canon's code has the table's address at r4 + 0x34 */
        const uint32_t * table = (const uint32_t *) MEM(regs[4] + 0x34);
        if (x5_ir_row)
        {
            MEM(0xC0F081A0) = 1;
            MEM(0xC0F08200) = 0;
            for (int row = 0; row < 2; row++)
            {
                for (int i = 0; i < x5_ir_row; i++)
                {
                    int k = (i < X5_IR_ROW) ? i : X5_IR_ROW - 2 + (i & 1);
                    MEM(0xC0F08204) = table[row * X5_IR_ROW + k];
                }
            }
            x5_ir_row = 0;
        }
        return 1;
    }
    return 0;
}

/* 1100D: Canon's 1x LiveView without the black borders of its raw window,
 * and cut to an aspect ratio ("Live picture aspect").  The full picture
 * starts after the optical black (68 columns, 16 lines) and ends where
 * Canon's window does: 1424 x 950.  The other aspects are centred in it.
 * mlv_lite records the window, losslessly too: nothing to crop afterwards.
 *
 * Cutting the window alone freezes Canon's view (T3-M61): its picture
 * chain holds the frame size in many registers, so they are all replaced
 * as engio_write loads Canon's 1x lists (crop_chain_1100d.h; T3-M92).
 * For 1424 x 950 OPE's margins shrink by what the window lost, so it cuts
 * the same sensor area as before and every output keeps Canon's value.
 * The cut ones write fewer lines (or, 4:3, shorter lines) to the screen
 * buffer, centred (live1x_edmac_hook). */
static const struct crop_cfg live1x_cfgs[] =
{
    /* x0   y0     w     d   ml mr  mt mb  out dec stats disp_w */
    {  72,  16, 1424, 951,  3,  5,  6, 2,  214, 4, 1, 720 },   /* 3:2 */
    { 152,  16, 1264, 949,  3,  5,  6, 4,  214, 4, 1, 640 },   /* 4:3 */
    {  72,  90, 1424, 801,  3,  5,  8, 6,  179, 4, 1, 720 },   /* 16:9 */
    {  72, 192, 1424, 597,  3,  5,  4, 2,  134, 4, 1, 720 },   /* 2.39:1 */
    {  72, 232, 1424, 517,  3,  5,  4, 2,  116, 4, 1, 720 },   /* 2.76:1 */
};
static const char * const live1x_names[] =
    { "3:2", "4:3", "16:9", "2.39:1", "2.76:1" };
#define LIVE1X_CANON_A      0x000202FC

/* Its own setting, not a "Crop mode": rec1100 takes every Crop mode for
 * an x5 one and keeps the camera in x5 (T3-M93, T3-M94).  0: off, else
 * 1 + index in live1x_cfgs */
static CONFIG_INT("crop.live_full", live1x_on, 0);

/* At 29.97 the cut windows do not record on the 1100D: 3:2 and 4:3 show
 * a wrapped, pink picture, and recording 16:9 crashed the camera
 * (T3-M102).  Cause not known. */
static int live1x_refused(void)
{
    return video_mode_fps == 30;
}

/* Not with RAW video off: Canon's H.264 recording expects its own window */
static const struct crop_cfg * live1x_wanted(void)
{
    if (!is_1100D || live1x_on < 1 || live1x_on > COUNT(live1x_cfgs)
        || !is_movie_mode() || video_mode_resolution != 1
        || !get_config_var("raw.video.enabled")
        || live1x_refused())
    {
        return NULL;
    }
    return &live1x_cfgs[live1x_on - 1];
}

/* our window, if the camera has one now */
static const struct crop_cfg * FAST live1x_applied(void)
{
    uint32_t now_a = shamem_read(0xC0F06084);
    uint32_t now_b = shamem_read(0xC0F06088);
    for (int i = 0; i < COUNT(live1x_cfgs); i++)
    {
        uint32_t a, b;
        crop_window(&live1x_cfgs[i], &a, &b);
        if (now_a == a && now_b == b)
        {
            return &live1x_cfgs[i];
        }
    }
    return NULL;
}

static int live1x_needs_refresh(void)
{
    return is_1100D && lv_dispsize == 1 && live1x_wanted() != live1x_applied();
}

static void FAST live1x_engio_hook(uint32_t * regs)
{
    /* up to 110 pairs in Canon's largest list; a few lists in flight */
    static uint32_t copy[4][2 * 128 + 2];
    static int next = 0;

    const struct crop_cfg * c = live1x_wanted();
    const uint32_t * l = (const uint32_t *) regs[0];
    if (!c || !l)
    {
        return;
    }

    /* only Canon's 1x lists: other modes share some of the values */
    int n = 0, ours = 0;
    while (n < 128 && l[2 * n] != 0xFFFFFFFF)
    {
        uint32_t reg = l[2 * n];
        uint32_t val = l[2 * n + 1];
        ours |= (reg == 0xC0F080B0 && val == 0x03C705D7)        /* PREPRO */
             || (reg == 0xC0F0D014 && val == 0x03C705D8)        /* display */
             || (reg == 0xC0F11354 && val == 0x00FF0588)        /* 384x256 */
             || (reg == 0xC0F06084 && val == LIVE1X_CANON_A);   /* window */
        n++;
    }
    if (!ours || n >= 128)
    {
        return;
    }

    uint32_t * out = copy[next++ & 3];
    for (int k = 0; k < n; k++)
    {
        out[2 * k] = l[2 * k];
        out[2 * k + 1] = l[2 * k + 1];
        for (int i = 0; i < CROP_REGS; i++)
        {
            if (l[2 * k] == crop_canon[i][0] && l[2 * k + 1] == crop_canon[i][1])
            {
                out[2 * k + 1] = crop_value(c, i);
                break;
            }
        }
    }
    out[2 * n] = 0xFFFFFFFF;
    out[2 * n + 1] = 0xFFFFFFFF;
    regs[0] = (uint32_t) out;
}

/* With the cut window, Canon's white balance statistics path never
 * reports done (PathWatch bit 0x20; while recording also others and a few
 * sensor "head errors").  evfReadOutDoneInterrupt (FF0F89E8) then skips
 * the buffer releases (FF26BF30, FF26C160), so nothing new reaches the
 * screen: LiveView stayed black or frozen (T3-M96), while the buffers
 * being written were whole (T3-M92).  At 1100D 1.0.5 FF0F8A70, after the
 * path check (which has already stopped the late paths), r0 is its result
 * and sb the head error / missed deadline flag: with our window, the
 * interrupt is told there was no error.  Canon's statistics of such a
 * frame are lost.
 * No second hook near FF3A9394: it shares mlv_lite's cache line at
 * FF373384, which then could not be patched (T3-M97). */
#define EVF_CHECK           0xFF0F8A70
#define EVF_CHECK_INSTR     0xE2000001      /* and r0, r0, #1 */

static void FAST live1x_check_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    if (live1x_applied())
    {
        regs[0] = 0;
        regs[6] = 0;
        regs[9] = 0;
    }
}

/* Canon's SetEDmac (1100D 1.0.5): channel, address.  Every screen path
 * points EDMAC 3 at the screen buffer with it: Canon centres its narrow
 * modes there (their line skip is C0F04318), and ours is centred the same
 * way in the 720 x 214 picture area.  Hooked here and not in one path:
 * movie mode's live view is Rec_720p_StartVramPath's (FF4A72F4), not
 * LVx1's, though the camera logs name LVx1 at its start (T3-M101). */
#define SET_EDMAC           0xFF1D34CC
#define SET_EDMAC_INSTR     0xE92D40FE      /* push {r1-r7, lr} */

/* the screen paths' code */
#define SCREEN_PATHS        0xFF49B000
#define SCREEN_PATHS_SIZE   0x18000

/* black (chroma is signed) around the picture: Canon no longer writes it */
static void live1x_blank(uint32_t buf, int x, int y, int w, int h)
{
    for (int l = 0; l < 240; l++)
    {
        uint8_t * p = UNCACHEABLE(buf + l * 1440);
        if (l < y || l >= y + h)
        {
            memset(p, 0, 1440);
        }
        else
        {
            memset(p, 0, 2 * x);
            memset(p + 2 * (x + w), 0, 1440 - 2 * (x + w));
        }
    }
}

/* a few words per bar line: is anything but black there? */
static int FAST live1x_bars_dirty(uint32_t buf, int x, int y, int w, int h)
{
    for (int l = 0; l < 240; l++)
    {
        const volatile uint32_t * p =
            (const volatile uint32_t *) UNCACHEABLE(buf + l * 1440);
        int bar = l < y || l >= y + h;
        if (!bar && !x)
        {
            continue;
        }
        /* a word is two pixels; in a bar line: left and middle, beside
         * the picture: left and right */
        uint32_t v = p[0];
        if (!v)
        {
            v = p[bar ? 180 : (x + w) / 2];
        }
        if (v)
        {
            return 1;
        }
    }
    return 0;
}

static void FAST live1x_edmac_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    if (regs[0] != 3)
    {
        return;
    }

    uint32_t lr = regs[13];     /* the caller */
    const struct crop_cfg * c = live1x_applied();
    uint32_t buf = regs[1];
    if (lr - SCREEN_PATHS >= SCREEN_PATHS_SIZE || !c || !buf)
    {
        return;
    }

    int w = crop_disp_w(c);
    int h = c->out_lines;
    int x = (720 - w) / 2;
    int y = (214 - h) / 2;

    /* what Canon no longer writes keeps older pictures: black it, checked
     * on every frame */
    if (live1x_bars_dirty(buf, x, y, w, h))
    {
        live1x_blank(buf, x, y, w, h);
    }

    regs[1] = buf + y * 1440 + x * 2;
}

/* Canon's Evf task, every frame */
static void live1x_vsync(void)
{
    /* At a zoom change the chain is half ours and Canon counts the errors;
     * it asserts at 32 in a row (T3-M94): clear the history for a while
     * after the window stops being ours */
    static int hold = 0;
    if (live1x_applied())
    {
        hold = 100;
    }
    else if (hold)
    {
        hold--;
    }
    else
    {
        return;
    }

    /* the error history shifted by evfReadOutDoneInterrupt (lossless.c,
     * d4_evf_clear) */
    uint32_t base = MEM(0x505C);
    if (base && MEM(base + 0x1408) == 0xFF0F79A4)
    {
        uint32_t ctx = MEM(base + 0x140C);
        if (ctx)
        {
            MEM(ctx + 0x28) = 0;
        }
    }
}

static void FAST x5_engio_hook(uint32_t* regs, uint32_t* stack, uint32_t pc)
{
    /* changes Canon's 1x lists only; a table load in progress is x5's */
    if (is_1100D && !x5_ir_row)
    {
        uint32_t list = regs[0];
        live1x_engio_hook(regs);
        if (regs[0] != list)
        {
            return;
        }
    }
    /* finish a table load even if the mode changed since its start */
    if (x5_ir_row && (regs[0] == X5_IR_DONE || regs[0] == X10_IR_DONE))
    {
        x5_ir_table(regs, 0);
        return;
    }
    if (crop_preset != CROP_PRESET_1100D_X5_WIDE || !x5_mode_wanted())
    {
        return;
    }

    struct x5_timing t;
    x5_get_timing(&t);
    int width = MIN(t.width, X5_PREPRO_MAX_W);
    if (x5_ir_table(regs, width))
    {
        return;
    }

    const uint32_t * l = (const uint32_t *) regs[0];
    const uint32_t x5_size = 0x02FD08B7;    /* 766 x 2232, as last line | column */
    int n = 0, found = 0;
    while (n < 200 && l[2 * n] != 0xFFFFFFFF)
    {
        found |= (l[2 * n] == 0xC0F08548 && l[2 * n + 1] == x5_size);
        n++;
    }
    if (!found || n >= 200)
    {
        return;
    }

    uint32_t last_col = width - 1;
    uint32_t size = (x5_size & 0xFFFF0000) | last_col;
    for (int i = 0; i < n; i++)
    {
        uint32_t reg = l[2 * i];
        uint32_t val = l[2 * i + 1];
        if ((reg == 0xC0F080B0 || reg == 0xC0F08548) && val == x5_size)
        {
            val = size;
        }
        else if ((reg == 0xC0F08188 || reg == 0xC0F08194 || reg == 0xC0F08198)
            && val == (x5_size & 0xFFFF))
        {
            val = last_col;
        }
        x5_prepro_copy[2 * i] = reg;
        x5_prepro_copy[2 * i + 1] = val;
    }
    x5_prepro_copy[2 * n] = 0xFFFFFFFF;
    x5_prepro_copy[2 * n + 1] = 0xFFFFFFFF;
    regs[0] = (uint32_t) x5_prepro_copy;
}

/* Canon's Evf task, every frame */
static unsigned int x5_vsync_cbr(unsigned int unused)
{
    if (!is_1100D)
    {
        return 0;
    }
    if (lv)
    {
        live1x_vsync();
    }
    if (!lv || lv_dispsize < 5 || !x5_mode_wanted())
    {
        x5_set_nominal(0);
        x5_acc = 0;
        x5_foreign_run = 0;
        return 0;
    }

    struct x5_timing t;
    x5_get_timing(&t);
    int b_min = x5_timer_b_min(&t);
    uint32_t a = shamem_read(0xC0F06008);
    uint32_t b = shamem_read(0xC0F06014);
    /* hardware takes value - 1; timer A's high half stays Canon's, as in
     * ML's FPS override (fps-engio.c) and T3-M47 */
    uint32_t a_new = (a & 0xFFFF0000) | (t.timer_a - 1);
    int canon = (a & 0xFFFF) == X5_TIMER_A - 1 && b == X5_TIMER_B - 1;
    int ours = (a & 0xFFFF) == (uint32_t) t.timer_a - 1
        && (b == (uint32_t) b_min - 1 || b == (uint32_t) b_min);
    if (!canon && !ours)
    {
        /* someone else's (ML's FPS override?): leave them */
        x5_foreign_run++;
        x5_set_nominal(0);
        return 0;
    }
    x5_foreign_run = 0;

    /* this frame's length: the clocks still owed, in whole lines;
     * not exact: the nearest fixed timer B (T3-M48's way) */
    uint32_t line = t.den * t.timer_a;
    uint32_t b_new;
    if (x5_exact)
    {
        x5_acc += t.num;
        b_new = x5_acc / line;
        x5_acc -= b_new * line;
    }
    else
    {
        b_new = (t.num + line / 2) / line;
        x5_acc = 0;
    }

    int changed = 0;
    if (a != a_new)
    {
        EngDrvOut(0xC0F06008, a_new);
        changed = 1;
    }
    if (b != b_new - 1)
    {
        EngDrvOut(0xC0F06014, b_new - 1);
        changed = 1;
    }

    /* the raw window, only while it is Canon's x5 one: mlv_lite's crop
     * (lossless.c) sets its own inside ours */
    if (crop_preset == CROP_PRESET_1100D_X5_WIDE
        && shamem_read(0xC0F06084) == X5_WIN_A
        && shamem_read(0xC0F06088) == X5_WIN_B)
    {
        EngDrvOut(0xC0F06088, X5_WIN_B + (t.width - X5_W) / 2);
        changed = 1;
    }

    /* HEAD3 / HEAD4 for the taller stream, while they are Canon's x5
     * values (Canon writes them again on entering x5) */
    if (crop_preset == CROP_PRESET_1100D_X5_FPS
        && shamem_read(0xC0F0713C) == X5_HEAD3
        && shamem_read(0xC0F07150) == X5_HEAD4)
    {
        EngDrvOut(0xC0F0713C, X5_HEAD3 + X5_TALL_N);
        EngDrvOut(0xC0F07150, X5_HEAD4 + X5_TALL_N);
        EngDrvOut(0xC0F07008, 1);
    }

    /* applies the C0F06 block (Canon's lists, ML's FPS override);
     * T3-M49: written at every frame, recordings stalled (suspect) */
    if (changed)
    {
        EngDrvOut(0xC0F06000, 1);
    }
    x5_set_nominal(t.fps_x1000);
    return 0;
}

static int patch_active = 0;

static void update_patch()
{
    if (CROP_PRESET_MENU || (is_1100D && live1x_on))
    {
        /* update preset */
        crop_preset = CROP_PRESET_MENU;

        /* install our hooks, if we haven't already do so */
        if (!patch_active)
        {
            if (!is_1100D)
            {
                /* the 1100D's x5 modes keep Canon's CMOS list */
                patch_hook_function(CMOS_WRITE, MEM_CMOS_WRITE, &cmos_hook, "crop_rec: CMOS[1,2,6] parameters hook");
            }
            patch_hook_function(ADTG_WRITE, MEM_ADTG_WRITE,
                is_1100D ? &x5_adtg_hook : &adtg_hook, "crop_rec: ADTG[8000,8806] parameters hook");
            if (ENGIO_WRITE)
            {
                patch_hook_function(ENGIO_WRITE, MEM_ENGIO_WRITE,
                    is_1100D ? &x5_engio_hook : &engio_write_hook,
                    is_1100D ? "crop_rec: x5 PREPRO size hook" : "crop_rec: video timers hook");
            }
            if (is_1100D)
            {
                patch_hook_function(EVF_CHECK, EVF_CHECK_INSTR,
                    &live1x_check_hook, "crop_rec: show frames of the cut window");
                patch_hook_function(SET_EDMAC, SET_EDMAC_INSTR,
                    &live1x_edmac_hook, "crop_rec: centre the cut picture");
            }
            patch_active = 1;
        }
    }
    else
    {
        /* undo active patches, if any */
        if (patch_active)
        {
            if (!is_1100D)
            {
                unpatch_memory(CMOS_WRITE);
            }
            unpatch_memory(ADTG_WRITE);
            if (ENGIO_WRITE)
            {
                unpatch_memory(ENGIO_WRITE);
            }
            if (is_1100D)
            {
                unpatch_memory(EVF_CHECK);
                unpatch_memory(SET_EDMAC);
            }
            patch_active = 0;
            crop_preset = 0;
        }
    }
}

/* enable patch when switching LiveView (not in the middle of LiveView) */
/* otherwise you will end up with a halfway configured video mode that looks weird */
PROP_HANDLER(PROP_LV_ACTION)
{
    update_patch();
}

/* also try when switching zoom modes */
PROP_HANDLER(PROP_LV_DISPSIZE)
{
    update_patch();
}

static MENU_UPDATE_FUNC(crop_update)
{
    if (CROP_PRESET_MENU && lv)
    {
        if (is_1100D)
        {
            if (!is_movie_mode())
            {
                MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "This preset only works in movie mode.");
            }
            else if (x5_foreign_run >= X5_FOREIGN_WARN)
            {
                MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "Timers changed by something else: turn FPS override off.");
            }
            else if (CROP_PRESET_MENU == CROP_PRESET_1100D_X5_WIDE && video_mode_fps != 25)
            {
                MENU_SET_WARNING(MENU_WARN_ADVICE, "At 29.97 fps the picture breaks if Shutter is faster than 1/160.");
            }
            else if (lv_dispsize == 1)
            {
                MENU_SET_WARNING(MENU_WARN_ADVICE, "To use this mode, exit ML menu & press the zoom button (x5).");
            }
        }
        else if (CROP_PRESET_MENU == CROP_PRESET_CENTER_Z)
        {
            if (lv_dispsize == 1)
            {
                MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "To use this mode, exit ML menu & press the zoom button (set to x5/x10).");
            }
        }
        else /* non-zoom modes */
        {
            if (!is_supported_mode())
            {
                MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "This preset only works in 1080p and 720p video modes.");
            }
            else if (lv_dispsize != 1)
            {
                MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "To use this mode, exit ML menu and press the zoom button (set to x1).");
            }
            else if (!is_720p())
            {
                if (CROP_PRESET_MENU == CROP_PRESET_3x3_1X ||
                    CROP_PRESET_MENU == CROP_PRESET_3x3_1X_48p)
                {
                    /* these presets only have effect in 720p mode */
                    MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "This preset only works in the 720p 50/60 fps modes from Canon menu.");
                    return;
                }
            }
        }
    }
}

static MENU_UPDATE_FUNC(target_yres_update)
{
    MENU_SET_RINFO("from %d", max_resolutions[crop_preset][get_video_mode_index()]);
}

static MENU_UPDATE_FUNC(live1x_update)
{
    if (!live1x_on)
    {
        return;
    }
    if (!is_movie_mode() || video_mode_resolution != 1)
    {
        MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "Needs movie mode, Canon's 720p size.");
    }
    else if (!get_config_var("raw.video.enabled"))
    {
        MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "Turn RAW video on: H.264 needs Canon's window.");
    }
    else if (live1x_refused())
    {
        MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "25 fps only.");
    }
    else if (lv_dispsize != 1)
    {
        MENU_SET_WARNING(MENU_WARN_NOT_WORKING, "For zoom 1x only (turn Crop mode off).");
    }
}

static struct menu_entry crop_1100d_children[] =
{
    {
        .name       = "Exact frame rate",
        .priv       = &x5_exact,
        .max        = 1,
        .help       = "x5 modes: 25 / 29.97 fps exactly, for sound sync.",
        .help2      = "Changes timer B between frames. OFF: one fixed timer B.",
    },
    {
        .name       = "Live picture aspect",
        .priv       = &live1x_on,
        .update     = live1x_update,
        .max        = 5,
        .choices    = CHOICES("OFF", "3:2", "4:3", "16:9", "2.39:1", "2.76:1"),
        .help       = "1x: record without black borders, cut to this, live view.",
        .help2      = "720p movie, RAW video on. 3:2 is the whole picture.",
    },
    MENU_EOL,
};

static struct menu_entry crop_rec_menu[] =
{
    {
        .name       = "Crop mode",
        .priv       = &crop_preset_index,
        .update     = crop_update,
        .depends_on = DEP_LIVEVIEW,
        .children =  (struct menu_entry[]) {
            {
                .name       = "Shutter range",
                .priv       = &shutter_range,
                .max        = 1,
                .choices    = CHOICES("Original", "Full range"),
                .help       = "Choose the available shutter speed range:",
                .help2      = "Original: default range used by Canon in selected video mode.\n"
                              "Full range: from 1/FPS to minimum exposure time allowed by hardware."
            },
            {
                .name   = "Target YRES",
                .priv   = &target_yres,
                .update = target_yres_update,
                .max    = 3870,
                .unit   = UNIT_DEC,
                .help   = "Desired vertical resolution (only for presets with higher resolution).",
                .help2  = "Decrease if you get corrupted frames (dial the desired resolution here).",
            },
            {
                .name   = "Delta ADTG 0",
                .priv   = &delta_adtg0,
                .min    = -500,
                .max    = 500,
                .unit   = UNIT_DEC,
                .help   = "ADTG 0x8178, 0x8196, 0x82F8",
                .help2  = "May help pushing the resolution a little. Start with small increments.",
                .advanced = 1,
            },
            {
                .name   = "Delta ADTG 1",
                .priv   = &delta_adtg1,
                .min    = -500,
                .max    = 500,
                .unit   = UNIT_DEC,
                .help   = "ADTG 0x8179, 0x8197, 0x82F9",
                .help2  = "May help pushing the resolution a little. Start with small increments.",
                .advanced = 1,
            },
            {
                .name   = "Delta HEAD3",
                .priv   = &delta_head3,
                .min    = -500,
                .max    = 500,
                .unit   = UNIT_DEC,
                .help2  = "May help pushing the resolution a little. Start with small increments.",
                .advanced = 1,
            },
            {
                .name   = "Delta HEAD4",
                .priv   = &delta_head4,
                .min    = -500,
                .max    = 500,
                .unit   = UNIT_DEC,
                .help2  = "May help pushing the resolution a little. Start with small increments.",
                .advanced = 1,
            },
            {
                .name   = "CMOS[1] lo",
                .priv   = &cmos1_lo,
                .max    = 63,
                .unit   = UNIT_DEC,
                .help   = "Start scanline (very rough). Use for vertical positioning.",
                .advanced = 1,
            },
            {
                .name   = "CMOS[1] hi",
                .priv   = &cmos1_hi,
                .max    = 63,
                .unit   = UNIT_DEC,
                .help   = "End scanline (very rough). Increase if white bar at bottom.",
                .help2  = "Decrease if you get strange colors as you move the camera.",
                .advanced = 1,
            },
            {
                .name   = "CMOS[2]",
                .priv   = &cmos2,
                .max    = 0xFFF,
                .unit   = UNIT_HEX,
                .help   = "Horizontal position / binning.",
                .help2  = "Use for horizontal centering.",
                .advanced = 1,
            },
            MENU_ADVANCED_TOGGLE,
            MENU_EOL,
        },
    },
};

static int crop_rec_needs_lv_refresh()
{
    if (!lv)
    {
        return 0;
    }

    if (live1x_needs_refresh())
    {
        return 1;
    }

    if (CROP_PRESET_MENU)
    {
        if (is_supported_mode())
        {
            if (!patch_active || CROP_PRESET_MENU != crop_preset)
            {
                return 1;
            }
        }
    }
    else /* crop disabled */
    {
        /* 1100D: hooks installed for "Live full picture" only (crop_preset
         * 0) need no zoom toggle, which may leave LiveView in x5 */
        if (patch_active && !(is_1100D && (live1x_on || !crop_preset)))
        {
            return 1;
        }
    }

    return 0;
}

static void center_canon_preview()
{
    /* center the preview window on the raw buffer */
    /* overriding these registers once will do the trick...
     * ... until the focus box is moved by the user */
    int old = cli();

    uint32_t pos1 = shamem_read(0xc0f383d4);
    uint32_t pos2 = shamem_read(0xc0f383dc);

    if ((pos1 & 0x80008000) == 0x80008000 &&
        (pos2 & 0x80008000) == 0x80008000)
    {
        /* already centered */
        sei(old);
        return;
    }

    int x1 = pos1 & 0xFFFF;
    int x2 = pos2 & 0xFFFF;
    int y1 = pos1 >> 16;
    int y2 = pos2 >> 16;

    if (x2 - x1 != 299 && y2 - y1 != 792)
    {
        /* not x5/x10 (values hardcoded for 5D3) */
        sei(old);
        return;
    }

    int raw_xc = (146 + 3744) / 2 / 4;  /* hardcoded for 5D3 */
    int raw_yc = ( 60 + 1380) / 2;      /* values from old raw.c */

    if (1)
    {
        /* use the focus box position for moving the preview window around */
        /* don't do that while recording! */
        dbg_printf("[crop_rec] %d,%d ", raw_xc, raw_yc);
        raw_xc -= 146 / 2 / 4;  raw_yc -= 60 / 2;
        /* this won't change the position if the focus box is centered */
        get_afframe_pos(raw_xc * 2, raw_yc * 2, &raw_xc, &raw_yc);
        raw_xc += 146 / 2 / 4;  raw_yc += 60 / 2;
        raw_xc &= ~1;   /* just for consistency */
        raw_yc &= ~1;   /* this must be even, otherwise the image turns pink */
        raw_xc = COERCE(raw_xc, 176, 770);  /* trial and error; image pitch changes if we push to the right */
        raw_yc = COERCE(raw_yc, 444, 950);  /* trial and error; broken image at the edges, outside these limits */
        dbg_printf("-> %d,%d using focus box position\n", raw_xc, raw_yc);
    }
    int current_xc = (x1 + x2) / 2;
    int current_yc = (y1 + y2) / 2;
    int dx = raw_xc - current_xc;
    int dy = raw_yc - current_yc;
    
    if (dx || dy)
    {
        /* note: bits 0x80008000 appear to have no effect,
         * so we'll use them to flag the centered zoom mode,
         * e.g. for focus_box_get_raw_crop_offset */
        dbg_printf("[crop_rec] centering zoom preview: dx=%d, dy=%d\n", dx, dy);
        EngDrvOutLV(0xc0f383d4, PACK32(x1 + dx, y1 + dy) | 0x80008000);
        EngDrvOutLV(0xc0f383dc, PACK32(x2 + dx, y2 + dy) | 0x80008000);
    }

    sei(old);
}

/* faster version than the one from ML core */
static void set_zoom(int zoom)
{
    if (!lv) return;
    if (RECORDING) return;
    if (is_movie_mode() && video_mode_crop) return;
    zoom = COERCE(zoom, 1, 10);
    if (zoom > 1 && zoom < 10) zoom = 5;
    prop_request_change_wait(PROP_LV_DISPSIZE, &zoom, 4, 1000);
}


/* Make Canon load its 1x lists again, through the hook.  Pausing LiveView
 * does (T3-M92); the zoom toggle used for other presets did not work
 * here: the second change was ignored and LiveView stayed in x5 (T3-M93) */
static void live1x_restart(void)
{
    PauseLiveView();
    ResumeLiveView();
    msleep(1500);
}

/* when closing ML menu, check whether we need to refresh the LiveView */
static unsigned int crop_rec_polling_cbr(unsigned int unused)
{
    /* also check at startup */
    static int lv_dirty = 1;

    int menu_shown = gui_menu_shown();
    if (lv && menu_shown)
    {
        lv_dirty = 1;
    }
    
    if (!lv || menu_shown || RECORDING_RAW)
    {
        /* outside LV: no need to do anything */
        /* don't change while browsing the menu, but shortly after closing it */
        /* don't change while recording raw, but after recording stops
         * (H.264 should tolerate this pretty well, except maybe 50D) */
        return CBR_RET_CONTINUE;
    }

    static const struct crop_cfg * last_want = NULL;
    static int last_zoom = 0;
    const struct crop_cfg * want = live1x_wanted();
    if (is_1100D && (live1x_on || live1x_applied())
        && (lv_dirty || want != last_want || lv_dispsize != last_zoom))
    {
        last_want = want;
        last_zoom = lv_dispsize;
        /* hooks in place (or removed) before Canon loads its lists */
        update_patch();
        if (live1x_needs_refresh())
        {
            msleep(500);
            if (live1x_needs_refresh() && !gui_menu_shown())
            {
                live1x_restart();
            }
        }
        lv_dirty = 0;
    }

    if (lv_dirty)
    {
        /* do we need to refresh LiveView? */
        if (crop_rec_needs_lv_refresh())
        {
            /* let's check this once again, just in case */
            /* (possible race condition that would result in unnecessary refresh) */
            msleep(500);
            if (crop_rec_needs_lv_refresh())
            {
                info_led_on();
                gui_uilock(UILOCK_EVERYTHING);
                int old_zoom = lv_dispsize;
                set_zoom(lv_dispsize == 1 ? 5 : 1);
                set_zoom(old_zoom);
                gui_uilock(UILOCK_NONE);
                info_led_off();
            }
        }
        lv_dirty = 0;
    }

    if (crop_preset == CROP_PRESET_CENTER_Z &&
        (lv_dispsize == 5 || lv_dispsize == 10))
    {
        center_canon_preview();
    }

    return CBR_RET_CONTINUE;
}


/* Display recording status in top info bar */
static LVINFO_UPDATE_FUNC(crop_info)
{
    LVINFO_BUFFER(16);
    
    if (patch_active)
    {
        if (lv_dispsize > 1)
        {
            switch (crop_preset)
            {
                case CROP_PRESET_CENTER_Z:
                    snprintf(buffer, sizeof(buffer), "3.5K");
                    break;
                case CROP_PRESET_1100D_X5_WIDE:
                    snprintf(buffer, sizeof(buffer), "wide");
                    break;
                default:
                    break;
            }
        }
        else
        {
            switch (crop_preset)
            {
                case CROP_PRESET_3X:
                    /* In movie mode, we are interested in recording sensor pixels
                     * without any binning (that is, with 1:1 mapping);
                     * the actual crop factor varies with raw video resolution.
                     * So, printing 3x is not very accurate, but 1:1 is.
                     * 
                     * In photo mode (mild zoom), what changes is the magnification
                     * of the preview screen; the raw image is not affected.
                     * We aren't actually previewing at 1:1 at pixel level,
                     * so printing 1:1 is a little incorrect.
                     */
                    if (!is_movie_mode())
                    {
                        snprintf(buffer, sizeof(buffer), "3x");
                        goto warn;
                    }
                    break;

                case CROP_PRESET_3X_TALL:
                    snprintf(buffer, sizeof(buffer), "T");
                    break;

                case CROP_PRESET_3K:
                    snprintf(buffer, sizeof(buffer), "3K");
                    break;

                case CROP_PRESET_4K_HFPS:
                    snprintf(buffer, sizeof(buffer), "4K");
                    break;

                case CROP_PRESET_UHD:
                    snprintf(buffer, sizeof(buffer), "UHD");
                    break;

                case CROP_PRESET_FULLRES_LV:
                    snprintf(buffer, sizeof(buffer), "FLV");
                    break;
                default:
                    break;
            }
        }
    }

    /* append info about current binning mode */

    if (raw_lv_is_enabled())
    {
        /* fixme: raw_capture_info is only updated when LV RAW is active */

        if (raw_capture_info.binning_x + raw_capture_info.skipping_x == 1 &&
            raw_capture_info.binning_y + raw_capture_info.skipping_y == 1)
        {
            STR_APPEND(buffer, "%s1:1", buffer[0] ? " " : "");
        }
        else
        {
            STR_APPEND(buffer, "%s%dx%d",
                buffer[0] ? " " : "",
                raw_capture_info.binning_x + raw_capture_info.skipping_x,
                raw_capture_info.binning_y + raw_capture_info.skipping_y
            );
        }
    }

    const struct crop_cfg * full = is_1100D ? live1x_applied() : NULL;
    if (full && lv_dispsize == 1)
    {
        STR_APPEND(buffer, "%s%s", buffer[0] ? " " : "",
            live1x_names[full - live1x_cfgs]);
    }

warn:
    if (crop_rec_needs_lv_refresh())
    {
        if (!streq(buffer, SYM_WARNING))
        {
            STR_APPEND(buffer, " " SYM_WARNING);
        }
        item->color_fg = COLOR_YELLOW;
    }
}

static struct lvinfo_item info_items[] = {
    {
        .name = "Crop info",
        .which_bar = LV_BOTTOM_BAR_ONLY,
        .update = crop_info,
        .preferred_position = -50,  /* near the focal length display */
        .priority = 1,
    }
};

static unsigned int raw_info_update_cbr(unsigned int unused)
{
    if (patch_active)
    {
        /* not implemented yet */
        raw_capture_info.offset_x = raw_capture_info.offset_y   = SHRT_MIN;

        if (lv_dispsize > 1)
        {
            /* raw backend gets it right */
            return 0;
        }

        /* update horizontal pixel binning parameters */
        switch (crop_preset)
        {
            case CROP_PRESET_3X:
            case CROP_PRESET_3X_TALL:
            case CROP_PRESET_3K:
            case CROP_PRESET_4K_HFPS:
            case CROP_PRESET_UHD:
            case CROP_PRESET_FULLRES_LV:
            case CROP_PRESET_3x1:
                raw_capture_info.binning_x    = raw_capture_info.binning_y  = 1;
                raw_capture_info.skipping_x   = raw_capture_info.skipping_y = 0;
                break;

            case CROP_PRESET_3x3_1X:
            case CROP_PRESET_3x3_1X_48p:
            case CROP_PRESET_1x3:
                raw_capture_info.binning_x = 3; raw_capture_info.skipping_x = 0;
                break;
            default:
                break;
        }

        /* update vertical pixel binning / line skipping parameters */
        switch (crop_preset)
        {
            case CROP_PRESET_3X:
            case CROP_PRESET_3X_TALL:
            case CROP_PRESET_3K:
            case CROP_PRESET_4K_HFPS:
            case CROP_PRESET_UHD:
            case CROP_PRESET_FULLRES_LV:
            case CROP_PRESET_1x3:
                raw_capture_info.binning_y = 1; raw_capture_info.skipping_y = 0;
                break;

            case CROP_PRESET_3x3_1X:
            case CROP_PRESET_3x3_1X_48p:
            case CROP_PRESET_3x1:
            {
                int b = (is_5D3) ? 3 : 1;
                int s = (is_5D3) ? 0 : 2;
                raw_capture_info.binning_y = b; raw_capture_info.skipping_y = s;
                break;
            }
            default:
                break;
        }

        if (is_5D3)
        {
            /* update skip offsets */
            int skip_left, skip_right, skip_top, skip_bottom;
            calc_skip_offsets(&skip_left, &skip_right, &skip_top, &skip_bottom);
            raw_set_geometry(raw_info.width, raw_info.height, skip_left, skip_right, skip_top, skip_bottom);
        }
    }
    return 0;
}

static unsigned int crop_rec_init()
{
    if (is_camera("5D3",  "1.1.3") || is_camera("5D3", "1.2.3"))
    {
        /* same addresses on both 1.1.3 and 1.2.3 */
        CMOS_WRITE = 0x119CC;
        MEM_CMOS_WRITE = 0xE92D47F0;
        
        ADTG_WRITE = 0x11640;
        MEM_ADTG_WRITE = 0xE92D47F0;
        
        ENGIO_WRITE = is_camera("5D3", "1.2.3") ? 0xFF290F98 : 0xFF28CC3C;
        MEM_ENGIO_WRITE = 0xE51FC15C;

        is_5D3 = 1;
        crop_presets                = crop_presets_5d3;
        crop_rec_menu[0].choices    = crop_choices_5d3;
        crop_rec_menu[0].max        = COUNT(crop_choices_5d3) - 1;
        crop_rec_menu[0].help       = crop_choices_help_5d3;
        crop_rec_menu[0].help2      = crop_choices_help2_5d3;
    }
    else if (is_camera("EOSM", "2.0.2"))
    {
        CMOS_WRITE = 0x2998C;
        MEM_CMOS_WRITE = 0xE92D41F0;
        
        ADTG_WRITE = 0x2986C;
        MEM_ADTG_WRITE = 0xE92D43F8;

        is_EOSM = 1;
        is_basic = 1;
        crop_presets                = crop_presets_basic;
        crop_rec_menu[0].choices    = crop_choices_basic;
        crop_rec_menu[0].max        = COUNT(crop_choices_basic) - 1;
        crop_rec_menu[0].help       = crop_choices_help_basic;
        crop_rec_menu[0].help2      = crop_choices_help2_basic;
    }
    else if (is_camera("700D", "1.1.5") || is_camera("650D", "1.0.4"))
    {
        CMOS_WRITE = 0x17A1C;
        MEM_CMOS_WRITE = 0xE92D41F0;
        
        ADTG_WRITE = 0x178FC;
        MEM_ADTG_WRITE = 0xE92D43F8;
        
        is_basic = 1;
        crop_presets                = crop_presets_basic;
        crop_rec_menu[0].choices    = crop_choices_basic;
        crop_rec_menu[0].max        = COUNT(crop_choices_basic) - 1;
        crop_rec_menu[0].help       = crop_choices_help_basic;
        crop_rec_menu[0].help2      = crop_choices_help2_basic;
    }
    else if (is_camera("100D", "1.0.1"))
    {
        CMOS_WRITE = 0x475B8;
        MEM_CMOS_WRITE = 0xE92D41F0;
        
        ADTG_WRITE = 0x47144;
        MEM_ADTG_WRITE = 0xE92D43F8;
        
        is_basic = 1;
        crop_presets                = crop_presets_basic;
        crop_rec_menu[0].choices    = crop_choices_basic;
        crop_rec_menu[0].max        = COUNT(crop_choices_basic) - 1;
        crop_rec_menu[0].help       = crop_choices_help_basic;
        crop_rec_menu[0].help2      = crop_choices_help2_basic;
    }       
    else if (is_camera("6D", "1.1.6"))
    {
        CMOS_WRITE = 0x2420C;
        MEM_CMOS_WRITE = 0xE92D41F0;        
        
        ADTG_WRITE = 0x24108;
        MEM_ADTG_WRITE = 0xE92D41F0;
        
        is_6D = 1;
        is_basic = 1;
        crop_presets                = crop_presets_basic;
        crop_rec_menu[0].choices    = crop_choices_basic;
        crop_rec_menu[0].max        = COUNT(crop_choices_basic) - 1;
        crop_rec_menu[0].help       = crop_choices_help_basic;
        crop_rec_menu[0].help2      = crop_choices_help2_basic;
    }      
    else if (is_camera("1100D", "1.0.5"))
    {
        /* Canon's ADTG / CMOS writers; T3-M44 checked both start with
         * these instructions (and patch_hook_function checks again) */
        CMOS_WRITE = 0xFF2DBD1C;
        MEM_CMOS_WRITE = 0xE92D41F0;

        ADTG_WRITE = 0xFF2DBB28;
        MEM_ADTG_WRITE = 0xE92D47F0;

        /* Canon's engio_write (stubs.S _engio_write); its LiveView path
         * code writes the PREPRO lists with it */
        ENGIO_WRITE = 0xFF1D4C8C;
        MEM_ENGIO_WRITE = 0xE92D407C;

        is_1100D = 1;
        crop_presets                = crop_presets_1100d;
        crop_rec_menu[0].choices    = crop_choices_1100d;
        crop_rec_menu[0].max        = COUNT(crop_choices_1100d) - 1;
        crop_rec_menu[0].help       = crop_choices_help_1100d;
        crop_rec_menu[0].help2      = crop_choices_help2_1100d;
        /* the 5D3's submenu replaced by the 1100D's */
        crop_rec_menu[0].children   = crop_1100d_children;
    }
    menu_add("Movie", crop_rec_menu, COUNT(crop_rec_menu));
    if (is_1100D)
    {
        /* a saved value from a longer list of choices */
        crop_preset_index = COERCE(crop_preset_index, 0, COUNT(crop_presets_1100d) - 1);
    }
    lvinfo_add_items (info_items, COUNT(info_items));

    return 0;
}

static unsigned int crop_rec_deinit()
{
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(crop_rec_init)
    MODULE_DEINIT(crop_rec_deinit)
MODULE_INFO_END()

MODULE_CONFIGS_START()
    MODULE_CONFIG(crop_preset_index)
    MODULE_CONFIG(shutter_range)
    MODULE_CONFIG(live1x_on)
MODULE_CONFIGS_END()

MODULE_CBRS_START()
    MODULE_CBR(CBR_SHOOT_TASK, crop_rec_polling_cbr, 0)
    MODULE_CBR(CBR_RAW_INFO_UPDATE, raw_info_update_cbr, 0)
    MODULE_CBR(CBR_VSYNC, x5_vsync_cbr, 0)
MODULE_CBRS_END()

MODULE_PROPHANDLERS_START()
    MODULE_PROPHANDLER(PROP_LV_ACTION)
    MODULE_PROPHANDLER(PROP_LV_DISPSIZE)
MODULE_PROPHANDLERS_END()
