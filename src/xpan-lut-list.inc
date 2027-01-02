/* The list of .cube files and which of them Live View offers. Included by
 * xpan-native-cube.c; no camera calls, so build_tools/xpan_ui_test.c checks
 * it on the host. */
#define MAX_CUBES XPAN_MAX_CUBES
#define CUBE_NAME_BYTES 48
static char cube_names[MAX_CUBES][CUBE_NAME_BYTES];
static unsigned cube_count,cube_index;
/* 1: picked for Live View. None picked means no limit, so a card without a
 * choice, or whose picked files are all gone, still offers every LUT. */
static int cube_live[MAX_CUBES];
static unsigned cube_live_picked(void)
{
    unsigned n=0;
    for (unsigned i=0; i<cube_count; i++) n+=cube_live[i]!=0;
    return n;
}
/* The file 'delta' steps from 'index', round the end; live: picked ones only.
 * From a file that is not picked, a step leads to the next picked one. */
static unsigned cube_step(unsigned index,int delta,int live)
{
    if (!cube_count) return 0;
    int sign=delta<0 ? -1:1;
    if (live && !cube_live_picked()) live=0;
    for (; delta; delta-=sign) {
        unsigned i=index;
        do i=(i+cube_count+sign)%cube_count; while (live && !cube_live[i] && i!=index);
        index=i;
    }
    return index;
}
/* How many LUTs the Live View steps go through, the current one included. */
static unsigned cube_live_reach(void)
{
    unsigned n=cube_live_picked();
    return n ? n+(cube_live[cube_index] ? 0:1):cube_count;
}
/* The choice as a text file, one file name per line. */
static unsigned cube_live_text(char *out,unsigned size)
{
    unsigned used=0;
    for (unsigned i=0; i<cube_count; i++) {
        unsigned n=strlen(cube_names[i]);
        if (!cube_live[i] || used+n+1>size) continue;
        memcpy(out+used,cube_names[i],n); used+=n; out[used++]='\n';
    }
    return used;
}
static void cube_live_parse(const char *text,unsigned bytes)
{
    memset(cube_live,0,sizeof(cube_live));
    for (unsigned start=0; start<bytes; ) {
        unsigned end=start;
        while (end<bytes && text[end]!='\n' && text[end]!='\r') end++;
        for (unsigned i=0; i<cube_count && end>start; i++)
            if (strlen(cube_names[i])==end-start && !memcmp(cube_names[i],text+start,end-start)) cube_live[i]=1;
        start=end+1;
    }
}
