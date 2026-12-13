#include "dryos.h"
#include "module.h"
#include "lens.h"
#include "raw.h"
#include "edmac.h"
#include "exmem.h"

struct TwoInTwoOutLosslessPath_args
{ 
  uint32_t * ResLockKey;
  uint32_t   ResLockKeySize;
  uint32_t * engio_cmd_1_prepare;
  uint32_t * engio_cmd_2_prepare;
  uint32_t * engio_cmd_pre_jpcore;
  uint32_t * engio_cmd_post_jpcore;
  uint32_t * engio_cmd_stop;
  uint32_t * engio_cmd_6_prepare;
  uint32_t * engio_cmd_7_prepare;
  uint32_t * engio_cmd_8_HIV_PPR;
  uint16_t * PPR_table;
  uint32_t * goes_to_obinteg_C0F0E000_size_0x188;
  uint32_t * goes_to_C0F21000_size_0x7E0;
  uint32_t * LuckyEnable_goes_to_C0F20000_size_0x1000;
  uint16_t   LuckyEnable;
  uint16_t   xRes;
  uint16_t   yRes;
  uint16_t   off_0x3E;
  uint32_t   SamplePrecision;
  uint32_t   off_0x44;
  uint32_t   RD1_Channel;
  uint32_t   RD1_StartFlags;
  uint32_t   RD1_Flags;
  uint32_t   RD1_Connection;
  void *     RD1_Address;
  uint32_t   RD1_Offset;
  uint32_t   RD2_Channel;
  uint32_t   RD2_StartFlags;
  uint32_t   RD2_Flags;
  uint32_t   RD2_Connection;
  void *     RD2_Address;
  uint32_t   RD2_Offset;
  uint32_t   WR1_Channel;
  uint32_t   WR1_StartFlags;
  uint32_t   WR1_Flags;
  uint32_t   WR1_Connection;
  struct memSuite * WR1_MemSuite;
  uint32_t   off_0x8C;
  uint32_t   WR2_Channel;
  uint32_t   WR2_StartFlags;
  uint32_t   WR2_Flags;
  uint32_t   WR2_Connection;
  void *     WR2_Address;
  uint32_t   WR2_Offset;
};

static struct TwoInTwoOutLosslessPath_args TTL_Args;
static struct LockEntry * TTL_ResLock = 0;
static struct semaphore * lossless_sem = 0;
static int verbose = 0;

/* 1100D (DIGIC 4): the same TwoInTwoOutJpegPath as the 700D (doc/1100D/LOSSLESS.md),
 * but Prepare takes only the args, resources are locked separately, Finish
 * only unlocks them and the output size is left in Canon's path state */
static int ttj_d4 = 0;
static void (*TTJ4_Prepare)(void * TTL_Args) = NULL;
static unsigned int (*TTJ4_Finish)(void * ResLock) = NULL;
uint32_t ttj4_state = 0;                    /* +0x34: output size (JpCoreCompleteCBR) */
static uint32_t ttj4_cmd1[2 * 160 + 2];     /* Canon's first register list, without EDMAC registers */

/* test knob (doc/1100D/LOSSLESS.md):
 * 0 = Canon's CR2 route (read connection 0 -> PREPRO -> RABBIT; LiveView
 *     uses PREPRO, so LiveView off only), total size only (as on DIGIC 5)
 * 1 = the same, also the C0F12xxx block (Canon's second, preview output)
 * 2-4 = direct route: read connection 5 -> RABBIT -> write connection 5,
 *     RABBIT route 0x12 as set by Canon's unused setter FF3418D8; no PREPRO
 *     register is written.  2: C0F13064 = 0xE08 (14-bit, as the CR2 route),
 *     3: C0F13064 = 0x008 (as FF3418D8), 4: as 2 with RD1 flags 0 (as
 *     Canon's raw decoder reads its read connection 5 input)
 *     T3-M19: in LiveView route 0x12 compresses LiveView's raw stream (the
 *     read DMA data is not used); it starts wherever the stream is.
 * 5-6 = as 2, but RABBIT stays in reset after Start; the caller's vsync hook
 *     releases it at the frame start when lossless_d4_armed >= 5
 *     (5: C0F13060 = 0 only; 6: Canon's whole start sequence) */
int lossless_d4_variant = 0;

/* 1100D: RABBIT's mode for the direct route (C0F13064).  Bits 8-11 set
 * the output precision: 0xE = 14-bit; 0x0 = 12-bit, values >> 2
 * (T3-M19).  Canon's raw decoder picks the field from a table of five,
 * 0x0, 0x2, 0xA, 0x8, 0xE (FF302780); which of 0x2 / 0xA / 0x8 is 10-bit
 * is what T3-M38 finds out.  The JPEG header still says 14-bit (Prepare
 * gets SamplePrecision 0xE, the only one it loads a raw table for). */
int lossless_d4_mode = 0xE08;

/* 1100D: RABBIT's route for the direct route (C0F13050).  0x12 is the
 * only value that works (T3-M19); lltest tries the others (T3-M44). */
int lossless_d4_route = 0x12;

/* 1100D: Huffman tables for lossless_live_begin, or NULL for Canon's.
 * 96 bytes: two DHT tables (components 1, 3 and 2, 4), each BITS[16] +
 * HUFFVAL[32].  Canon's Prepare copies them as they are from RAM 0x769F0
 * into JPCORE (FF1D6A54: 12 words to +0x400, 12 to +0x440) for every
 * frame, and every frame's DHT is that table (T3-M37 frames).  The RAM
 * copy comes from ROM FFABE500 at boot; it is patched only for a run. */
const uint8_t * lossless_live_huffman = NULL;
#define D4_HUFF_RAM ((uint8_t *) 0x769F0)
#define D4_HUFF_ROM ((const uint8_t *) 0xFFABE500)
static uint8_t d4_huff_saved[96];
static int d4_huff_on = 0;

static int d4_set_huffman(const uint8_t * tables)
{
    if (!tables)
    {
        return 0;
    }
    /* only over Canon's own table, as this firmware has it */
    if (memcmp(D4_HUFF_RAM, D4_HUFF_ROM, sizeof(d4_huff_saved)) != 0)
    {
        return -1;
    }
    memcpy(d4_huff_saved, D4_HUFF_RAM, sizeof(d4_huff_saved));
    memcpy(D4_HUFF_RAM, tables, sizeof(d4_huff_saved));
    d4_huff_on = 1;
    return 0;
}

static void d4_restore_huffman()
{
    if (d4_huff_on)
    {
        memcpy(D4_HUFF_RAM, d4_huff_saved, sizeof(d4_huff_saved));
        d4_huff_on = 0;
    }
}

/* set to the variant (5, 6) while waiting for the vsync hook; the hook
 * sets it to 1 when it has released RABBIT */
volatile int lossless_d4_armed = 0;

/* bits per pixel of the RD1 input stream (14 = ML's packed raw) */
int lossless_d4_in_bpp = 14;

/* after each call: JPCORE size (+0x34), JPCORE error (+0x38), RD1 pointer,
 * RD1 start, WR1 pointer, WR1 start, RD1 state, WR1 state, ms waited,
 * ms until the vsync hook released RABBIT (variants 5-6) */
uint32_t lossless_d4_diag[10];

/* our resource list (Canon's RAW list with our EDMACs) */
uint32_t ttj4_resources[15];

/* direct route: our EDMACs, read connection 5 (Canon's raw decoder input to
 * RABBIT, FF3025B4), write connection 5 (the CR2 route's output), JPCORE
 * and RABBIT (90000, a0000: the raw decoder's list FF5BCCCC has no other
 * engine block) */
uint32_t ttj4_res_direct[6];
static struct LockEntry * ttj4_lock_direct = 0;

/* direct route register lists; RABBIT's raw half (C0F13048-68): Canon's
 * CR2 list resets it, sets mode, size and route, then the pre-JPCORE list
 * enables it (C0F13048 = 3: encode, as in Canon's CR2 and JPEG encode lists;
 * Canon's raw decoder uses 0x30) */
static uint32_t ttj4_direct_cmd1[] = {
    0xC0F13060, 0x80000000,
    0xC0F13064, 0xE08,      /* mode (variant) */
    0xC0F13068, 0,          /* size (w-1, h-1) */
    0xC0F13050, 0x12,       /* route */
    0xC0F13054, 0,
    0xC0F13058, 0,
    0xFFFFFFFF, 0xFFFFFFFF
};
static uint32_t ttj4_direct_pre[] = {
    0xC0F13048, 3,
    0xC0F13060, 0,
    0xFFFFFFFF, 0xFFFFFFFF
};
static uint32_t ttj4_direct_pre_armed[] = {
    0xC0F13048, 3,          /* RABBIT stays in reset (C0F13060) */
    0xFFFFFFFF, 0xFFFFFFFF
};
static uint32_t ttj4_direct_stop[] = {
    0xC0F13060, 0x80000000,
    0xFFFFFFFF, 0xFFFFFFFF
};

/* LockEngineResources waits forever if any resource is taken (T3-M16:
 * LiveView seems to hold some of the RAW path's processing blocks).
 * Read Canon's resource table instead (FF1D7CAC does the same walk):
 * global at MEM(0xFF1D7A18), +4: list heads per type (8 bytes each);
 * node: +8 resource id, +0xC 1 = locked.
 * Returns 1 if locked, 0 if free, -1 if not found. */
