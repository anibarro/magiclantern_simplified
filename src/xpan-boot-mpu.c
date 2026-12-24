/* EOS M: no photo after power-on with an EF-M zoom ("shutter bug").
 *
 * With Magic Lantern on the card and an EF-M zoom ready to shoot (the 15-45
 * extended, the 18-55, ...), a full press of the shutter button may take no
 * photo after power-on until the lens is turned out and in again (or
 * collapsed and extended). The half-press works: the camera focuses. The
 * forum (topic 21728) sees it with an autoexec.bin that only starts Canon's
 * firmware too. Holding the first Live View lens request for 300 ms, the
 * forum's experiment, did not help the 15-45.
 *
 * Here: a log of the first messages between Canon and the MPU (the second
 * processor, for lens and buttons) in both directions, with the times of
 * XPan's own start; a log of what happens around the first shutter presses;
 * and XPan > Shutter button test, which tries ways to get the full press
 * working one by one. All in ML/LOGS/XPANBOOT.LOG. */
#include "dryos.h"
#include "bmp.h"
#include "lens.h"
#include "patch.h"
#include "timer.h"
#include "version.h"
#include "xpan-hud-controls.h"
#include "menu.h"
#include "property.h"
#include "gui.h"
#include "propvalues.h"
#include "shoot.h"

/* EOS M 2.0.2, see README-XPAN-MPU.md */
#define MPU_SEND 0x38C4u            /* (class, id, length, data) */
#define MPU_SEND_INSTR 0xE92D4030u  /* push {r4, r5, lr} */
#define MPU_RECV_CBR 0x4C5D0u
#define MPU_RECV_ORIGINAL 0x36A0u

void xpan_native_look_start_report(char *text,unsigned size);

#define BOOT_LOG_SIZE 256u
#define BOOT_LOG_BYTES 16
#define BOOT_LOG_REPEAT 8           /* status messages repeat several times per second */
#define BOOT_LOG_MS 20000u
#define BOOT_LOG_FILE 300000u
struct boot_log_entry {
    uint32_t ms;
    const char *task;               /* 0: interrupt */
    uint16_t number;                /* of a sent message */
    uint8_t recv, len, bytes[BOOT_LOG_BYTES];   /* class, id, data */
};
static struct boot_log_entry boot_log[BOOT_LOG_SIZE];
static volatile unsigned boot_log_count;
static int boot_log_open;
static unsigned send_count, send_first_ms;
static volatile unsigned half_presses;     /* 09 06: the real half-press switch */
static volatile unsigned release_events;   /* 05 01, 02, 0e: the MPU starts a photo */
/* The messages of the first shutter presses, half and full, without the ones
 * that come many times per second. */
#define PRESS_LOG_SIZE 160u
#define PRESS_LOG_MS 3000u
#define PRESS_LOG_FILES 4u
static struct boot_log_entry press_log[PRESS_LOG_SIZE];
static volatile unsigned press_log_count, press_log_ms;
static volatile int press_log_open;
static unsigned press_log_files;
static int test_running;
static unsigned log_repeat=BOOT_LOG_REPEAT;
static int boot_state, boot_recv_state;    /* 1 = installed, <0 = not */

static int is_noise(int cls, int id)
{
    if (cls==0x09) return id==0x00 || id==0x04 || id==0x05 || id==0x0a || id==0x10 || id==0x14 || id==0x17 || id==0x1a || id==0x2e;
    return cls==0x03 && (id==0x3b || id==0x17 || id==0x38);
}
static int in_interrupt(void)
{
    uint32_t cpsr, nesting=*(volatile uint32_t *)((uintptr_t)&current_interrupt-4);
    asm volatile ("mrs %0, cpsr" : "=r"(cpsr));
    return nesting || (cpsr&0x80u);
}
static void boot_log_add(int recv, int cls, int id, const uint8_t *data, int len, unsigned number)
{
    int noise=is_noise(cls,id), press=press_log_open && !noise;
    if (!boot_log_open && !press) return;
    if (((uint32_t)data&~0x40000000u)>=0x20000000u) data=0;
    struct boot_log_entry e;
    memset(&e,0,sizeof(e));
    e.ms=(uint32_t)get_ms_clock(); e.number=(uint16_t)number;
    e.recv=(uint8_t)recv; e.len=(uint8_t)len;
    e.task=in_interrupt() ? 0:current_task->name;
    e.bytes[0]=(uint8_t)cls; e.bytes[1]=(uint8_t)id;
    for (int i=0;data && i<len && i<BOOT_LOG_BYTES-2;i++) e.bytes[2+i]=data[i];
    uint32_t old=cli();
    unsigned n=boot_log_count, same=0;
    for (unsigned i=0;i<n;i++)
        same+=boot_log[i].recv==e.recv && boot_log[i].bytes[0]==e.bytes[0] && boot_log[i].bytes[1]==e.bytes[1];
    if (boot_log_open && !(test_running && noise) && n<BOOT_LOG_SIZE && same<log_repeat) { boot_log[n]=e; boot_log_count=n+1; }
    if (press && press_log_count<PRESS_LOG_SIZE) { press_log[press_log_count]=e; press_log_count++; }
    sei(old);
}
/* Canon's receive handler with the log in front. It stays in the chain; when
 * the log is closed it only passes the message on. */
