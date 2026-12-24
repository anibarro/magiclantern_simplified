/* Host test of src/xpan-boot-hold.inc: which start-up messages wait. */
#include <stdio.h>
#include "../src/xpan-boot-hold.inc"
static int fails;
static void check(const char *what, unsigned got, unsigned want)
{ if (got!=want) { printf("FAIL: %s: %u, expected %u\n",what,got,want); fails++; } }
/* n ordinary messages, 10 ms apart, none may wait */
static unsigned ordinary(struct boot_hold *h, unsigned n, unsigned now)
{ for (unsigned i=0;i<n;i++,now+=10) check("ordinary message",boot_hold_step(h,0x03,0x19,now,1),0); return now; }
int main(void)
{
    {   /* the known log: message 53, then the lens request from another task */
        struct boot_hold h={0}; unsigned t=ordinary(&h,52,1000);
        check("53rd",boot_hold_step(&h,0x03,0x19,t,1),300);
        check("lens request 40 ms later",boot_hold_step(&h,0x09,0x00,t+40,1),260);
        check("next lens request",boot_hold_step(&h,0x09,0x00,t+50,1),0);
        ordinary(&h,50,t+60);
    }
    {   /* fewer messages: the lens request comes first */
        struct boot_hold h={0}; unsigned t=ordinary(&h,40,1000);
        check("lens request first",boot_hold_step(&h,0x09,0x00,t,1),300);
        t=ordinary(&h,11,t+300);
        check("the 53rd later",boot_hold_step(&h,0x03,0x19,t+300,1),0);
        ordinary(&h,20,t+310);
    }
    {   /* from an interrupt: passes, the next one from a task waits */
        struct boot_hold h={0}; unsigned t=ordinary(&h,52,1000);
        check("interrupt",boot_hold_step(&h,0x03,0x19,t,0),0);
        check("task after it",boot_hold_step(&h,0x03,0x19,t+5,1),300);
    }
    {   /* started in playback, Live View much later: nothing waits */
        struct boot_hold h={0}; ordinary(&h,30,1000);
        check("late lens request",boot_hold_step(&h,0x09,0x00,60000,1),0);
        ordinary(&h,60,60010);
    }
    {   /* the clock wraps */
        struct boot_hold h={0}; unsigned t=ordinary(&h,52,0u-520u);
        check("53rd at the wrap",boot_hold_step(&h,0x03,0x19,t,1),300);
    }
    printf(fails ? "BOOT HOLD TEST FAILED\n":"Lens start at power-on: all checks passed\n");
    return fails!=0;
}