int lossless_d4_res_locked(uint32_t id)
{
    uint32_t heads = MEM(MEM(0xFF1D7A18) + 4);
    uint32_t head = heads + (id >> 16) * 8;
    uint32_t p = MEM(head + 4);
    for (int n = 0; p != head && n < 1000; n++)
    {
        if (MEM(p + 8) == id)
        {
            return MEM(p + 0xC) == 1;
        }
        p = MEM(p + 4);
    }
    return -1;
}

/* Canon's Read1CompleteCBR calls slot 0 without checking it; slot 4 (WR1
 * complete) is not our completion either (T3-M18), so both get this */
static void TTJ4_NopCBR()
{
}

static void LosslessCompleteCBR()
{
//    DryosDebugMsg(0, 0, "LosslessCompleteCBR\n");
    give_semaphore(lossless_sem);
}

/* pack two 16-bit values into a 32-bit one */
#define PACK32(lo,hi) (((uint32_t)(lo) & 0xFFFF) | ((uint32_t)(hi) << 16))

static void (*TTL_SetArgs)(int unused, void * TTL_Args, int PictureSize) = NULL;
static void (*TTL_Prepare)(void * ResLock, void * TTL_Args) = NULL;
static void (*TTL_RegisterCBR)(int id, void * cbr, void * cbr_arg) = NULL;
static void (*TTL_SetFlags)(int PictureType) = NULL;
static void (*TTL_Start)(void * TTL_Args) = NULL;
static void (*TTL_Stop)(void * TTL_Args) = NULL;
static void (*TTL_Finish)(void * ResLock, void * TTL_Args, uint32_t * output_size) = NULL;

/* edmac-memcpy.c */
extern uint32_t edmac_write_chan;
extern uint32_t edmac_read_chan;

