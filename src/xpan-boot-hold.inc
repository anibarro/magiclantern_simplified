/* When to hold a start-up message to the MPU (xpan-boot-mpu.c; also compiled
 * by build_tools/xpan_boot_test.c). No camera calls here. */
#define BOOT_HOLD_MS 300u           /* dfort: 280 ms were enough */
#define BOOT_HOLD_COUNT 53u         /* dfort: the 53rd message; Live View starts with it */
#define BOOT_HOLD_WINDOW 15000u     /* ms after the first message: later ones are never held */
struct boot_hold {
    unsigned count;                 /* messages so far */
    unsigned first_ms;              /* time of the first one */
    unsigned start_ms, done;        /* the hold: started; bit 0 = by count, bit 1 = lens request */
};
/* A message (class, id) at 'now' (ms): how long its task has to wait (ms).
 * Two messages are held, each at most once: number 53, and the first request
 * for Live View lens data (09 00), which came right after it in the EOS M's
 * start-up log. Whichever comes first starts the time, the other one waits
 * for the rest of it. can_wait: 0 from an interrupt; such a message passes. */
static unsigned boot_hold_step(struct boot_hold *h, int cls, int id, unsigned now, int can_wait)
{
    if (!h->count++) h->first_ms=now;
    if (now-h->first_ms>BOOT_HOLD_WINDOW || !can_wait) return 0;
    unsigned why=(h->count>=BOOT_HOLD_COUNT ? 1u:0u)|(cls==0x09 && id==0x00 ? 2u:0u);
    /* 09 00 later than 53 counts on its own; everything else after 53 passes */
    if (!(why&~h->done)) return 0;
    if (!h->done) h->start_ms=now;
    h->done|=why;
    unsigned waited=now-h->start_ms;
    return waited<BOOT_HOLD_MS ? BOOT_HOLD_MS-waited:0;
}
