/* Value arithmetic of the XPan HUD controls: how one or more dial clicks or
 * key presses change a setting. No camera calls here, so that
 * build_tools/xpan_ui_test.c checks it on the host at every build.
 *
 * Canon's raw exposure units are 1/8 EV. With the usual 1/3-stop increments
 * only raw%8 = 0, 3, 5 exist; with 1/2-stop increments (custom function)
 * 0 and 4. Every step stops at the end of the range instead of jumping to
 * the other end. */
static int xpan_ev_valid(int raw, int half)
{
    int r=(raw<0 ? -raw:raw)&7;
    return r==0 || (half ? r==4 : (r==3 || r==5));
}
/* 'clicks' increments away from raw, inside lo..hi (both always reachable). */
static int xpan_ev_step(int raw, int clicks, int half, int lo, int hi)
{
    int sign=clicks<0 ? -1:1;
    for (int n=clicks*sign;n>0;n--) {
        int v=raw;
        do v+=sign; while (v>lo && v<hi && !xpan_ev_valid(v,half));
        if (v<lo) v=lo;
        if (v>hi) v=hi;
        /* Already outside (or at) that end: stay. */
        if ((v-raw)*sign<=0) return raw;
        raw=v;
    }
    return raw;
}
/* ISO: AUTO (0), then full stops 100 (72) .. max. */
static int xpan_iso_step(int raw, int clicks, int max)
{
    int pos=raw<72 ? 0:(raw-72)/8+1, last=(max-72)/8+1;
    /* Between two full stops, one click goes to the nearest one that way. */
    if (raw>72 && (raw&7) && clicks<0) pos++;
    pos+=clicks;
    if (pos<0) pos=0;
    if (pos>last) pos=last;
    return pos ? 72+(pos-1)*8:0;
}
/* White balance: Canon's presets, then Kelvin 2500..10000. The position runs
 * through both, so UP/DOWN and the dial reach every setting without touch:
 * below 2500 K comes the last preset, above the last preset the Kelvin value
 * used before. 'mode' indexes the presets, kelvin is 0 for a preset. */
#define XPAN_KELVIN_LO 2500
#define XPAN_KELVIN_HI 10000
static int xpan_kelvin_step(int k, int sign)
{
    int step=(sign>0 ? k>=7000 : k>7000) ? 500:100;
    k=sign>0 ? (k/step+1)*step : ((k+step-1)/step-1)*step;
    return k>XPAN_KELVIN_HI ? XPAN_KELVIN_HI:k;
}
/* presets = number of presets; *preset = 0..presets-1, or presets = Kelvin. */
static void xpan_wb_step(int *preset, int *kelvin, int clicks, int presets, int last_kelvin)
{
    int sign=clicks<0 ? -1:1;
    for (int n=clicks*sign;n>0;n--) {
        if (*preset>=presets) {
            int k=xpan_kelvin_step(*kelvin,sign);
            if (k<XPAN_KELVIN_LO) { *preset=presets-1; *kelvin=0; }
            else *kelvin=k;
        } else if (*preset+sign>=presets) {
            *preset=presets;
            *kelvin=last_kelvin<XPAN_KELVIN_LO ? XPAN_KELVIN_LO:
                last_kelvin>XPAN_KELVIN_HI ? XPAN_KELVIN_HI:last_kelvin;
        } else if (*preset+sign>=0) *preset+=sign;
    }
}
/* Position in a list that goes round (drive, metering, shooting mode). */
static int xpan_cycle(const int *values, int count, int current, int clicks)
{
    int i=0;
    while (i<count && values[i]!=current) i++;
    if (i>=count) return values[0];
    return values[((i+clicks)%count+count)%count];
}
/* Direction of a dial click from the value the MPU moved its copy to.
 * 'cur' is the camera's value, 'target' the value XPan has just requested
 * (or cur). While that request travels the MPU may still start from either
 * one, so a value on or beyond cur, on the other side, is a click back. */
static int xpan_dial_sign(int v, int cur, int target)
{
    if (target>cur) return v>cur ? 1:-1;
    if (target<cur) return v<cur ? -1:1;
    return v>cur ? 1:v<cur ? -1:0;
}
/* The MPU's own copy of the shutter or aperture, as far as XPan knows. */
struct xpan_dial {
    int last;   /* what the last dial click moved it to; 0 = none yet */
    int cur;    /* the camera's value at that click */
    int sent;   /* the camera's value was sent back to the MPU since */
    int kept;   /* ... but the MPU went on from 'last' */
};
/* Direction of a click that moved the MPU's copy to v, 0 = none. The copy
 * starts from 'last' until the camera's value is sent back, and from 'cur'
 * after that, if the MPU took it. One click is at most half a stop (4), so
 * the distance tells which one it was; where both fit, what it did before. */
static int xpan_dial_click(struct xpan_dial *d, int v, int cur, int target)
{
    int sign;
    if (!cur) return 0;
    if (!d->last || d->cur!=cur || target!=cur) {
        sign=xpan_dial_sign(v,cur,target); d->kept=0;
    } else {
        int from_last=v>d->last ? 1:v<d->last ? -1:0, from_cur=v>cur ? 1:v<cur ? -1:0;
        int near_last=from_last && v-d->last<=4 && d->last-v<=4, near_cur=from_cur && v-cur<=4 && cur-v<=4;
        if (d->sent && near_last!=near_cur) d->kept=near_last;
        sign=!d->sent || d->kept ? from_last:from_cur;
    }
    if (!sign) return 0;
    d->last=v; d->cur=cur; d->sent=0;
    return sign;
}
/* Where the MPU's copy stands now. */
static int xpan_dial_copy(const struct xpan_dial *d, int cur)
{
    return d->last && d->cur==cur && (!d->sent || d->kept) ? d->last:cur;
}
/* Direction of a click that moved nothing: the MPU's copy is at the end of
 * its range and the click went further that way. 0 = not at an end. */
static int xpan_dial_blocked_sign(int copy, int lo, int hi)
{
    if (!copy || lo>=hi) return 0;
    return copy<=lo ? -1:copy>=hi ? 1:0;
}
/* The f-number Canon prints (x10); 0 = not a Canon step. */
static int xpan_nominal_aperture(int raw)
{
    static const uint8_t code[]={13,14,16,19,21,24,27,29,32,35,37,40,43,45,48,51,52,53,56,59,60,61,64,67,69,72,75,76,77,80,83,84,85,88,91,92,93,96};
    static const uint16_t f[]={12,13,14,16,18,20,22,25,28,32,35,40,45,50,56,63,67,71,80,90,95,100,110,130,140,160,180,190,200,220,250,270,290,320,360,380,400,450};
    int best=0,distance=2;
    for (unsigned i=0;i<sizeof(code);i++) {
        int d=raw>code[i] ? raw-code[i]:code[i]-raw;
        if (d<distance) { distance=d; best=f[i]; }
    }
    return best;
}