static void decompress_init();
int lossless_init()
{
    if (is_camera("5D3", "1.1.3"))
    {
        /* ProcessTwoInTwoOutLosslessPath, 5D3 1.1.3 */
        TTL_SetArgs     = (void *) 0xFF32330C;  /* fills TTL_Args struct; PictureSize(Mem1ToRaw) */
        TTL_Prepare     = (void *) 0xFF3D4680;  /* called right after ProcessTwoInTwoOutLosslessPath(R) Start; */
                                                /* calls [TTL] GetPathResources and sets up the encoder for RAW/SRAW/MRAW */
        TTL_RegisterCBR = (void *) 0xFF3D3774;  /* RegisterTwoInTwoOutLosslessPathCompleteCBR */
        TTL_SetFlags    = (void *) 0xFF32B418;  /* called next, with PictureType as arguments */
        TTL_Start       = (void *) 0xFF3D46F0;  /* called next; starts the EDmac transfers */
        TTL_Stop        = (void *) 0xFF3D4728;  /* called right after sssStopMem1ToRawPath */
        TTL_Finish      = (void *) 0xFF3D4760;  /* called next; calls UnlockEngineResources and returns output size from JpCoreCompleteCBR */
    }

    if (is_camera("5D3", "1.2.3"))
    {
        /* ProcessTwoInTwoOutLosslessPath, 5D3 1.2.3 */
        TTL_SetArgs     = (void *) 0xFF327DE8;  /* fills TTL_Args struct; PictureSize(Mem1ToRaw) */
        TTL_Prepare     = (void *) 0xFF3DD574;  /* called right after ProcessTwoInTwoOutLosslessPath(R) Start; */
                                                /* calls [TTL] GetPathResources and sets up the encoder for RAW/SRAW/MRAW */
        TTL_RegisterCBR = (void *) 0xFF3DC668;  /* RegisterTwoInTwoOutLosslessPathCompleteCBR */
        TTL_SetFlags    = (void *) 0xFF32FF2C;  /* called next, with PictureType as arguments */
        TTL_Start       = (void *) 0xFF3DD5E4;  /* called next; starts the EDmac transfers */
        TTL_Stop        = (void *) 0xFF3DD61C;  /* called right after sssStopMem1ToRawPath */
        TTL_Finish      = (void *) 0xFF3DD654;  /* called next; calls UnlockEngineResources and returns output size from JpCoreCompleteCBR */
    }

    if (is_camera("700D", "1.1.5"))
    {
        /* ProcessTwoInTwoOutJpegath, 700D 1.1.5 */
        TTL_SetArgs     = (void *) 0xFF35F510;  /* fills TTJ_Args struct; PictureSize(Mem1ToRaw) */
        TTL_Prepare     = (void *) 0xFF424BA4;  /* called right after ProcessTwoInTwoOutJpegath(R) Start(%d); */
                                                /* calls [TTJ] GetPathResources and sets up the encoder for RAW */
        TTL_RegisterCBR = (void *) 0xFF423B88;  /* RegisterTwoInTwoOutJpegPathCompleteCBR */
        TTL_SetFlags    = (void *) 0xFF36B2D8;  /* alternate StartTwoInTwoOutJpegPath http://www.magiclantern.fm/forum/index.php?topic=18443.msg188721#msg188721 */
        TTL_Start       = (void *) 0xFF424C4C;  /* called next; starts the EDmac transfers */
        TTL_Stop        = (void *) 0xFF423DD4;  /* called right after sssStopMem1ToRawPath */
        TTL_Finish      = (void *) 0xFF424CBC;  /* called next; calls UnlockEngineResources and returns output size from JpCoreCompleteCBR */
    }

    if (is_camera("650D", "1.0.4"))
    {
        /* ProcessTwoInTwoOutJpegath, 650D 1.0.4 */
        TTL_SetArgs     = (void *) 0xFF35C9C0;  /* fills TTJ_Args struct; PictureSize(Mem1ToRaw) */
        TTL_Prepare     = (void *) 0xFF4210BC;  /* called right after ProcessTwoInTwoOutJpegath(R) Start(%d); */
                                                /* calls [TTJ] GetPathResources and sets up the encoder for RAW */
        TTL_RegisterCBR = (void *) 0xFF4200A0;  /* RegisterTwoInTwoOutJpegPathCompleteCBR */
        TTL_SetFlags    = (void *) 0xFF368788;  /* alternate StartTwoInTwoOutJpegPath http://www.magiclantern.fm/forum/index.php?topic=18443.msg188721#msg188721 */
        TTL_Start       = (void *) 0xFF421164;  /* called next; starts the EDmac transfers */
        TTL_Stop        = (void *) 0xFF4202EC;  /* called right after sssStopMem1ToRawPath */
        TTL_Finish      = (void *) 0xFF4211D4;  /* called next; calls UnlockEngineResources and returns output size from JpCoreCompleteCBR */
    }

    if (is_camera("EOSM", "2.0.2"))
    {
        /* ProcessTwoInTwoOutJpegath, EOSM 2.0.2 */
        TTL_SetArgs     = (void *) 0xFF361498;  /* fills TTJ_Args struct; PictureSize(Mem1ToRaw) */
        TTL_Prepare     = (void *) 0xFF429210;  /* called right after ProcessTwoInTwoOutJpegath(R) Start(%d); */
                                                /* calls [TTJ] GetPathResources and sets up the encoder for RAW */
        TTL_RegisterCBR = (void *) 0xFF4281F4;  /* RegisterTwoInTwoOutJpegPathCompleteCBR */
        TTL_SetFlags    = (void *) 0xFF36D124;  /* called next, with PictureType as arguments */
        TTL_Start       = (void *) 0xFF4292B8;  /* called next; starts the EDmac transfers */
        TTL_Stop        = (void *) 0xFF428440;  /* called right after sssStopMem1ToRawPath */
        TTL_Finish      = (void *) 0xFF429328;  /* called next; calls UnlockEngineResources and returns output size from JpCoreCompleteCBR */
    }
    if (is_camera("100D", "1.0.1"))
    {
        /* ProcessTwoInTwoOutJpegath, 100D 1.0.1 */
        TTL_SetArgs     = (void *) 0xFF3647D0;  /* fills TTJ_Args struct; PictureSize(Mem1ToRaw) */
        TTL_Prepare     = (void *) 0xFF42Bf8C;  /* called right after ProcessTwoInTwoOutJpegath(R) Start(%d); */
                                                /* calls [TTJ] GetPathResources and sets up the encoder for RAW */
        TTL_RegisterCBR = (void *) 0xFF42AF70;  /* RegisterTwoInTwoOutJpegPathCompleteCBR */
        TTL_SetFlags    = (void *) 0xFF363148;  /* called next, with PictureType as arguments */ 
        TTL_Start       = (void *) 0xFF42c034;  /* called next; starts the EDmac transfers */
        TTL_Stop        = (void *) 0xFF42B1BC;  /* called right after sssStopMem1ToRawPath */
        TTL_Finish      = (void *) 0xFF42C0A4;  /* called next; calls UnlockEngineResources and returns output size from JpCoreCompleteCBR */
    }

    if (is_camera("6D", "1.1.6"))
    {
        /* ProcessTwoInTwoOutLosslessPath, 6D 1.1.6 */
        TTL_SetArgs     = (void *) 0xFF3491C8;  /* fills TTL_Args struct; PictureSize(Mem1ToRaw) */
        TTL_Prepare     = (void *) 0xFF4129BC;  /* called right after ProcessTwoInTwoOutLosslessPath(R) Start; */
                                                /* calls [TTL] GetPathResources and sets up the encoder for RAW/SRAW/MRAW */
        TTL_RegisterCBR = (void *) 0xFF411A44;  /* RegisterTwoInTwoOutLosslessPathCompleteCBR */
        TTL_SetFlags    = (void *) 0xFF359C78;  /* called next, with PictureType as arguments */
        TTL_Start       = (void *) 0xFF412A2C;  /* called next; starts the EDmac transfers */
        TTL_Stop        = (void *) 0xFF412A64;  /* called right after sssStopMem1ToRawPath */
        TTL_Finish      = (void *) 0xFF412A9C;  /* called next; calls UnlockEngineResources and returns output size from JpCoreCompleteCBR */
    }

    if (is_camera("70D", "1.1.2"))
    {
        /* ProcessTwoInTwoOutLosslessPath, 70D 1.1.2 */
        TTL_SetArgs     = (void *) 0xFF362174;  /* fills TTL_Args struct; PictureSize(Mem1ToRaw) */
        TTL_Prepare     = (void *) 0xFF438404;  /* called right after ProcessTwoInTwoOutLosslessPath(R) Start; */
                                                /* calls [TTL] GetPathResources and sets up the encoder for RAW/SRAW/MRAW */
        TTL_RegisterCBR = (void *) 0xFF43748C;  /* RegisterTwoInTwoOutLosslessPathCompleteCBR */
        TTL_SetFlags    = (void *) 0xFF372AE8;  /* called next, with PictureType as arguments */
        TTL_Start       = (void *) 0xFF438474;  /* called next; starts the EDmac transfers */
        TTL_Stop        = (void *) 0xFF4384AC;  /* called right after sssStopMem1ToRawPath */
        TTL_Finish      = (void *) 0xFF4384E4;  /* called next; calls UnlockEngineResources and returns output size from JpCoreCompleteCBR */
    }

    if (is_camera("1100D", "1.0.5"))
    {
        /* TwoInTwoOutJpegPath, 1100D 1.0.5 (doc/1100D/LOSSLESS.md) */
        ttj_d4 = 1;
        TTL_SetArgs     = (void *) 0xFF208120;  /* fills TTJ_Args; PictureSize(Mem1ToRaw), 0 = RAW */
        TTJ4_Prepare    = (void *) 0xFF2FE5B8;  /* args only: JPCORE CBRs, lossless type, EDMACs, register lists */
        TTL_RegisterCBR = (void *) 0xFF2FDF80;  /* RegisterTwoInTwoOutJpegPathCompleteCBR */
        TTL_Start       = (void *) 0xFF2FE2E0;  /* "Start JPCORE"; starts the EDmac transfers */
        TTL_Stop        = (void *) 0xFF2FE1CC;  /* "STOP WR1 / RD1" */
        TTJ4_Finish     = (void *) 0xFF2FE074;  /* UnLockEngineResources */
        ttj4_state      = MEM(0xFF2FE0D0);      /* TwoInTwoOutJpegPath state */
    }

    lossless_sem = create_named_semaphore(NULL, SEM_CREATE_LOCKED);
    
    if (is_camera("700D", "*") || is_camera("650D", "*") || is_camera("EOSM", "*") || is_camera("100D", "*"))
    {
        uint32_t resources[] = {
            0x00000 | edmac_channel_to_index(edmac_write_chan),
            0x10000 | edmac_channel_to_index(edmac_read_chan),
            0x20005,
            0x20016,
            0x30002,
            0x50034,
            0x5002d,
            0x50010,
            0x90001,
            0x90000,
            0xa0000,
            0x160000,
            0x260000,
            0x260001,
            0x260002,
            0x260003,
        };

        TTL_ResLock = CreateResLockEntry(resources, COUNT(resources));
    }
    else if (is_camera("5D3", "*") || is_camera("6D", "*"))
    {
        uint32_t resources[] = {
            0x00000 | edmac_channel_to_index(edmac_write_chan),
            0x10000 | edmac_channel_to_index(edmac_read_chan),
            0x30001,    /* Read connection 1 (uncompressed input) */
            0x2002d,    /* Write connection 45 (compressed output) */
          //0x20016,    /* Write connection 22 (for WR2 - not used) */
            0x50034,
            0x5002d,
            0x50010,
            0x90001,
            0x230000,
            0x160000,
            0x260000,
            0x260001,
            0x260002,
            0x260003,
        };
        
        TTL_ResLock = CreateResLockEntry(resources, COUNT(resources));
    }
    else if (is_camera("70D", "*"))
    {
        uint32_t resources[] = {
            0x00000 | edmac_channel_to_index(edmac_write_chan),
            0x10000 | edmac_channel_to_index(edmac_read_chan),
            0x30001,    /* Read connection 1 (uncompressed input) */
            0x2002d,    /* Write connection 45 (compressed output) */
          //0x20016,    /* Write connection 22 (for WR2 - not used) */
            0x50034,
          //0x5002d,    /* workaround, TTL_Prepare stucks otherwise if called in LV */
            0x50010,
            0x90001,
            0x230000,
            0x160000,
            0x260000,
            0x260001,
            0x260002,
            0x260003,
        };
        
        TTL_ResLock = CreateResLockEntry(resources, COUNT(resources));
    }
    
    else if (ttj_d4)
    {
        /* Canon's RAW list (RAM 0x7628, from TTL_SetArgs) with its own
         * EDMACs (read 10, write 3 and 4) replaced by ours */
        uint32_t * resources = ttj4_resources;
        uint32_t list[] = {
            0x00000 | edmac_channel_to_index(edmac_write_chan),
            0x10000 | edmac_channel_to_index(edmac_read_chan),
            0x30000,    /* read connection 0 (uncompressed input) */
            0x20005,    /* write connection 5 (compressed output) */
            0x20016,    /* write connection 22 (WR2, not used) */
            0x50003,
            0x5000f,
            0x5001a,
            0x80000,
            0x90000,
            0xa0000,
            0x160000,
            0x130003,
            0x130004,
            0x130005,
        };
        memcpy(resources, list, sizeof(list));

        TTL_ResLock = CreateResLockEntry(resources, COUNT(ttj4_resources));

        /* Canon's first register list also programs its own EDMAC
         * channels (0xC0F04xxx: 10 and 4); 4 is our write channel and
         * 10 may be in use by LiveView, so keep a copy without them */
        TTL_SetArgs(0, &TTL_Args, 0);
        uint32_t * src = TTL_Args.engio_cmd_1_prepare;
        int n = 0;
        for (int i = 0; src && src[i] != 0xFFFFFFFF && n < COUNT(ttj4_cmd1) - 2; i += 2)
        {
            if ((src[i] & 0xFFFFF000) == 0xC0F04000)
                continue;
            ttj4_cmd1[n++] = src[i];
            ttj4_cmd1[n++] = src[i+1];
        }
        ttj4_cmd1[n] = 0xFFFFFFFF;
        ttj4_cmd1[n+1] = 0xFFFFFFFF;

        uint32_t direct[] = {
            0x00000 | edmac_channel_to_index(edmac_write_chan),
            0x10000 | edmac_channel_to_index(edmac_read_chan),
            0x30005,    /* read connection 5 (RABBIT input, RDMAC_VAL_RAB) */
            0x20005,    /* write connection 5 (RABBIT output) */
            0x90000,
            0xa0000,
        };
        memcpy(ttj4_res_direct, direct, sizeof(direct));
        ttj4_lock_direct = CreateResLockEntry(ttj4_res_direct, COUNT(ttj4_res_direct));
    }

    /* optionally initialize the decompression routines */
    decompress_init();

    /* return 1 if everything looks alright */
    return TTL_Start && lossless_sem && TTL_ResLock;
}

static uint32_t start_time = 0;

/* 1100D every-frame runs (see lossless_live_begin): set while
 * lossless_compress_raw_rectangle only prepares and starts; the read
 * DMA setup is kept for the RD1 fallback */
static int d4_cont_begin = 0;
static struct edmac_info d4_rd1_info;
static void * d4_rd1_addr = 0;

