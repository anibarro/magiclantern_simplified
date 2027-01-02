/* Manual SD Cube selection/loading and post-shot diagnostics. The parser and
 * RGB16 table are CPU-only; only the final native4096 bytes go to Canon DMA. */
#include "dryos.h"
#include "fileprefix.h"
#include "xpan-cube.h"
#include "xpan-native-cube.h"
#include "lens.h"
#include "picstyle.h"
#include "config.h"

#define MAX_CUBE_FILE_BYTES (4u*1024u*1024u)
#include "xpan-lut-list.inc"
static enum xpan_cube_list_state list_state=XPAN_CUBE_LIST_UNSCANNED;
/* Persist name identity, so directory ordering changes do not select a different look. */
static CONFIG_INT("xpan.cube.name",cube_saved_name,0);
static unsigned cube_name_hash(const char *s)
{
    unsigned h=2166136261u;
    while (*s) h=(h^(unsigned char)*s++)*16777619u;
    return h;
}
static uint16_t *cube_rgb;
static struct xpan_lut cube;
static int cube_valid,cube_identity,cube_kelvin,cube_iso,cube_mono;
static unsigned cube_revision;
static struct card_info *cached_card;
static char cached_name[CUBE_NAME_BYTES];
static uint32_t cube_hash,cube_bytes,cube_load_ms,cube_reused;
static char cube_status[96]="Select a Cube for EOS M Neutral v1";
/* Record setup in the menu worker, never call Canon custom-function getters
 * from the transfer hook. Values describe arming time, not a RAW decoder preset. */
static struct {
    int sharpness,contrast,saturation,tone,alo,htp,matches;
    unsigned wb,kelvin;
    int wb_gm,wb_ba;
} base_at_arm;

const char *xpan_native_cube_base_advice(void)
{
    if (lens_info.raw_picstyle!=0x84) return "Set Canon style to Neutral";
    if (picstyle_get_current_contrast()!=0 ||
        picstyle_get_current_saturation()!=0 || picstyle_get_current_color_tone()!=0)
        return "Set Neutral Contrast/Sat/Tone to 0";
    if (get_alo()!=ALO_OFF) return "Set Canon ALO to OFF";
    if (get_htp()!=0) return "Set Canon HTP to OFF";
    return NULL;
}

void xpan_native_cube_record_base(void)
{
    base_at_arm.sharpness=picstyle_get_current_sharpness();
    base_at_arm.contrast=picstyle_get_current_contrast();
    base_at_arm.saturation=picstyle_get_current_saturation();
    base_at_arm.tone=picstyle_get_current_color_tone();
    base_at_arm.alo=get_alo(); base_at_arm.htp=get_htp();
    /* Matching the recommended reference setup is logged, not enforced. This
     * keeps previously working ALO/HTP/custom-adjustment captures available. */
    base_at_arm.matches=lens_info.raw_picstyle==0x84 &&
        !base_at_arm.contrast && !base_at_arm.saturation && !base_at_arm.tone &&
        base_at_arm.alo==ALO_OFF && !base_at_arm.htp;
    base_at_arm.wb=lens_info.wb_mode; base_at_arm.kelvin=lens_info.kelvin;
    base_at_arm.wb_gm=lens_info.wbs_gm; base_at_arm.wb_ba=lens_info.wbs_ba;
}

const char *xpan_native_cube_filename(void)
{
    if (list_state==XPAN_CUBE_LIST_SCANNING) return "Scanning...";
    if (cube_count) return cube_names[cube_index];
    return list_state==XPAN_CUBE_LIST_EMPTY ? "No .cube files":
        list_state==XPAN_CUBE_LIST_UNAVAILABLE ? "LUT folder unavailable":"Not scanned yet";
}
/* Name the queued wheel/menu steps will select, from the RAM catalogue only:
 * the HUD shows it before the worker has picked the request up. */