int xpan_boot_mpu_recv(uint8_t *buf, int a1, int a2, int a3)
{
    if (buf && ((uint32_t)buf&~0x40000000u)<0x20000000u && buf[0]>=3) {
        if (buf[1]==0x09 && buf[2]==0x06) {
            half_presses++;
            press_log_ms=(unsigned)get_ms_clock();
            if (!test_running && press_log_files<PRESS_LOG_FILES) press_log_open=1;
        }
        if (buf[1]==0x05 && (buf[2]==0x01 || buf[2]==0x02 || buf[2]==0x0e)) release_events++;
        if (boot_log_open || press_log_open) boot_log_add(1,buf[1],buf[2],buf+3,buf[0]-3,0);
    }
    return ((int (*)(uint8_t *,int,int,int))MPU_RECV_ORIGINAL)(buf,a1,a2,a3);
}
static void boot_send_hook(uint32_t *regs, uint32_t *stack, uint32_t pc)
{
    if (pc!=MPU_SEND) return;
    int cls=(int)(regs[0]&0xffu), id=(int)(regs[1]&0xffu);
    if (!boot_recv_state) {         /* Canon has set the pointer by now */
        uint32_t old=cli();
        volatile uint32_t *cbr=(volatile uint32_t *)MPU_RECV_CBR;
        if (*cbr==MPU_RECV_ORIGINAL) { *cbr=(uint32_t)xpan_boot_mpu_recv; boot_recv_state=1; }
        sei(old);
    }
    if (!send_count++) send_first_ms=(unsigned)get_ms_clock();
    boot_log_add(0,cls,id,(const uint8_t *)regs[3],(int)regs[2],send_count);
    xpan_mpu_send_log(regs);        /* key log, Debug info only */
}
/* From boot_pre_init_task: the scheduler runs, Canon's init task has not
 * started, the RAM copy of Canon's low-level code (this one, msleep, the task
 * functions) is in place. No memory allocation, no file access. */