/* returns output size if successful, negative on error */
int lossless_compress_raw_rectangle(
    struct memSuite * dst_suite, void * src,
    int src_width, int src_x, int src_y,
    int width, int height
)
{
    if (!TTL_ResLock || !lossless_sem || !TTL_Start)
    {
        /* not initialized */
        return -1;
    }

    /* setup photo quality (valid values: 0=RAW, 1=MRAW, 2=SRAW, 14, 15) */
    TTL_SetArgs(0, &TTL_Args, 0);

    /* trick the encoder so it configures slice width = image width */
    /* we'll have two slices on top of each other; this will give
     * valid lossless DNG as well, if we prepend a header :)
     */
    TTL_Args.xRes = width;
    TTL_Args.yRes = height;

    /* Default EDMAC channels may be used in LiveView;
     * use the ones from edmac_memcpy instead */
    TTL_Args.RD1_Channel = edmac_read_chan;
    int d4_direct = ttj_d4 && lossless_d4_variant >= 2;
    int in_bpp = ttj_d4 ? lossless_d4_in_bpp : 14;
    if (d4_direct)
    {
        /* RDMAC -> RABBIT -> WDMAC; none of Canon's PREPRO lists */
        ttj4_direct_cmd1[3] = (lossless_d4_variant == 3) ? 0x008 : lossless_d4_mode;
        ttj4_direct_cmd1[5] = PACK32(width - 1, height - 1);
        ttj4_direct_cmd1[7] = lossless_d4_route;
        TTL_Args.engio_cmd_1_prepare   = ttj4_direct_cmd1;
        TTL_Args.engio_cmd_2_prepare   = 0;
        TTL_Args.engio_cmd_pre_jpcore  = (lossless_d4_variant >= 5) ? ttj4_direct_pre_armed : ttj4_direct_pre;
        TTL_Args.engio_cmd_post_jpcore = 0;
        TTL_Args.engio_cmd_stop        = ttj4_direct_stop;
        TTL_Args.RD1_Connection        = 5;
        if (lossless_d4_variant == 4)
        {
            TTL_Args.RD1_Flags = 0;
        }
    }
    else if (ttj_d4)
    {
        TTL_Args.engio_cmd_1_prepare = ttj4_cmd1;
    }
    TTL_Args.WR1_Channel = edmac_write_chan;

    /* set starting point (top-left corner) */
    /* we need to skip a multiple of 8 pixels horizontally for raw_pixblock alignment
     * and an even number of pixels vertically, to preserve the Bayer pattern
     */
    uint32_t src_adjusted = ((uint32_t)src & 0x1FFFFFFF)
        + ((src_x/8*8) + (src_y/2*2) * src_width) * in_bpp/8;

    /* set buffers */
    TTL_Args.WR1_MemSuite = dst_suite;
    TTL_Args.WR2_Address  = 0;
    TTL_Args.RD1_Address  = (void *) src_adjusted;
    d4_rd1_addr = TTL_Args.RD1_Address;
    if (d4_cont_begin)
    {
        /* every-frame runs: no read DMA (see lossless_live_begin);
         * Canon's Prepare / Start / Stop skip RD1 when its address is 0 */
        TTL_Args.RD1_Address = 0;
    }

    /* to check whether the compression was successful */
    /* note: in dummy mode, dst_suite is NULL - don't check this case */
    void * WR1_Address = (TTL_Args.WR1_MemSuite)
        ? GetMemoryAddressOfMemoryChunk(GetFirstChunkFromSuite(TTL_Args.WR1_MemSuite))
        : 0;

    if (WR1_Address)
    {
        MEM(WR1_Address) = 0;
    }

    /* configure the processing modules */
    if (ttj_d4)
    {
        /* never wait for a resource someone else holds */
        uint32_t * res = d4_direct ? ttj4_res_direct : ttj4_resources;
        int nres = d4_direct ? COUNT(ttj4_res_direct) : COUNT(ttj4_resources);
        for (int i = 0; i < nres; i++)
        {
            if (lossless_d4_res_locked(res[i]) != 0)
            {
                return -5;
            }
        }

        /* Canon locks the resources itself before Prepare (FF2FEBEC) */
        if (LockEngineResources(d4_direct ? ttj4_lock_direct : TTL_ResLock) & 1)
        {
            return -4;
        }
        MEM(ttj4_state + 0x34) = 0;
        MEM(ttj4_state + 0x38) = 0;
        TTJ4_Prepare(&TTL_Args);

        if (!d4_direct)
        {
            /* total image size (C0F13068, as on DIGIC 5: 4352x2874 for a CR2) */
            EngDrvOut(0xC0F13068, PACK32(width - 1, height - 1));
        }

        if (lossless_d4_variant == 1)
        {
            /* the C0F12xxx block feeds Canon's second (preview) output;
             * Canon: 3 slices of 1440/1440/1472 x 2848, and /8 */
            EngDrvOut(0xC0F12010, PACK32(width - 1, height - 1));
            EngDrvOut(0xC0F12014, PACK32(width - 1, height - 1));
            EngDrvOut(0xC0F12018, 0);
            EngDrvOut(0xC0F1201C, PACK32(width/8 - 1, height/8 - 1));
            EngDrvOut(0xC0F12020, PACK32(width/8 - 1, height/8 - 1));
        }
    }
    else
    {
        TTL_Prepare(TTL_ResLock, &TTL_Args);
    }

    if (is_camera("6D", "*") ||
        is_camera("650D", "*"))
    {
        /* not sure what exactly these do, but they seem to be required to get correct image
         * taken from register log diffs: http://www.magiclantern.fm/forum/index.php?topic=18443.msg197987#msg197987 */
        EngDrvOut(0xC0F37610, 0);       /* 0x11 on 650D, 0 on all other D5 (not sure if needed) */
        EngDrvOut(0xC0F37628, 0x71000); /* 72000 on 650D, 71000 on all other D5 */
        EngDrvOut(0xC0F3762C, 0x71000); /* 72000 on 650D, 71000 on all other D5 */
        EngDrvOut(0xC0F37630, 0x71000); /* 72000 on 650D, 71000 on all other D5 */
        EngDrvOut(0xC0F37634, 0x71000); /* 72000 on 6D and 650D, 71000 on all other D5 */
        EngDrvOut(0xC0F3763C, 0);       /* 0x1000000 on 6D and 650D, 0 on all other D5 */
        EngDrvOut(0xC0F37640, 0);       /* 0x2000000 on 6D and 650D, 0 on all other D5 */
        EngDrvOut(0xC0F37644, 0);       /* 0x4000000 on 6D and 650D, 0 on all other D5 */
        EngDrvOut(0xC0F37648, 0);       /* 0x8000000 on 6D and 650D, 0 on all other D5 */
    }

    if (is_camera("70D", "*"))
    {
        /* 70D is different */
        // EngDrvOut(0xC0F373F4, 0x00000000);  /* alternative fixing method; 0x7FFF7FFF on 70D */
        EngDrvOut(0xC0F373B4, 0);              /* 0x11 on 70D */
        EngDrvOut(0xC0F37300, PACK32(width    - 1,  height/2  - 1));  /* 0xE7B0ADF on 70D */
        EngDrvOut(0xC0F373E8, PACK32(width    - 1,  height/2  - 1));  /* 0xE7B0ADF on 70D */
    }
    else if (is_camera("DIGIC", "5"))
    {
        /* all other D5 models use this register instead */
        /* the hardware encoder (and other image processing modules that might be used)
         * expect slice width and slice height for these registers
         * Canon configuration: slice width = image width / 2, slice height = image height
         * our configuration:   slice width = image width, slice height = image height / 2 */
        EngDrvOut(0xC0F375B4, PACK32(width    - 1,  height/2  - 1));  /* 0xF6D0B8F on 5D3 */
    }

    if (is_camera("DIGIC", "5"))
    {
        /* required for full-res silent pictures? */
        /* this one doesn't seem to refer to slice size, but to total image size */
        /* sht_mirror shows 0xC0F13000 - 0xC0F13064 as RABBIT */
        EngDrvOut(0xC0F13068, PACK32(width    - 1,  height    - 1));  /* 0xF6D171F on 5D3 */
    }

    /* there are a few registers possibly related to RD2/WR2 - we don't use them */
    /* 5D3: [0xC0F375B4] <- 0xF6D0B8F, [0xC0F12020] <- 0x18A0127  =>  slice width / 10, slice height / 10 */
    /* 6D:  [0xC0F375B4] <- 0xE7B0ADF, [0xC0F12020] <- 0x13400E7  =>  slice width / 12, slice height / 12 */
    /* 70D: [0xC0F37300] <- 0xE7B0ADF, [0xC0F12020] <- 0x13400E7  =>  slice width / 12, slice height / 12 */
    /* 650D, 700D, 100D, EOSM, EOSM2:
     *      [0xC0F375B4] <- 0xDC70A4F, [0xC0F12020] <- 0x1B80149  =>  slice width / 8, slice height / 8 */
    if (0)
    {
        /* values for 5D3 - just for future reference */
        EngDrvOut(0xC0F12010,        width    - 1                 );  /* 0xB8F     */
        EngDrvOut(0xC0F12014, PACK32(width    - 1,  height/2  - 1));  /* 0xF6D0B8F */
        EngDrvOut(0xC0F1201C,        width/10 - 1                 );  /* 0x127     */
        EngDrvOut(0xC0F12020, PACK32(width/10 - 1,  height/20 - 1));  /* 0x18A0127 */
    }

    /* need to read the image data in 2 slices
     * default configuration is 2 vertical slices;
     * however, using 2 horizontal slices makes it easy
     * to just slap a DNG header, resulting in valid output.
     * 
     * => the input EDMAC will simply read the image as usual.
     */
    struct edmac_info RD1_info = {
        .xb     = width * in_bpp/8,
        .yb     = height - 1,
        .off1b  = src_width * in_bpp/8 - width * in_bpp/8,
    };

    if (TTL_Args.RD1_Address)
    {
        SetEDmac(TTL_Args.RD1_Channel, TTL_Args.RD1_Address, &RD1_info, TTL_Args.RD1_Flags);
    }
    d4_rd1_info = RD1_info;

    if (verbose >= 2)
    {
        const char * WR1_SizeFmt = format_memory_size(GetSizeOfMemoryChunk(GetFirstChunkFromSuite(dst_suite)));
        printf("[TTL] %dx%d %dbpp\n", TTL_Args.xRes, TTL_Args.yRes, TTL_Args.SamplePrecision);
        printf(" WR1: %x EDMAC#%d<%d> (%x %s)\n",  WR1_Address,  TTL_Args.WR1_Channel, TTL_Args.WR1_Connection, TTL_Args.WR1_MemSuite, WR1_SizeFmt);
        printf(" WR2: %x EDMAC#%d<%d>\n", TTL_Args.WR2_Address,  TTL_Args.WR2_Channel, TTL_Args.WR2_Connection);
        printf(" RD1: %x EDMAC#%d<%d>\n", TTL_Args.RD1_Address,  TTL_Args.RD1_Channel, TTL_Args.RD1_Connection);
        printf(" RD2: %x EDMAC#%d<%d>\n", TTL_Args.RD2_Address,  TTL_Args.RD1_Channel, TTL_Args.RD2_Connection);
    }

    /* register our CBR, to be called when finished */
    if (ttj_d4)
    {
        /* completion is JPCORE's (polled below) */
        TTL_RegisterCBR(4, TTJ4_NopCBR, 0);
        TTL_RegisterCBR(0, TTJ4_NopCBR, 0);
    }
    else
    {
        TTL_RegisterCBR(4, LosslessCompleteCBR, 0);
    }
    
    /* this changes a few registers that appear to be bit fields */
    if (TTL_SetFlags)
    {
        TTL_SetFlags(0x10000);
    }

    /* time the operation */
    start_time = get_us_clock();

    /* this starts the EDmac channels */
    TTL_Start(&TTL_Args);

    if (ttj_d4 && d4_cont_begin)
    {
        /* continuous mode: the vsync hook releases and restarts */
        lossless_d4_armed = 5;
        return 0;
    }

    /* wait until finished */
    int err = 0;
    if (ttj_d4)
    {
        int t_rel = -1;
        if (lossless_d4_variant >= 5)
        {
            lossless_d4_armed = lossless_d4_variant;
        }
        /* Canon (FF2FEC38) waits for JpCoreCompleteCBR, which stores the
         * output size at +0x34, or JpCoreErrorCBR (+0x38); WR1 itself does
         * not complete when the output is smaller than its buffer (T3-M18) */
        int t0 = get_ms_clock();
        while (!MEM(ttj4_state + 0x34) && !MEM(ttj4_state + 0x38))
        {
            if (t_rel < 0 && lossless_d4_armed == 1)
            {
                t_rel = get_ms_clock() - t0;
            }
            if (get_ms_clock() - t0 > 1000)
            {
                err = 1;
                break;
            }
            msleep(1);
        }
        if (MEM(ttj4_state + 0x38))
        {
            err = 1;
        }
        if (t_rel < 0 && lossless_d4_armed == 1)
        {
            t_rel = get_ms_clock() - t0;
        }
        lossless_d4_armed = 0;
        lossless_d4_diag[9] = t_rel;
        lossless_d4_diag[0] = MEM(ttj4_state + 0x34);
        lossless_d4_diag[1] = MEM(ttj4_state + 0x38);
        lossless_d4_diag[2] = edmac_get_pointer(TTL_Args.RD1_Channel);
        lossless_d4_diag[3] = src_adjusted;
        lossless_d4_diag[4] = edmac_get_pointer(TTL_Args.WR1_Channel);
        lossless_d4_diag[5] = ((uint32_t) WR1_Address) & 0x1FFFFFFF;
        lossless_d4_diag[6] = edmac_get_state(TTL_Args.RD1_Channel);
        lossless_d4_diag[7] = edmac_get_state(TTL_Args.WR1_Channel);
        lossless_d4_diag[8] = get_ms_clock() - t0;
    }
    else
    {
        err = take_semaphore(lossless_sem, 1000);
    }

    if (verbose >= 2)
    {
        uint32_t stop_time = get_us_clock();
        printf("[TTL] Elapsed time: %d us\n", (int)(stop_time - start_time));
    }

    /* stop processing; this will report output size */
    uint32_t output_size = 0;
    if (ttj_d4)
    {
        if (err)
        {
            /* not completed: stop both channels before Canon's Stop
             * clears them, so nothing keeps writing */
            AbortEDmac(TTL_Args.RD1_Channel);
            AbortEDmac(TTL_Args.WR1_Channel);
        }
        else if (d4_direct)
        {
            /* RABBIT may not read the whole input (its sample format is
             * what the test finds out): stop the read side */
            AbortEDmac(TTL_Args.RD1_Channel);
        }
        TTL_Stop(&TTL_Args);
        output_size = MEM(ttj4_state + 0x34);
        TTJ4_Finish(d4_direct ? ttj4_lock_direct : TTL_ResLock);
    }
    else
    {
        TTL_Stop(&TTL_Args);
        TTL_Finish(TTL_ResLock, &TTL_Args, &output_size);
    }

    if (verbose >= 1)
    {
        /* compute input size (uncompressed) */
        uint32_t input_size = RD1_info.xb * (RD1_info.yb + 1);

        int ratio_x100 = output_size * 10000.0 / input_size;
        printf("[TTL] Output size : %s (%s%d.%02d%%)\n", format_memory_size(output_size), FMT_FIXEDPOINT2(ratio_x100));
    }

    if (err)
    {
        return -2;
    }

    /* do we have valid JPEG data in the output buffer? */
    if (WR1_Address && MEM(WR1_Address) != 0xC4FFD8FF)
    {
        return -3;
    }

    return output_size;
}