const char *xpan_native_cube_filename_after(int delta,int live_delta)
{
    if (list_state!=XPAN_CUBE_LIST_READY || !cube_count) return xpan_native_cube_filename();
    return cube_names[cube_step(cube_step(cube_index,delta,0),live_delta,1)];
}
/* The Live View choice (menu): one int per file, 1 = picked. */
int *xpan_native_cube_live(void) { return cube_live; }
unsigned xpan_native_cube_live_picked(void) { return cube_live_picked(); }
unsigned xpan_native_cube_live_reach(void) { return cube_count ? cube_live_reach():0; }
const char *xpan_native_cube_name(unsigned i) { return i<cube_count ? cube_names[i]:""; }
/* White balance the loaded Cube is made for (Kelvin), 0: not defined. */
int xpan_native_cube_kelvin(void) { return cube_valid ? cube_kelvin:0; }
/* Speed of the film the loaded Cube is made for (ISO), 0: not defined. */
int xpan_native_cube_iso(void) { return cube_valid ? cube_iso:0; }
int xpan_native_cube_mono(void) { return cube_valid && cube_mono; }
/* Name of the Cube whose table is loaded (empty when none). */
const char *xpan_native_cube_loaded_name(void) { return cube_valid ? cached_name:""; }
unsigned xpan_native_cube_file_count(void) { return cube_count; }
enum xpan_cube_list_state xpan_native_cube_list_state(void) { return list_state; }
void xpan_native_cube_invalidate(void) { cube_valid=0; }
const char *xpan_native_cube_status(void) { return cube_status; }
const struct xpan_lut *xpan_native_cube_table(void) { return cube_valid ? &cube:NULL; }
int xpan_native_cube_identity(void) { return cube_valid && cube_identity; }
unsigned xpan_native_cube_revision(void) { return cube_valid ? cube_revision:0; }

/* Without .cube / .CUB and without the "~N" of a FAT32 8.3 alias
 * (MONO~1.CUB -> MONO). */
static void cube_strip(char *name)
{
    unsigned n=strlen(name);
    if (n>=5 && !strcasecmp(name+n-5,".cube")) n-=5;
    else if (n>=4 && !strcasecmp(name+n-4,".cub")) n-=4;
    name[n]=0;
    unsigned d=n;
    while (d>0 && name[d-1]>='0' && name[d-1]<='9') d--;
    if (d<n && d>=2 && name[d-1]=='~') name[d-1]=0;
}
/* Display form of a Cube file name. */
void xpan_cube_display_name(char *name,unsigned size)
{
    const char *title=cube_title(name);
    if (title) snprintf(name,size,"%s",title);
    else cube_strip(name);
}
/* Read the name to show of one file. Returns 1 while there may be more: one a
 * call, so that nothing has to wait for 64. The LUT in use needs none of this,
 * its name is taken while it loads. */
int xpan_native_cube_read_title(struct card_info *card)
{
    int i=card && list_state==XPAN_CUBE_LIST_READY ? cube_title_next():-1;
    if (i<0) return 0;
    char path[FIO_MAX_PATH_LENGTH];
    const int size=CUBE_HEAD_BYTES;
    int bytes=0;
    snprintf(path,sizeof(path),"%s:/ML/XPAN/LUTS/%s",card->drive_letter,cube_names[i]);
    char *text=fio_malloc(size);
    FILE *file=text ? FIO_OpenFile(path,O_RDONLY|O_SYNC):NULL;
    if (file) { bytes=FIO_ReadFile(file,text,size); FIO_CloseFile(file); }
    cube_read_title(i,text ? text:"",bytes>0 && bytes<=size ? bytes:0);
    if (text) fio_free(text);
    return 1;
}
/* FAT32 cards: Canon's file system only knows the 8.3 alias of a long name,
 * and a .cube extension already makes a name long. The alias is usually the
 * first 6 characters of the name + "~N" + .CUB, but N depends on the other
 * files in the folder (CINEON~2.CUB) and Windows hashes very short names
 * (BW.cube -> BW2BCE~1.CUB). So XPan opens dir+name, or else the first .CUB
 * in dir whose name starts with the name's first 6 characters (3 or more)
 * and "~". Returns the file size, 0 if none; path holds the name used. */
static uint32_t cube_resolve(char *path, unsigned size, const char *dir, const char *name)
{
    uint32_t bytes=0;
    snprintf(path,size,"%s%s",dir,name);
    if (!FIO_GetFileSize(path,&bytes) && bytes) return bytes;
    unsigned base=0;
    while (name[base] && name[base]!='.') base++;
    if (base<3) return 0;
    if (base>6) base=6;
    struct fio_file file;
    struct fio_dirent *d=FIO_FindFirstEx(dir,&file);
    if (!d || IS_ERROR(d)) return 0;
    uint32_t found=0;
    do {
        unsigned n=strlen(file.name);
        if ((file.mode&ATTR_DIRECTORY) || n<base+5 || strcasecmp(file.name+n-4,".cub") ||
            file.name[base]!='~') continue;
        unsigned i=0;
        while (i<base && (file.name[i]|0x20)==(name[i]|0x20)) i++;   /* ASCII, any case */
        if (i<base) continue;
        snprintf(path,size,"%s%s",dir,file.name);
        bytes=0;
        if (!FIO_GetFileSize(path,&bytes) && bytes) { found=bytes; break; }
    } while (!FIO_FindNextEx(d,&file));
    FIO_FindClose(d);
    return found;
}

