/* EOS M: shutter button dead after power-on with an EF-M zoom ("shutter bug").
 *
 * With Magic Lantern on the card and an EF-M zoom ready to shoot (the 15-45
 * extended, the 18-55, ...), the shutter button can stay dead after power-on
 * until the lens is turned out and in again (or collapsed and extended). It
 * is a race between Canon's start-up, which the card's autoexec.bin shifts,
 * and the lens start in the MPU, the second processor for lens and buttons.
 * It also happens with an autoexec.bin that only starts Canon's firmware.
 * Magic Lantern forum, topic 21728 (2018): holding one start-up message to
 * the MPU, the 53rd, for 280 ms avoided it.
 *
 * So: Canon's mpu_send is hooked before Canon's init task starts, and the
 * message(s) at the start of Live View wait once (xpan-boot-hold.inc). The
 * first messages in both directions are kept in RAM; with XPan > Debug info
 * ON they are appended to ML/LOGS/XPANBOOT.LOG about 20 s after power-on. */
#include "dryos.h"
#include "bmp.h"
#include "lens.h"
#include "patch.h"
#include "timer.h"
#include "version.h"
#include "xpan-hud-controls.h"
#include "xpan-boot-hold.inc"

/* EOS M 2.0.2, see README-XPAN-MPU.md */
#define MPU_SEND 0x38C4u            /* (class, id, length, data) */
#define MPU_SEND_INSTR 0xE92D4030u  /* push {r4, r5, lr} */
#define MPU_RECV_CBR 0x4C5D0u
#define MPU_RECV_ORIGINAL 0x36A0u

int xpan_photo_debug_enabled(void);

#define BOOT_LOG_SIZE 256u
#define BOOT_LOG_BYTES 16
#define BOOT_LOG_REPEAT 8           /* status messages repeat several times per second */
#define BOOT_LOG_MS 20000u
struct boot_log_entry {
    uint32_t ms;
    const char *task;               /* 0: interrupt */
    uint16_t number, held;          /* number of a sent message */
    uint8_t recv, len, bytes[BOOT_LOG_BYTES];   /* class, id, data */
};
static struct boot_log_entry boot_log[BOOT_LOG_SIZE];
static volatile unsigned boot_log_count;
static int boot_log_open;
static struct boot_hold hold;
static unsigned hold_count, hold_total;
static int boot_state, boot_recv_state;    /* 1 = installed, <0 = not */

static int in_interrupt(void)
{
    uint32_t cpsr, nesting=*(volatile uint32_t *)((uintptr_t)&current_interrupt-4);
    asm volatile ("mrs %0, cpsr" : "=r"(cpsr));
    return nesting || (cpsr&0x80u);
}
static void boot_log_add(int recv, int cls, int id, const uint8_t *data, int len, unsigned number, unsigned held)
{
    if (!boot_log_open) return;
    if (((uint32_t)data&~0x40000000u)>=0x20000000u) data=0;
    struct boot_log_entry e;
    memset(&e,0,sizeof(e));
    e.ms=(uint32_t)get_ms_clock(); e.number=(uint16_t)number; e.held=(uint16_t)held;
    e.recv=(uint8_t)recv; e.len=(uint8_t)len;
    e.task=in_interrupt() ? 0:current_task->name;
    e.bytes[0]=(uint8_t)cls; e.bytes[1]=(uint8_t)id;
    for (int i=0;data && i<len && i<BOOT_LOG_BYTES-2;i++) e.bytes[2+i]=data[i];
    uint32_t old=cli();
    unsigned n=boot_log_count, same=0;
    for (unsigned i=0;i<n;i++)
        same+=boot_log[i].recv==e.recv && boot_log[i].bytes[0]==e.bytes[0] && boot_log[i].bytes[1]==e.bytes[1];
    if (n<BOOT_LOG_SIZE && same<BOOT_LOG_REPEAT) { boot_log[n]=e; boot_log_count=n+1; }
    sei(old);
}
/* Canon's receive handler with the log in front. It stays in the chain; when
 * the log is closed it only passes the message on. */