int lossless_live_stream()
{
    return ttj_d4;
}

/* Lossless compression of every LiveView frame, 1100D 1.0.5
 * (doc/1100D/LOSSLESS.md; tests T3-M28..M31).
 *
 * The encoder (RABBIT route 0x12 -> JPCORE -> WR1) compresses the
 * LiveView raw stream itself; RABBIT is held in reset after Canon's
 * Start and released at a frame start (vsync), so it takes exactly that
 * frame.  For the next frame it must be restarted, and only a restart
 * that unlocks and locks the engine resources works (T3-M31: 50 of 50
 * frames at 25 fps): lock / unlock power-cycles RABBIT and JPCORE
 * (FF1D7B74 -> Canon's power control FF1D6EEC / FF1D6F98 clock-gates a
 * block when its client count reaches 0; both are 0 in LiveView) and
 * resets the EDMAC channels.  Restarting by registers alone gives the
 * JPEG header and no pixels (T3-M28..M30).  So at each vsync after a
 * frame is done: Stop (FF2FE1CC), unlock, lock, Prepare (FF2FE5B8),
 * CBRs, Start (FF2FE2E0, RABBIT stays in reset), release.  About 0.8 ms
 * in Canon's Evf task, where ML's CBR_VSYNC runs (T3-M31).
 *
 * The read DMA (RD1) is not started: route 0x12 does not use its data
 * (T3-M19), and it would read a whole frame from memory each frame
 * (about 63 MB/s at 25 fps).  If a run does not complete its first frame
 * without it, it is turned on (drain_src, if given) and the frame
 * restarted; lossless_live_diag[8] says so.
 *
 * Crop (T3-M34): the encoder cannot crop (it counts pixels, T3-M19), so
 * a smaller frame comes from Canon's raw window, C0F06084 (first line |
 * first column) / C0F06088 (last line | last column), columns in 2-pixel
 * units, applied with C0F06000 = 1 (the C0F06 block's coherent update,
 * as in Canon's list FF6EC380 and ML's FPS override).  It crops the
 * stream at the sensor interface, so the encoder and ML's raw copy both
 * get the window (black level unchanged).  Width a multiple of 8 (1428
 * stopped the stream), start column and line even (Bayer).  Canon's
 * LiveView then sees an engine error at every frame and its display
 * stays frozen: the Evf history is cleared at every vsync while the
 * window is set, and Canon's window is restored at the end.
 *
 * Output: one memory suite, created at begin, whose single chunk is
 * pointed at each frame's buffer (PackMem FF4129CC reads only the
 * chunk's size, +0x0C, and address, +0x18: FF071B2C, FF071B5C), so
 * nothing is allocated per frame. */

/* frames, vsyncs a frame was still busy, vsyncs without an output
 * buffer, restart errors, longest restart (us), last restart (us),
 * frames Canon's Evf saw as engine errors, stalled (1: a frame not done
 * after 3 vsyncs; 2: our resources taken by someone else), RD1 turned
 * on (T3-M32: whether the encoder needs it) */
uint32_t lossless_live_diag[9];

/* the first JPCORE error code of a run, 0 if none: what JpCoreErrorCBR
 * (FF2FE574) gets and stores at ttj4_state + 0x38, the low byte of
 * JPCORE + 0x20 (interrupt handler FF1D5D20).  T3-M38: every frame with a
 * replaced Huffman table ended this way; the code says why. */
uint32_t lossless_live_err_code;