/* ML/SETTINGS/XPANLUTS.TXT, on the card because it is about its files. No
 * file: nothing picked. An 8.3 name, FAT32 cards open no other. */
static void cube_live_path(char *path,unsigned size,struct card_info *card)
{
    snprintf(path,size,"%s:/ML/SETTINGS/XPANLUTS.TXT",card->drive_letter);
}
static void cube_live_load(struct card_info *card)
{
    char path[FIO_MAX_PATH_LENGTH];
    int bytes=0;
    cube_live_path(path,sizeof(path),card);
    char *text=(char *)read_entire_file(path,&bytes);
    cube_live_parse(text ? text:"",text ? bytes:0);
    if (text) fio_free(text);
}
void xpan_native_cube_live_save(struct card_info *card)
{
    /* While the folder can't be read there is no list: keep the file. */
    if (!card || list_state!=XPAN_CUBE_LIST_READY) return;
    char path[FIO_MAX_PATH_LENGTH];
    cube_live_path(path,sizeof(path),card);
    unsigned size=MAX_CUBES*CUBE_NAME_BYTES,ok=0;
    if (!cube_live_picked()) {
        uint32_t bytes=0;
        if (!FIO_GetFileSize(path,&bytes)) FIO_RemoveFile(path);
        return;
    }
    char *text=fio_malloc(size);
    FILE *file=text ? FIO_CreateFile(path):NULL;
    if (file) {
        unsigned bytes=cube_live_text(text,size);
        ok=FIO_WriteFile(file,text,bytes)==(int)bytes;
        FIO_CloseFile(file);
    }
    if (text) fio_free(text);
    if (!ok) snprintf(cube_status,sizeof(cube_status),"Live View LUTs not saved");
}

/* delta: through all files (menu); live_delta: through those Live View
 * offers. Both at once only if the two were used within one worker pass. */
int xpan_native_cube_select(struct card_info *card,int delta,int live_delta,int refresh)
{
    if (!card) {
        list_state=XPAN_CUBE_LIST_UNAVAILABLE;
        snprintf(cube_status,sizeof(cube_status),"No ML card"); return 0;
    }
    if (!cube_count || refresh) {
        char previous[CUBE_NAME_BYTES],path[FIO_MAX_PATH_LENGTH];
        snprintf(previous,sizeof(previous),"%s",cube_count ? cube_names[cube_index]:"IDENT.cube");
        cube_strip(previous);
        /* Browsing must not invalidate a table a Canon transfer may be using.
         * cached_name still lets the later loader detect a changed selection. */
        list_state=XPAN_CUBE_LIST_SCANNING;
        cube_count=cube_index=0;
        memset(cube_titles,0,sizeof(cube_titles));
        snprintf(path,sizeof(path),"%s:/ML/XPAN/LUTS/",card->drive_letter);
        struct fio_file file;
        struct fio_dirent *dir=FIO_FindFirstEx(path,&file);
        if (!dir || IS_ERROR(dir)) {
            list_state=XPAN_CUBE_LIST_UNAVAILABLE;
            snprintf(cube_status,sizeof(cube_status),"Cannot read %s",path); return 0;
        }
        unsigned visited=0;
        do {
            /* Bound both directory work and persistent list storage. */
            if (++visited>256 || cube_count>=MAX_CUBES) break;
            /* .cube, or .CUB: on FAT32 Canon lists only the 8.3 alias of a long
             * name (KODAK.cube -> KODAK~1.CUB). The alias opens normally. */
            unsigned length=strlen(file.name);
            int cube=length>=6 && !strcasecmp(file.name+length-5,".cube");
            int alias=length>=5 && !strcasecmp(file.name+length-4,".cub");
            if ((file.mode&ATTR_DIRECTORY) || length>=CUBE_NAME_BYTES ||
                !(cube || alias) || file.name[0]=='.') continue;
            int valid=1;
            for (unsigned i=0; i<length; i++)
                if ((unsigned char)file.name[i]<32 || (unsigned char)file.name[i]>126 ||
                    file.name[i]=='/' || file.name[i]=='\\' || file.name[i]==':') valid=0;
            if (!valid) continue;
            snprintf(cube_names[cube_count++],CUBE_NAME_BYTES,"%s",file.name);
        } while (!FIO_FindNextEx(dir,&file));
        FIO_FindClose(dir);
        for (unsigned i=0; i<cube_count; i++) for (unsigned j=i+1; j<cube_count; j++)
            if (strcasecmp(cube_names[i],cube_names[j])>0) {
                char temp[CUBE_NAME_BYTES];
                memcpy(temp,cube_names[i],sizeof(temp));
                memcpy(cube_names[i],cube_names[j],sizeof(temp));
                memcpy(cube_names[j],temp,sizeof(temp));
            }
        cube_live_load(card);
        for (unsigned i=0; i<cube_count; i++) {
            char shown[CUBE_NAME_BYTES];
            snprintf(shown,sizeof(shown),"%s",cube_names[i]);
            cube_strip(shown);
            if ((cube_saved_name && cube_name_hash(cube_names[i])==(unsigned)cube_saved_name) ||
                (!cube_saved_name && !strcasecmp(previous,shown))) cube_index=i;
        }
    } else cube_index=cube_step(cube_step(cube_index,delta,0),live_delta,1);
    list_state=cube_count ? XPAN_CUBE_LIST_READY:XPAN_CUBE_LIST_EMPTY;
    if (cube_count) cube_saved_name=cube_name_hash(cube_names[cube_index]);
    snprintf(cube_status,sizeof(cube_status),cube_count ? "Cube: %s":"No .cube files in ML/XPAN/LUTS",
        cube_count ? cube_names[cube_index]:"");
    return cube_count!=0;
}