void xpan_boot_mpu_init(void)
{
    if (*(volatile uint32_t *)MPU_SEND!=MPU_SEND_INSTR) { boot_state=-1; return; }
    boot_log_open=1;
    boot_state=patch_hook_function(MPU_SEND,MPU_SEND_INSTR,boot_send_hook,"XPan: start-up log") ? -2:1;
    if (boot_state!=1) boot_log_open=0;
}
int xpan_boot_mpu_installed(void) { return boot_state==1; }
static void log_write(FILE *f, const struct boot_log_entry *log, unsigned count)
{
    char line[200];
    for (unsigned i=0;i<count;i++) {
        const struct boot_log_entry *e=&log[i];
        int n=e->recv ? snprintf(line,sizeof(line),"%6d       recv",(int)e->ms)
                      : snprintf(line,sizeof(line),"%6d %4d  send",(int)e->ms,e->number);
        for (int b=0;b<MIN(e->len+2,BOOT_LOG_BYTES);b++) n+=snprintf(line+n,sizeof(line)-n," %02x",e->bytes[b]);
        if (e->len+2>BOOT_LOG_BYTES) n+=snprintf(line+n,sizeof(line)-n," (%d)",e->len+2);
        if (e->task) n+=snprintf(line+n,sizeof(line)-n,"  %s",e->task);
        n+=snprintf(line+n,sizeof(line)-n,"\n");
        FIO_WriteFile(f,line,MIN(n,(int)sizeof(line)-1));
    }
}
static void boot_log_write(FILE *f) { log_write(f,boot_log,boot_log_count); }
/* shoot_task, about every second: write the log once. */
static int boot_log_finished;
static void boot_log_finish(void)
{
    boot_log_finished=1; boot_log_open=0;
    uint32_t size=0;
    if (!FIO_GetFileSize("ML/LOGS/XPANBOOT.LOG",&size) && size>BOOT_LOG_FILE) return;
    FILE *f=FIO_CreateFileOrAppend("ML/LOGS/XPANBOOT.LOG");
    if (!f) return;
    char line[256];
    int n=snprintf(line,sizeof(line),"=== %s, lens '%s' (%s), recv log %d\nXPan start (ms): ",
        build_version,lens_info.name,lens_info.lens_exists ? "present":"none",boot_recv_state);
    FIO_WriteFile(f,line,MIN(n,(int)sizeof(line)-1));
    xpan_native_look_start_report(line,sizeof(line));
    FIO_WriteFile(f,line,strlen(line));
    n=snprintf(line,sizeof(line),"\nNow: mode %d, lv %d, job %d, half-presses %d, releases %d, style %x\n",(int)shooting_mode,(int)lv,
        (int)lens_info.job_state,(int)half_presses,(int)release_events,(int)lens_info.raw_picstyle);
    FIO_WriteFile(f,line,MIN(n,(int)sizeof(line)-1));
    boot_log_write(f);
    FIO_CloseFile(f);
}
/* The presses since the last time, once the button has been quiet for 3 s. */
static void press_log_finish(void)
{
    press_log_open=0; press_log_files++;
    FILE *f=FIO_CreateFileOrAppend("ML/LOGS/XPANBOOT.LOG");
    if (f) {
        char line[160];
        int n=snprintf(line,sizeof(line),"--- shutter presses: half %d, releases %d, UI lock %x, burst %d, lens %d, AF mode %x, drive %x\n",
            (int)half_presses,(int)release_events,(int)icu_uilock,(int)burst_count,(int)lens_info.lens_exists,(int)af_mode,(int)drive_mode);
        FIO_WriteFile(f,line,MIN(n,(int)sizeof(line)-1));
        log_write(f,press_log,press_log_count);
        FIO_CloseFile(f);
    }
    press_log_count=0;
}
void xpan_boot_mpu_poll(void)
{
    if (test_running) return;
    if (!boot_log_finished && send_count && (unsigned)get_ms_clock()-send_first_ms>=BOOT_LOG_MS) boot_log_finish();
    if (boot_log_finished && press_log_open && (unsigned)get_ms_clock()-press_log_ms>=PRESS_LOG_MS &&
        !lens_info.job_state && !RECORDING && !ml_shutdown_requested) press_log_finish();
}

/* XPan > Shutter button test. Every message here is one Canon itself sends
 * during a normal start (XPANBOOT.LOG), with the same data. */
struct wake_step { const char *name; uint8_t cls,id,len,data[5]; };
static const struct wake_step wake_steps[]={
    { "nothing (check)",     0,0,0,{0} },
    { "photo by the camera", 0,2,0,{0} },
    { "lens start",          0x0e,0x00,2,{1,0} },
    { "focus result",        0x09,0x0b,2,{2,0} },
    { "display limits off",  0x09,0x24,5,{0} },
    { "shooting type",       0x04,0x0c,3,{3,0,0} },
    { "screen on",           0x03,0x19,2,{1,0} },
    { "events on",           0x02,0x0a,2,{1,0} },
    { "events off, on",      0x02,0x0a,2,{0} },     /* then "on" again, below */
    { "playback and back",   0,1,0,{0} },
};
#define WAKE_STEP_MS 4000u          /* at least this long and two presses... */
#define WAKE_STEP_MAX_MS 12000u     /* ...but no longer than this */
#define WAKE_PRESSES 2u
static int photo_by_camera;         /* 1 taken, -1 not */
/* Set only at the end of the test: property.c lets PROP_REBOOT pass then. */
volatile int xpan_restart_allowed;
static void mpu_send(const struct wake_step *s, const uint8_t *data)
{
    static uint8_t buf[8];          /* outlives the call; Canon copies it */
    memcpy(buf,data,sizeof(s->data));
    ((int (*)(int,int,int,const void *))MPU_SEND)(s->cls,s->id,s->len,buf);
}
static void wake_run(unsigned i)
{
    const struct wake_step *s=&wake_steps[i];
    if (s->cls) {
        mpu_send(s,s->data);
        if (s->cls==0x02 && !s->data[0]) {
            static const uint8_t on[5]={1,0};
            msleep(300); mpu_send(s,on);
        }
    } else if (s->id==2) {      /* what ML's intervalometer does */
        for (int i=0;i<30 && get_halfshutter_pressed();i++) msleep(100);
        unsigned before=release_events;
        call("Release");
        photo_by_camera=-1;
        for (int i=0;i<30 && photo_by_camera<0;i++) {
            if (lens_info.job_state || release_events!=before) photo_by_camera=1;
            msleep(100);
        }
        for (int i=0;i<100 && lens_info.job_state;i++) msleep(100);
        msleep(500);
    } else if (s->id==1) {      /* stops and starts Live View */
        fake_simple_button(BGMT_PLAY); msleep(1500);
        if (PLAY_MODE) { fake_simple_button(BGMT_PLAY); msleep(1000); }
    }
}
/* Each line is on the card before the next step: nothing is lost if the
 * camera is switched off or stops. */