static void * (*d4_frame_cbr)(void * done, int size, int err) = NULL;
static struct memSuite * d4_suite = NULL;
static struct memChunk * d4_chunk = NULL;
static void * d4_drain = NULL;
static int d4_rd1 = 0;
static volatile int d4_cont = 0;        /* 1 running, 2 stopping */
static void * volatile d4_dst = NULL;   /* buffer being written, NULL none */
static int d4_busy = 0;                 /* vsyncs the current frame is busy */
static volatile int d4_stalled = 0;
/* Canon's raw window, saved while ours is set (d4_win_on) */
static uint32_t d4_win_canon[2];
static uint32_t d4_win_ours[2];
static volatile int d4_win_on = 0;

/* 1100D: the raw window's line count for the next lossless_live_begin,
 * or 0 for the encoded height.  Canon's display stops when the window
 * has fewer lines than Canon's own (T3-M61), and the sensor's x5 mode has
 * no rows beyond Canon's 766 (T3-M46), whose top ~46 are border.  So
 * mlv_lite's x5 view keeps Canon's line count and starts the window at
 * the first recorded line; crop_rec's taller stream gives the lines past
 * the sensor's rows (empty).  The window may end up to 64 lines past
 * Canon's frame; the stream must reach that far, or the window ends
 * with it (T3-M66).  The encoder must then take all the window's rows,
 * or Canon's display stops too (T3-M67). */
int lossless_live_win_lines = 0;

/* Canon's evfReadOutDoneInterrupt (FF0F89E8, EvfState input 5 in state 5)
 * shifts a 1 into ctx + 0x28 for each frame with an engine error (VRAM
 * path check FF26B23C fails: "[PATH] Path Incomplete") and asserts at 32
 * in a row (EvfState.c:1190, T3-M28 crash, when RABBIT kept LiveView's
 * stream).  Since the power-cycled restart Canon sees no such frames
 * (T3-M31: 0), but one stuck frame must not take the camera down, so the
 * history is cleared at every frame of a run.  ML's CBR_VSYNC runs right
 * after that handler, in the same state transition (src/state-object.c).
 * Context: registered by evfInit (FF0F7A78) with FF10B4A8:
 * MEM(0x505C) + 0x1408 = FF0F79A4 (its callback), + 0x140C = context. */
static void d4_evf_clear()
{
    uint32_t base = MEM(0x505C);
    if (!base || MEM(base + 0x1408) != 0xFF0F79A4)
    {
        return;
    }
    uint32_t ctx = MEM(base + 0x140C);
    if (!ctx)
    {
        return;
    }
    if (MEM(ctx + 0x28) & 1)
    {
        lossless_live_diag[6]++;
    }
    MEM(ctx + 0x28) = 0;
}

/* Called from the vsync callback (Canon's Evf task).  Never waits: the
 * lock is taken only when none of our resources is held by anyone else
 * (LockEngineResources would wait forever otherwise). */
static int d4_restart(void * dst)
{
    uint32_t t0 = (uint32_t) get_us_clock();
    d4_busy = 0;
    AbortEDmac(TTL_Args.RD1_Channel);
    AbortEDmac(TTL_Args.WR1_Channel);
    TTL_Stop(&TTL_Args);
    TTJ4_Finish(ttj4_lock_direct);
    for (int i = 0; i < COUNT(ttj4_res_direct); i++)
    {
        if (lossless_d4_res_locked(ttj4_res_direct[i]) != 0)
        {
            goto taken;
        }
    }
    if (LockEngineResources(ttj4_lock_direct) & 1)
    {
        goto taken;
    }
    d4_chunk->memory_address = dst;
    TTL_Args.WR1_MemSuite = d4_suite;
    TTL_Args.RD1_Address = d4_rd1 ? d4_rd1_addr : 0;
    MEM(ttj4_state + 0x34) = 0;
    MEM(ttj4_state + 0x38) = 0;
    TTJ4_Prepare(&TTL_Args);
    if (d4_rd1)
    {
        SetEDmac(TTL_Args.RD1_Channel, d4_rd1_addr, &d4_rd1_info, TTL_Args.RD1_Flags);
    }
    TTL_RegisterCBR(4, TTJ4_NopCBR, 0);
    TTL_RegisterCBR(0, TTJ4_NopCBR, 0);
    /* pre list of variant 5: RABBIT stays in reset until released */
    TTL_Start(&TTL_Args);
    d4_dst = dst;
    EngDrvOut(0xC0F13060, 0);

    uint32_t dt = (uint32_t) get_us_clock() - t0;
    lossless_live_diag[5] = dt;
    lossless_live_diag[4] = MAX(lossless_live_diag[4], dt);
    return 0;

taken:
    lossless_live_diag[3]++;
    lossless_live_diag[7] = 2;
    d4_stalled = 1;
    d4_dst = NULL;
    /* hand the buffer back (no frame will come; the returned one is
     * not used) */
    d4_frame_cbr(dst, 0, 2);
    return -1;
}

/* Sets Canon's raw window to (x, y, width, height) of the LiveView raw
 * frame it has set now, or leaves it when that is the whole frame.
 * Returns 0, or -1 when the request does not fit (see above). */
static int d4_set_window(int x, int y, int width, int height)
{
    uint32_t a = shamem_read(0xC0F06084);
    uint32_t b = shamem_read(0xC0F06088);
    int full_w = ((b & 0xFFFF) - (a & 0xFFFF)) * 2;
    int full_h = (b >> 16) - (a >> 16);
    int win_h = lossless_live_win_lines ? lossless_live_win_lines : height;
    int max_h = lossless_live_win_lines ? full_h + 64 : full_h;
    if (x == 0 && y == 0 && width == full_w && (win_h == full_h || win_h == (full_h & ~1)))
    {
        return 0;
    }
    if ((x | y | height) & 1 || (width & 7) || x < 0 || y < 0
        || x + width > full_w || win_h < height || y + win_h > max_h)
    {
        return -1;
    }
    d4_win_canon[0] = a;
    d4_win_canon[1] = b;
    uint32_t line0 = (a >> 16) + y;
    uint32_t col0 = (a & 0xFFFF) + x / 2;
    d4_win_ours[0] = (line0 << 16) | col0;
    d4_win_ours[1] = ((line0 + win_h) << 16) | (col0 + width / 2);
    d4_win_on = 1;
    EngDrvOut(0xC0F06084, d4_win_ours[0]);
    EngDrvOut(0xC0F06088, d4_win_ours[1]);
    EngDrvOut(0xC0F06000, 1);
    /* the frames in progress finish with the old window */
    msleep(100);
    return 0;
}

static void d4_restore_window()
{
    if (!d4_win_on)
    {
        return;
    }
    EngDrvOut(0xC0F06084, d4_win_canon[0]);
    EngDrvOut(0xC0F06088, d4_win_canon[1]);
    EngDrvOut(0xC0F06000, 1);
    /* Evf errors until the full frame comes back: keep clearing */
    msleep(100);
    d4_win_on = 0;
}

/* The LiveView buffer Canon shows (1100D: YUV422_LV_BUFFER_DISPLAY_ADDR,
 * 0x2438, consts.h), for mlv_lite's preview while Canon's display is
 * frozen by a crop; NULL elsewhere */
void * lossless_live_shown_buffer()
{
    return ttj_d4 ? (void *) MEM(0x2438) : NULL;
}

/* Showing our own image instead of Canon's LiveView buffers (mlv_lite's
 * preview in x5, where Canon keeps displaying its pink frames while the
 * encoder takes the stream; T3-M42).  Canon's DisplayState (MEM(0x2428))
 * shows a buffer in two inputs: 19 stores its address at 0x2438, 20
 * programs the display from 0x2438 (ROM, T3-M26).  Another address
 * written there just before input 20 is what is shown: ML's display
 * filters do so (src/state-object.c), and so did T3-M26's hold, seen on
 * the LCD.  The hook is chained in front of ML's own (StateTransition at
 * +0x0C) while an image is shown. */
static void * volatile d4_show_buf = NULL;
static int (*d4_disp_next)(void *, int, int, int, int) = NULL;

static int d4_disp_hook(void * self, int x, int input, int z, int t)
{
    void * buf = d4_show_buf;
    if (input == 20 && buf)
    {
        MEM(0x2438) = (uint32_t) buf;
    }
    return d4_disp_next(self, x, input, z, t);
}

/* buf: a LiveView-sized UYVY image (1100D: 720x240), shown from the
 * next display update on; NULL: Canon's buffers again.  Returns 0 if the
 * hook is in place (or removed), -1 if not (not a DIGIC 4 lossless cam,
 * or DisplayState not as expected: nothing changed then). */
int lossless_live_show(void * buf)
{
    if (!ttj_d4)
    {
        return -1;
    }
    uint32_t obj = MEM(0x2428);
    if (!obj || !streq((char *) MEM(obj), "StateObject")
             || !streq((char *) MEM(obj + 4), "DisplayState"))
    {
        return -1;
    }
    uint32_t cur = MEM(obj + 0x0C);
    if (buf)
    {
        d4_show_buf = buf;
        if (cur != (uint32_t) d4_disp_hook)
        {
            d4_disp_next = (void *) cur;
            MEM(obj + 0x0C) = (uint32_t) d4_disp_hook;
        }
        return 0;
    }
    if (cur == (uint32_t) d4_disp_hook)
    {
        MEM(obj + 0x0C) = (uint32_t) d4_disp_next;
    }
    /* the hook may be running right now: it reads d4_show_buf once */
    d4_show_buf = NULL;
    return 0;
}