/* Read a whole Cube file into the parser. Large card reads: thousands of
 * small ones cost more than the data. The text is parsed from a cached copy. */
#define CUBE_IO_BYTES 65536u
static const char *cube_read(FILE *file,uint32_t bytes,struct xpan_cube_parser *parser,
    uint32_t *hash,struct card_info *card,volatile int *cancel)
{
    uint32_t started=get_ms_clock(),chunk=CUBE_IO_BYTES;
    uint8_t *io=fio_malloc(chunk);
    if (!io) { chunk=4096; io=fio_malloc(chunk); }
    if (!io) return "Not enough memory for Cube";
    const char *error=NULL;
    char buffer[4096];
    for (uint32_t consumed=0; !error && consumed<bytes; ) {
        if (ml_shutdown_requested || (cancel && *cancel) || get_ml_card()!=card) { error="Cube load cancelled"; break; }
        if ((uint32_t)(get_ms_clock()-started)>10000) { error="Cube load exceeded10 seconds"; break; }
        uint32_t n=MIN(chunk,bytes-consumed);
        if (FIO_ReadFile(file,io,n)!=(int)n) { error="Short Cube read"; break; }
        for (uint32_t pos=0; pos<n; pos+=sizeof(buffer)) {
            unsigned part=MIN((uint32_t)sizeof(buffer),n-pos);
            memcpy(buffer,io+pos,part);
            if (hash && !consumed && !pos) cube_read_title(cube_index,buffer,MIN(part,CUBE_HEAD_BYTES));
            if (hash) for (unsigned i=0; i<part; i++) *hash=(*hash^(unsigned char)buffer[i])*16777619u;
            if (!xpan_cube_feed(parser,buffer,part)) { error="Invalid Cube"; break; }
        }
        consumed+=n;
    }
    fio_free(io);
    if (!error && !xpan_cube_finish(parser)) error="Invalid Cube";
    return error;
}

