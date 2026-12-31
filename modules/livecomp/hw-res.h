/* GPL-2.0-or-later. Non-waiting hold/release of Canon engine resources for the
 * hardware merge (hw-merge.h). ML's LockEngineResources waits, and could hang
 * the session. Every ROM routine is fingerprinted first (EOS M 2.0.2):
 * create FF2C5848, try-lock FF2C6228, unlock FF2C5EB4, delete FF2C5A60. */
#ifndef LIVECOMP_HW_RES_H
#define LIVECOMP_HW_RES_H
#include <stdint.h>

static unsigned lchw_hash(const volatile uint8_t *p,unsigned bytes)
{
    unsigned h=2166136261u;
    for (unsigned i=0;i<bytes;i++) h=(h^p[i])*16777619u;
    return h;
}
static int lchw_rom_valid(void)
{
    if (!is_camera("EOSM","2.0.2")) return 0;
    return lchw_hash((void *)0xff2c6228,0xc4)==0xb9162c5bu &&
        lchw_hash((void *)0xff2c5eb4,0x100)==0xbb8642c4u &&
        lchw_hash((void *)0xff2c5848,0x218)==0xbfad5254u &&
        lchw_hash((void *)0xff2c5a60,0x60)==0x68de5c2bu &&
        lchw_hash((void *)0xff2c5bf8,0xcc)==0x78ca9956u &&
        *(volatile uint32_t *)0xff2c59ac==0x4c3f8u &&
        *(volatile uint32_t *)0xff2c59f4==0xff8ffab0u;
}
/* Create a resource set and try-lock it (never waits). 0 = held. */
static unsigned lchw_hold(const uint32_t *ids,unsigned n,uint32_t *handle)
{
    *handle=0;
    if (!lchw_rom_valid()) return 2;
    if (!n || n>16) return 1;
    static uint32_t list[16];
    for (unsigned i=0;i<n;i++) list[i]=ids[i];
    const unsigned h=((unsigned (*)(uint32_t *,unsigned))0xff2c5848)(list,n);
    if (!h) return 3;
    if (((unsigned (*)(unsigned))0xff2c6228)(h)) { ((unsigned (*)(unsigned))0xff2c5a60)(h);return 4; }
    *handle=h;return 0;
}
static unsigned lchw_release(uint32_t handle)
{
    if (!handle) return 0;
    unsigned e=((unsigned (*)(unsigned))0xff2c5eb4)(handle) ? 1:0;
    if (((unsigned (*)(unsigned))0xff2c5a60)(handle)) e|=2;
    return e;
}
#endif