/* 1 while Canon's raw window is ours, or none is set; 0 when Canon
 * has written its own since (a LiveView mode change): stop then */
int lossless_live_window_ok()
{
    return !d4_win_on
        || (shamem_read(0xC0F06084) == d4_win_ours[0]
            && shamem_read(0xC0F06088) == d4_win_ours[1]);
}

/* Starts a run.  dst: the first frame's buffer, dst_size: the size of
 * every frame buffer (a multiple of 4096; JPCORE output is never larger
 * than the 14-bit input, about 2/3 of it).  x, y, width x height: the
 * part of the LiveView raw frame to compress (the whole frame: 0, 0 and
 * its size with an even height; anything else sets Canon's raw window:
 * x, y, height even, width a multiple of 8).  drain_src: NULL, or a buffer of
 * width x height 14-bit pixels for the RD1 fallback.
 * frame_cbr is called from lossless_live_vsync() (the caller's
 * CBR_VSYNC, Canon's Evf task) when a frame is done (its buffer, output
 * size, err: 1 JPCORE error, 2 aborted or stalled; the buffer may be
 * reused after the call), or with done NULL when the encoder is idle;
 * it returns the next frame's buffer, or NULL to skip a frame.  It must
 * not wait.  Called from a task; returns 0, or negative on error. */
int lossless_live_begin(int x, int y, int width, int height, void * dst, int dst_size,
    void * drain_src, void * (*frame_cbr)(void * done, int size, int err))
{
    if (!ttj_d4 || d4_cont || d4_win_on || (dst_size & 0xFFF))
    {
        return -1;
    }
    memset(lossless_live_diag, 0, sizeof(lossless_live_diag));
    lossless_live_err_code = 0;
    d4_suite = CreateMemorySuite(dst, dst_size, 0);
    if (!d4_suite)
    {
        return -1;
    }
    d4_chunk = GetFirstChunkFromSuite(d4_suite);
    if (!d4_chunk || d4_chunk->memory_address != dst
        || d4_set_huffman(lossless_live_huffman) < 0)
    {
        /* the layout PackMem reads (see above) is not what we patch,
         * or Canon's Huffman table is not where we expect it */
        DeleteMemorySuite(d4_suite);
        d4_suite = NULL;
        return -1;
    }
    if (d4_set_window(x, y, width, height) < 0)
    {
        /* a window that does not fit */
        d4_restore_huffman();
        DeleteMemorySuite(d4_suite);
        d4_suite = NULL;
        return -1;
    }
    d4_frame_cbr = frame_cbr;
    d4_drain = drain_src;
    d4_rd1 = 0;
    d4_busy = 0;
    d4_stalled = 0;
    lossless_d4_variant = 5;
    lossless_d4_in_bpp = 14;
    d4_cont_begin = 1;
    int r = lossless_compress_raw_rectangle(d4_suite, drain_src, width, 0, 0, width, height);
    d4_cont_begin = 0;
    if (r < 0)
    {
        d4_restore_window();
        d4_restore_huffman();
        DeleteMemorySuite(d4_suite);
        d4_suite = NULL;
        return r;
    }
    d4_dst = dst;
    d4_cont = 1;
    return 0;
}

/* Stops after the frame in progress (or aborts it after 200 ms, then
 * reports it with err 2).  Call from a task.  Returns the frames done. */
int lossless_live_end()
{
    if (!d4_cont)
    {
        return -1;
    }
    d4_cont = 2;
    for (int i = 0; i < 20 && (d4_dst || lossless_d4_armed >= 5); i++)
    {
        msleep(10);
    }
    AbortEDmac(TTL_Args.RD1_Channel);
    AbortEDmac(TTL_Args.WR1_Channel);
    void * aborted = d4_dst;
    d4_dst = NULL;
    lossless_d4_armed = 0;
    TTL_Stop(&TTL_Args);
    TTJ4_Finish(ttj4_lock_direct);
    d4_cont = 0;
    lossless_d4_variant = 0;
    if (aborted)
    {
        d4_frame_cbr(aborted, 0, 2);
    }
    d4_restore_window();
    d4_restore_huffman();
    DeleteMemorySuite(d4_suite);
    d4_suite = NULL;
    return lossless_live_diag[0];
}

/* Call from the CBR_VSYNC callback (Canon's Evf task, 1100D).  Releases
 * RABBIT for the first frame of a run, then hands each finished frame to
 * frame_cbr and restarts the encoder for the frame starting now. */
void lossless_live_vsync()
{
    if (!ttj_d4 || (!d4_cont && !lossless_d4_armed && !d4_win_on))
    {
        return;
    }
    d4_evf_clear();
    if (!d4_cont && !lossless_d4_armed)
    {
        /* only the window is set (before the first frame, after the end) */
        return;
    }
    if (lossless_d4_armed >= 5)
    {
        EngDrvOut(0xC0F13060, 0);
        lossless_d4_armed = 1;
        return;
    }
    if (!d4_cont)
    {
        return;
    }

    /* more than one module's vsync callback may call this (lossless.c
     * is shared, T3-M26): once per frame (40 ms) */
    static uint32_t last_us = 0;
    uint32_t now = (uint32_t) get_us_clock();
    if (now - last_us < 10000)
    {
        return;
    }
    last_us = now;

    if (d4_dst)
    {
        int size = MEM(ttj4_state + 0x34);
        int err = MEM(ttj4_state + 0x38) != 0;
        if (err && !lossless_live_err_code)
        {
            lossless_live_err_code = MEM(ttj4_state + 0x38);
        }
        if (!size && !err)
        {
            /* JPCORE finishes within the frame (T3-M22): busy means stuck */
            lossless_live_diag[1]++;
            if (++d4_busy < 3)
            {
                return;
            }
            if (!d4_rd1 && d4_drain && d4_cont == 1)
            {
                /* try again with the read DMA running */
                d4_rd1 = 1;
                lossless_live_diag[8] = 1;
                d4_restart(d4_dst);
                return;
            }
            d4_stalled = 1;
            lossless_live_diag[7] = 1;
            AbortEDmac(TTL_Args.WR1_Channel);
            void * stuck = d4_dst;
            d4_dst = NULL;
            d4_frame_cbr(stuck, 0, 2);
            return;
        }
        void * done = d4_dst;
        d4_dst = NULL;
        lossless_live_diag[0]++;
        void * next = d4_frame_cbr(done, size, err);
        if (d4_cont == 1 && next)
        {
            d4_restart(next);
        }
        else if (d4_cont == 1)
        {
            lossless_live_diag[2]++;
        }
        return;
    }
    if (d4_cont == 1 && !d4_stalled)
    {
        void * next = d4_frame_cbr(NULL, 0, 0);
        if (next)
        {
            d4_restart(next);
        }
        else
        {
            lossless_live_diag[2]++;
        }
    }
}

int lossless_compress_raw(struct raw_info * raw_info, struct memSuite * output_memsuite)
{
    return lossless_compress_raw_rectangle(
        output_memsuite, raw_info->buffer,
        raw_info->width, 0, 0,
        raw_info->width, raw_info->height
    );
}


/* decompression stuff wizardry goes here */
struct DecodeLossless_args
{
    void *address;
    int depth_type;
    int is_not_16bpp;
    int x_2;
    int x_1;
    int x_mul;
    int y_2;
    int ysize_raw;
    int y_mul;
};

static void (*Setup_DecodeLosslessRawPath) (struct DecodeLossless_args *args, void (*read_cbr)(int *), void (*done_cbr)(int *), int *cbr_ctx, int *a5) = NULL;
static void (*Start_DecodeLosslessPath) (struct memSuite *a1) = NULL;
static void (*Cleanup_DecodeLosslessPath) (void) = NULL;
static struct semaphore *decompress_sem = NULL;

static void decompress_init()
{
    /* now check for the needed decompression functions */
    if (is_camera("5D3", "1.1.3"))
    {
        Setup_DecodeLosslessRawPath = (void *) 0xFF3CB010;
        Start_DecodeLosslessPath    = (void *) 0xFF3CB0D8;
        Cleanup_DecodeLosslessPath  = (void *) 0xFF3CB23C;
    }

    if (is_camera("5D3", "1.2.3"))
    {
        Setup_DecodeLosslessRawPath = (void *) 0xff3d3f04;
        Start_DecodeLosslessPath    = (void *) 0xff3d3fcc;
        Cleanup_DecodeLosslessPath  = (void *) 0xff3d4130;
    }
    
    if (is_camera("700D", "1.1.5"))
    {
        Setup_DecodeLosslessRawPath = (void *) 0xFF4294DC;
        Start_DecodeLosslessPath    = (void *) 0xFF4295A4;
        Cleanup_DecodeLosslessPath  = (void *) 0xFF429708;
    }

    if (is_camera("650D", "1.0.4"))
    {
        Setup_DecodeLosslessRawPath = (void *) 0xFF4259F4;
        Start_DecodeLosslessPath    = (void *) 0xFF425ABC;
        Cleanup_DecodeLosslessPath  = (void *) 0xFF425C20;
    }

    if (is_camera("EOSM", "2.0.2"))
    {
        Setup_DecodeLosslessRawPath = (void *) 0xFF42DBD0;
        Start_DecodeLosslessPath    = (void *) 0xFF42DC98;
        Cleanup_DecodeLosslessPath  = (void *) 0xFF42DDFC;
    }

    if (is_camera("100D", "1.0.1"))
    {
        Setup_DecodeLosslessRawPath = (void *) 0xFF42F4C8;
        Start_DecodeLosslessPath    = (void *) 0xFF42F590;
        Cleanup_DecodeLosslessPath  = (void *) 0xFF42F6F4;
    }

    if (is_camera("6D", "1.1.6"))
    {
        Setup_DecodeLosslessRawPath = (void *) 0xFF409218;
        Start_DecodeLosslessPath    = (void *) 0xFF4092E0;
        Cleanup_DecodeLosslessPath  = (void *) 0xFF409444;
    }

    if (is_camera("70D", "1.1.2"))
    {
        Setup_DecodeLosslessRawPath = (void *) 0xFF4309A4;
        Start_DecodeLosslessPath    = (void *) 0xFF430A6C;
        Cleanup_DecodeLosslessPath  = (void *) 0xFF430BD0;
    }

    /* all functions known? having the semaphore is an indicator we can decompress */
    if (Setup_DecodeLosslessRawPath && Start_DecodeLosslessPath && Cleanup_DecodeLosslessPath)
    {
        decompress_sem = create_named_semaphore("decompress_sem", SEM_CREATE_LOCKED);
    }
}