int xpan_native_cube_load(struct card_info *card,volatile int *cancel)
{
    if (!cube_count && !xpan_native_cube_select(card,0,0,1)) return 0;
    const char *name=cube_names[cube_index];
    if (cube_valid && cached_card==card && !strcmp(cached_name,name)) { cube_reused=1; return 1; }
    cube_valid=cube_reused=cube_identity=0;
    uint32_t started=get_ms_clock();
    char path[FIO_MAX_PATH_LENGTH];
    snprintf(path,sizeof(path),"%s:/ML/XPAN/LUTS/%s",card->drive_letter,name);
    if (FIO_GetFileSize(path,&cube_bytes) || !cube_bytes || cube_bytes>MAX_CUBE_FILE_BYTES) {
        snprintf(cube_status,sizeof(cube_status),"Cube missing or larger than4MiB"); return 0;
    }
    /* Allocate once on explicit use. Retain CPU-only RGB storage until power-off
     * so incomplete hook cleanup can never cause a lifetime race. */
    if (!cube_rgb) cube_rgb=malloc(XPAN_CUBE_MAX_COMPONENTS*sizeof(*cube_rgb));
    if (!cube_rgb) { snprintf(cube_status,sizeof(cube_status),"Not enough memory for Cube"); return 0; }
    FILE *file=FIO_OpenFile(path,O_RDONLY|O_SYNC);
    if (!file) { snprintf(cube_status,sizeof(cube_status),"Could not open Cube"); return 0; }
    struct xpan_cube_parser parser;
    xpan_cube_init(&parser,cube_rgb,XPAN_CUBE_MAX_COMPONENTS);
    cube_hash=2166136261u;
    const char *error=cube_read(file,cube_bytes,&parser,&cube_hash,card,cancel);
    FIO_CloseFile(file);
    int ok=!error;
    if (error) snprintf(cube_status,sizeof(cube_status),"%s",error);
    if (parser.error) snprintf(cube_status,sizeof(cube_status),"Line%d: %s",
        (int)parser.line_number,xpan_cube_error(&parser));
    if (!ok) return 0;
    if (!xpan_lut_init(&cube,cube_rgb,parser.size,parser.components)) {
        snprintf(cube_status,sizeof(cube_status),"Invalid Cube buffer"); return 0;
    }
    cube_identity=parser.identity; cube_kelvin=parser.kelvin; cube_iso=parser.iso; cube_mono=!parser.colour; cube_valid=1; cached_card=card;
    /* Identifies loaded RGB contents even when the same buffer/name is reused. */
    if (!++cube_revision) cube_revision=1;
    snprintf(cached_name,sizeof(cached_name),"%s",name);
    cube_load_ms=get_ms_clock()-started;
    snprintf(cube_status,sizeof(cube_status),"Loaded%d grid%s",(int)cube.size,
        cube_identity ? " (identity)":" (experimental RGB)");
    return 1;
}

int xpan_native_cube_save(struct card_info *card,unsigned number,
    const struct xpan_native_cube_stats *stats,unsigned strength,
    uint32_t hook_us,uint32_t matched,uint32_t flags,uint32_t source_hash,uint32_t output_hash)
{
    if (!card) return 0;
    char path[FIO_MAX_PATH_LENGTH],report[2048];
    snprintf(path,sizeof(path),"%s:/CUBE%04d.LOG",card->drive_letter,number);
    FILE *file=FIO_CreateFile(path);
    if (!file) return 0;
    /* ASCII integer fields match the camera's limited printf implementation. */
    int count=snprintf(report,sizeof(report),
        "EOS M native Cube proof 21; CONFIG_QEMU=n\nFile: %s\nGrid: %d\n"
        "Base_ID: " XPAN_CUBE_BASE_ID "\n"
        "Base_policy: Tone-setting advice only; original Neutral format guard retained\n"
        "Recommended_base_match_at_arm: %d\n"
        "Input_profile: Canon Neutral RGB; native transfer, not Log\n"
        "Output_profile: sRGB camera setting required; not verified in firmware\n"
        "Gamma_handling: No additional transfer; native gamma not measured as standard sRGB\n"
        "Automatic_colour_adaptation: None\n"
        "Setup_at_arm_S_C_Sat_T_ALO_HTP: %d %d %d %d %d %d\n"
        "Setup_at_arm_WB_Kelvin_GM_BA: %d %d %d %d\n"
        "Bytes: %d\nFile_FNV1a: %08x\nLoad_ms: %d\nCached: %d\n"
        "RGB16_capacity_bytes: %d\nStrength_Q16: %d\nIdentity_detected: %d\nIdentity_bypass: %d\n"
        "Prepared_entries: %d\nInput_clipped_components: %d\nWorst_input_clip_Q16: %d\n"
        "Output_range_rejections: %d\nHook_us: %d\nMatched: %d\nFormat_flags: %08x\n"
        "Actual_Canon_hash: %08x\nOutput_hash: %08x\n"
        "Native output4096 bytes/1000 colour entries; approximation of source Cube.\n"
        "Loaded outside hook; only native table nodes processed, no image pixels.\n",
        cached_name,(int)cube.size,base_at_arm.matches,base_at_arm.sharpness,base_at_arm.contrast,
        base_at_arm.saturation,base_at_arm.tone,base_at_arm.alo,base_at_arm.htp,
        (int)base_at_arm.wb,(int)base_at_arm.kelvin,base_at_arm.wb_gm,base_at_arm.wb_ba,
        (int)cube_bytes,cube_hash,(int)cube_load_ms,(int)cube_reused,
        (int)(XPAN_CUBE_MAX_COMPONENTS*sizeof(*cube_rgb)),(int)strength,cube_identity,
        (int)stats->identity_bypass,(int)stats->prepared_entries,(int)stats->input_clipped_components,
        (int)stats->worst_input_clip_q16,(int)stats->output_clipped_components,
        (int)hook_us,(int)matched,flags,source_hash,output_hash);
    int ok=count>0 && count<(int)sizeof(report) && FIO_WriteFile(file,report,count)==count;
    FIO_CloseFile(file); return ok;
}