int xpan_boot_mpu_recv(uint8_t *buf, int a1, int a2, int a3)
{
    if (boot_log_open && buf && ((uint32_t)buf&~0x40000000u)<0x20000000u && buf[0]>=3)
        boot_log_add(1,buf[1],buf[2],buf+3,buf[0]-3,0,0);
    return ((int (*)(uint8_t *,int,int,int))MPU_RECV_ORIGINAL)(buf,a1,a2,a3);
}
static void boot_send_hook(uint32_t *regs, uint32_t *stack, uint32_t pc)
{
    if (pc!=MPU_SEND) return;
    int cls=(int)(regs[0]&0xffu), id=(int)(regs[1]&0xffu);
    int can_wait=!in_interrupt();
    if (!boot_recv_state) {         /* Canon has set the pointer by now */
        uint32_t old=cli();
        volatile uint32_t *cbr=(volatile uint32_t *)MPU_RECV_CBR;
        if (*cbr==MPU_RECV_ORIGINAL) { *cbr=(uint32_t)xpan_boot_mpu_recv; boot_recv_state=1; }
        sei(old);
    }
    uint32_t old=cli();
    unsigned wait=boot_hold_step(&hold,cls,id,(unsigned)get_ms_clock(),can_wait), number=hold.count;
    if (wait) { if (!hold_total) hold_count=hold.count; hold_total+=wait; }
    sei(old);
    boot_log_add(0,cls,id,(const uint8_t *)regs[3],(int)regs[2],number,wait);
    xpan_mpu_send_log(regs);        /* key log, Debug info only */
    if (wait) msleep((int)MIN(wait,BOOT_HOLD_MS));
}
/* From boot_pre_init_task: the scheduler runs, Canon's init task has not
 * started, the RAM copy of Canon's low-level code (this one, msleep, the task
 * functions) is in place. No memory allocation, no file access. */
void xpan_boot_mpu_init(void)
{
    if (*(volatile uint32_t *)MPU_SEND!=MPU_SEND_INSTR) { boot_state=-1; return; }
    boot_log_open=1;
    boot_state=patch_hook_function(MPU_SEND,MPU_SEND_INSTR,boot_send_hook,"XPan: lens start at power-on") ? -2:1;
    if (boot_state!=1) boot_log_open=0;
}
int xpan_boot_mpu_installed(void) { return boot_state==1; }
/* shoot_task, about every second: write the log once. */
void xpan_boot_mpu_poll(void)
{
    static int finished;
    if (finished || !hold.count || (unsigned)get_ms_clock()-hold.first_ms<BOOT_LOG_MS) return;
    finished=1; boot_log_open=0;
    if (!xpan_photo_debug_enabled()) return;
    FILE *f=FIO_CreateFileOrAppend("ML/LOGS/XPANBOOT.LOG");
    if (!f) return;
    char line[160];
    int n=snprintf(line,sizeof(line),"=== %s, lens '%s' (%s), first held message %d, held %d ms (%x), recv log %d\n",
        build_version,lens_info.name,lens_info.lens_exists ? "present":"none",(int)hold_count,(int)hold_total,hold.done,boot_recv_state);
    FIO_WriteFile(f,line,MIN(n,(int)sizeof(line)-1));
    for (unsigned i=0;i<boot_log_count;i++) {
        const struct boot_log_entry *e=&boot_log[i];
        n=e->recv ? snprintf(line,sizeof(line),"%6d       recv",(int)e->ms)
                  : snprintf(line,sizeof(line),"%6d %4d  send",(int)e->ms,e->number);
        for (int b=0;b<MIN(e->len+2,BOOT_LOG_BYTES);b++) n+=snprintf(line+n,sizeof(line)-n," %02x",e->bytes[b]);
        if (e->len+2>BOOT_LOG_BYTES) n+=snprintf(line+n,sizeof(line)-n," (%d)",e->len+2);
        if (e->task) n+=snprintf(line+n,sizeof(line)-n,"  %.20s",e->task);
        if (e->held) n+=snprintf(line+n,sizeof(line)-n,"  HELD %d ms",e->held);
        n+=snprintf(line+n,sizeof(line)-n,"\n");
        FIO_WriteFile(f,line,MIN(n,(int)sizeof(line)-1));
    }
    FIO_CloseFile(f);
}