/* this one is called when decompression is done */
static void DecodeLossless_DoneCBR(int *done)
{
    give_semaphore(decompress_sem);
}

/* the read cbr is not used */
static void DecodeLossless_ReadCBR(int *done)
{
}

/* 1100D 1.0.5 (doc/1100D/DECODE.md): Canon's RawDecodePath, FF2F9F74, one
 * blocking call: it locks its resources, decodes a lossless JPEG stream to
 * 14-bit packed raw, unlocks and returns 0, or JPCORE's error, or gives up
 * after 1 s.  It takes its register lists from a table that Canon fills at
 * startup (sdsActivate); the main list has one fixed frame size (4832 x 3228,
 * written in three vertical slices), so it gets a copy with ours.  It also
 * needs C0E00008 = 2, which it does not write itself (error 4 without), so
 * the start list gets a copy too.
 * Don't read JPCORE's registers after the call: the camera hangs. */
#define RAWDEC_1100D_FN     0xFF2F9F74
#define RAWDEC_1100D_TABLE  0x766D4     /* entry 0: list, start, -, stop, lock */
#define RAWDEC_1100D_LIST   0xFF5BCCE8
#define RAWDEC_1100D_START  0xFF5BCDF8

struct rawdec_1100d_args
{
    struct memSuite * src;  /* read by the EDMAC */
    void * dst;
    uint32_t size;          /* of the compressed data, for JPCORE (C0E00024) */
    uint8_t index;          /* table entry: 0 = full raw */
};

static uint32_t rawdec_list[2 * 64];
static uint32_t rawdec_start[2 * 8];

/* copy a register list; returns the number of words, or -1 if too long */
static int rawdec_copy_list(uint32_t * dst, int max, uint32_t rom_list)
{
    const uint32_t * rom = (const uint32_t *) rom_list;
    int n = 0;
    for (; rom[n] != 0xFFFFFFFF; n += 2)
    {
        /* room for one more pair and the end mark */
        if (n + 6 > max)
        {
            return -1;
        }
        dst[n] = rom[n];
        dst[n+1] = rom[n+1];
    }
    dst[n] = dst[n+1] = 0xFFFFFFFF;
    return n;
}

/* bytes up to and including the end of image marker, 0 if not found.
 * Word reads: the buffer is uncached. */
static int rawdec_jpeg_size(const uint8_t * stream, int max)
{
    const uint32_t * words = (const uint32_t *) stream;
    if ((uint32_t) stream & 3)
    {
        return 0;
    }
    for (int i = 0; i < max / 4; i++)
    {
        uint32_t x = ~words[i];
        if ((x - 0x01010101) & ~x & 0x80808080)     /* a byte is 0xFF */
        {
            for (int j = i * 4; j < i * 4 + 4 && j + 1 < max; j++)
            {
                if (stream[j] == 0xFF && stream[j+1] == 0xD9)
                {
                    return j + 2;
                }
            }
        }
    }
    return 0;
}

static int rawdec_1100d(struct memSuite * src, void * dst, int width, int height)
{
    /* the frame header (SOF3) must have the size the registers get, or the
     * path waits for data that never comes */
    uint8_t * stream = GetMemoryAddressOfMemoryChunk(GetFirstChunkFromSuite(src));
    int sof_w = 0, sof_h = 0;
    for (int i = 0; i < 512; i++)
    {
        if (stream[i] == 0xFF && stream[i+1] == 0xC3)
        {
            sof_h = (stream[i+5] << 8) | stream[i+6];
            sof_w = ((stream[i+7] << 8) | stream[i+8]) * stream[i+9];
            break;
        }
    }

    /* 14-bit packed lines, an even number of bytes */
    int pitch = width * 14 / 8;
    if (sof_w != width || sof_h != height || (width % 8) || width > 4832 || height > 3228)
    {
        printf("rawdec: %dx%d, stream %dx%d\n", width, height, sof_w, sof_h);
        return -1;
    }

    int data_size = rawdec_jpeg_size(stream, GetSizeOfMemorySuite(src));
    if (!data_size)
    {
        printf("rawdec: no end of image\n");
        return -1;
    }

    uint32_t list = MEM(RAWDEC_1100D_TABLE);
    uint32_t start = MEM(RAWDEC_1100D_TABLE + 4);
    uint32_t lock = MEM(RAWDEC_1100D_TABLE + 0x10);
    if (list != RAWDEC_1100D_LIST || start != RAWDEC_1100D_START || !lock)
    {
        printf("rawdec: unexpected table\n");
        return -1;
    }

    int n = rawdec_copy_list(rawdec_list, COUNT(rawdec_list), list);
    int m = rawdec_copy_list(rawdec_start, COUNT(rawdec_start), start);
    if (n < 0 || m < 0)
    {
        return -1;
    }

    for (int i = 0; i < n; i += 2)
    {
        uint32_t reg = rawdec_list[i];
        if (reg == 0xC0F13068) rawdec_list[i+1] = ((height - 1) << 16) | (width - 1);
        /* write EDMAC 3: one slice, the whole frame */
        if (reg == 0xC0F0430C) rawdec_list[i+1] = 0;
        if (reg == 0xC0F04310) rawdec_list[i+1] = ((height - 1) << 16) | pitch;
        if (reg >= 0xC0F04314 && reg <= 0xC0F04328) rawdec_list[i+1] = 0;
    }

    /* written after JPCORE's reset and before its start */
    rawdec_start[m] = 0xC0E00008;
    rawdec_start[m+1] = 2;
    rawdec_start[m+2] = rawdec_start[m+3] = 0xFFFFFFFF;

    /* LockEngineResources would wait forever for a resource someone else
     * holds; the lock list is FF5BCCCC */
    static const uint32_t res[] = {
        0x10002, 0x3, 0x30005, 0x20000, 0x5001b, 0xa0000, 0x90000
    };
    for (int i = 0; i < COUNT(res); i++)
    {
        if (lossless_d4_res_locked(res[i]) == 1)
        {
            printf("rawdec: resource %x taken\n", res[i]);
            return -1;
        }
    }

    struct rawdec_1100d_args args = {
        .src   = src,
        .dst   = dst,
        .size  = data_size,
        .index = 0,
    };
    int (*decode)(struct rawdec_1100d_args *) = (void *) RAWDEC_1100D_FN;

    MEM(RAWDEC_1100D_TABLE) = (uint32_t) rawdec_list;
    MEM(RAWDEC_1100D_TABLE + 4) = (uint32_t) rawdec_start;
    int err = decode(&args);
    MEM(RAWDEC_1100D_TABLE) = list;
    MEM(RAWDEC_1100D_TABLE + 4) = start;

    if (err)
    {
        printf("rawdec: error %x\n", err);
        return -1;
    }
    return 0;
}

int lossless_decompress_raw(
    struct memSuite * src, void * dst,
    int width, int height,
    int output_bpp
)
{
    if (is_camera("1100D", "1.0.5"))
    {
        /* 14-bit output only */
        return (output_bpp == 14) ? rawdec_1100d(src, dst, width, height) : -1;
    }

    if (!decompress_sem)
    {
        return -1;
    }

    struct DecodeLossless_args decode_opts;

    decode_opts.address = dst;
    decode_opts.depth_type = 4;
    decode_opts.is_not_16bpp = (output_bpp == 16) ? 0 : 1;
    decode_opts.x_1 = width;
    decode_opts.x_2 = 0;
    decode_opts.x_mul = 0;
    decode_opts.ysize_raw = height;
    decode_opts.y_2 = 0;
    decode_opts.y_mul = 0;
    
    /* we dont use that one */
    int done = 0;
    Setup_DecodeLosslessRawPath(&decode_opts, DecodeLossless_ReadCBR, DecodeLossless_DoneCBR, &done, &done);
    Start_DecodeLosslessPath(src);
    
    /* wait for decompression to finish */
    take_semaphore(decompress_sem, 0);
    
    /* clean up */
    Cleanup_DecodeLosslessPath();

    return 0;
}