/* Tone bases for the headroom path, loaded from ML/XPAN so a recalibration
 * needs no rebuild. Slot 0: photos (Canon render at JPEG_OBWB -2 EV -> Cineon).
 * Slot 1: Live View (Canon render at normal gains -> the same Cineon), so the
 * LCD preview of a Cineon LUT matches the saved JPEG. */
static struct base_slot {
    const char *file; unsigned capacity;
    uint16_t *rgb; struct xpan_lut lut; int valid,checked;
    struct card_info *card; uint32_t size; char status[48];
} base_slots[2]={
    { .file=XPAN_BASE_FILE, .capacity=33u*33u*33u*3u },
    { .file=XPAN_BASE_LV_FILE, .capacity=17u*17u*17u*3u },
};
static int base_slot_load(struct base_slot *b,struct card_info *card,volatile int *cancel)
{
    /* Loaded: look at the file again only after a reload request. */
    if (b->valid && b->checked && b->card==card) return 1;
    char path[FIO_MAX_PATH_LENGTH],dir[16];
    snprintf(dir,sizeof(dir),"%s:/ML/XPAN/",card->drive_letter);
    uint32_t bytes=cube_resolve(path,sizeof(path),dir,b->file);
    if (!bytes || bytes>MAX_CUBE_FILE_BYTES) {
        b->valid=0; snprintf(b->status,sizeof(b->status),"%s missing",b->file); return 0;
    }
    if (b->valid && b->card==card && b->size==bytes) { b->checked=1; return 1; }
    b->valid=0;
    if (!b->rgb) b->rgb=malloc(b->capacity*sizeof(*b->rgb));
    if (!b->rgb) { snprintf(b->status,sizeof(b->status),"No memory for %s",b->file); return 0; }
    FILE *file=FIO_OpenFile(path,O_RDONLY|O_SYNC);
    if (!file) { snprintf(b->status,sizeof(b->status),"Cannot open %s",b->file); return 0; }
    struct xpan_cube_parser parser;
    xpan_cube_init(&parser,b->rgb,b->capacity);
    int ok=!cube_read(file,bytes,&parser,NULL,card,cancel);
    FIO_CloseFile(file);
    if (!ok || !xpan_lut_init(&b->lut,b->rgb,parser.size,parser.components)) {
        snprintf(b->status,sizeof(b->status),"%s invalid (line %d)",b->file,(int)parser.line_number); return 0;
    }
    b->valid=b->checked=1; b->card=card; b->size=bytes;
    snprintf(b->status,sizeof(b->status),"%s %d grid",b->file,(int)b->lut.size);
    return 1;
}
void xpan_native_base_set_photo_file(const char *file)
{
    if (file && strcmp(base_slots[0].file,file)) { base_slots[0].file=file; base_slots[0].valid=0; }
}
void xpan_native_base_recheck(void) { base_slots[0].checked=base_slots[1].checked=0; }
int xpan_native_base_load(struct card_info *card,volatile int *cancel)
{
    int ok=base_slot_load(&base_slots[0],card,cancel);
    base_slot_load(&base_slots[1],card,cancel); /* optional: LCD falls back to Neutral */
    return ok;
}
const struct xpan_lut *xpan_native_base_table(void) { return base_slots[0].valid ? &base_slots[0].lut:NULL; }
const struct xpan_lut *xpan_native_base_lv_table(void) { return base_slots[1].valid ? &base_slots[1].lut:NULL; }
const char *xpan_native_base_status(void) { return base_slots[0].status; }
const char *xpan_native_base_lv_status(void) { return base_slots[1].status; }