static void wake_log(const char *text, int messages)
{
    FILE *f=FIO_CreateFileOrAppend("ML/LOGS/XPANBOOT.LOG");
    if (!f) return;
    FIO_WriteFile(f,text,strlen(text));
    if (messages) boot_log_write(f);
    FIO_CloseFile(f);
}
static void wake_show(const char *a, const char *b)
{
    int x=40, y=180;
    bmp_fill(COLOR_BLACK,x,y,640,90);
    bmp_printf(FONT(FONT_MED,COLOR_WHITE,COLOR_BLACK),x+16,y+12,"%s",a);
    bmp_printf(FONT(FONT_MED,COLOR_YELLOW,COLOR_BLACK),x+16,y+48,"%s",b);
}
static void wake_task(void *unused)
{
    static int running;
    (void)unused;
    if (running || boot_state!=1) return;
    running=1;
    char a[80],b[80];
    gui_stop_menu();
    msleep(1000);
    if (!boot_log_finished) boot_log_finish();
    if (press_log_open) press_log_finish();
    test_running=1;
    int found=-1;
    log_repeat=30; photo_by_camera=0;
    for (unsigned i=0;i<COUNT(wake_steps) && found<0 && !ml_shutdown_requested;i++) {
        snprintf(b,sizeof(b),"--- test step %d, %s\n",(int)i+1,wake_steps[i].name);
        wake_log(b,0);
        snprintf(b,sizeof(b),"Step %d of %d: %s",(int)i+1,(int)COUNT(wake_steps),wake_steps[i].name);
        wake_show("Press the shutter fully, again and again",b);
        boot_log_count=0; boot_log_open=1;
        wake_run(i);
        /* From here only the button can start a photo. */
        unsigned presses=half_presses, releases=release_events, now=0;
        uint32_t started=(uint32_t)get_ms_clock();
        while (found<0 && !ml_shutdown_requested && now<WAKE_STEP_MAX_MS &&
               (now<WAKE_STEP_MS || half_presses-presses<WAKE_PRESSES)) {
            wake_show("Press the shutter fully, again and again",b);
            msleep(50);
            if (release_events!=releases || lens_info.job_state) found=(int)i;
            now=(uint32_t)get_ms_clock()-started;
        }
        if (found>=0) {         /* the whole photo in the log, no card access during it */
            msleep(500);
            for (int k=0;k<100 && lens_info.job_state;k++) msleep(100);
        }
        boot_log_open=0;
        if (wake_steps[i].id==2 && !wake_steps[i].cls)
            wake_log(photo_by_camera>0 ? "    the camera took a photo by itself\n":"    the camera took NO photo by itself\n",0);
        snprintf(b,sizeof(b),"    %s, half-presses %d, releases %d, UI lock %x, burst %d\n",found>=0 ? "PHOTO BY THE BUTTON":"no photo",
            (int)(half_presses-presses),(int)(release_events-releases),(int)icu_uilock,(int)burst_count);
        wake_log(b,1);
    }
    test_running=0;
    if (found==0) snprintf(a,sizeof(a),"The shutter button takes photos already");
    else if (found>0) snprintf(a,sizeof(a),"Photo since step %d: %s",found+1,wake_steps[found].name);
    else snprintf(a,sizeof(a),"Camera restarts: then press fully again");
    if (found<0) wake_log("--- restarting the camera; see the shutter presses of the next start\n",0);
    for (int i=0;i<25;i++) { wake_show(a,"Saved in ML/LOGS/XPANBOOT.LOG"); msleep(200); }
    if (found<0 && !ml_shutdown_requested) {
        /* Like Canon after a firmware update: a new start of the camera's main
         * processor. A quick off/on is reported to clear the bug; whether
         * this does the same is what the test is for. */
        int reboot=0;
        xpan_restart_allowed=1;
        prop_request_change(PROP_REBOOT,&reboot,4);
        msleep(3000);
        xpan_restart_allowed=0;
        wake_log("--- the camera did not restart\n",0);   /* still running */
        for (int i=0;i<25;i++) { wake_show("No restart: switch the camera off and on","Then press the shutter fully again"); msleep(200); }
    }
    bmp_fill(COLOR_EMPTY,40,180,640,90);
    redraw();
    running=0;
}
MENU_SELECT_FUNC(xpan_shutter_test)
{
    task_create("xpan_wake",0x1d,0x2000,wake_task,0);
}
