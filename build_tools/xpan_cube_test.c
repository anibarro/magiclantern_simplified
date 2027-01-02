/* Host test of the .cube reader: the direct path for plain lines must give
 * exactly what the general one gives. Fed one byte at a time, a file never has
 * a whole line in the buffer, so that run is the reference.
 *   xpan_cube_test FILE.cube ... */
#include <stdio.h>
#include <stdlib.h>
#include "../src/xpan-cube.c"
static uint16_t ref[XPAN_CUBE_MAX_COMPONENTS],out[XPAN_CUBE_MAX_COMPONENTS];
static int bad,files,direct;
static int read_cube(struct xpan_cube_parser *p,uint16_t *rgb,const char *d,size_t n,size_t chunk)
{
    memset(rgb,0xaa,XPAN_CUBE_MAX_COMPONENTS*2);
    xpan_cube_init(p,rgb,XPAN_CUBE_MAX_COMPONENTS);
    for (size_t i=0;i<n;i+=chunk) if (!xpan_cube_feed(p,d+i,n-i<chunk ? n-i:chunk)) return 0;
    return xpan_cube_finish(p);
}
static void compare(const char *name,const char *d,size_t n)
{
    struct xpan_cube_parser a,b;
    int ok=read_cube(&a,ref,d,n,1);
    const size_t chunks[]={4096,65536,61,(size_t)200};
    for (unsigned c=0;c<4;c++) {
        int ok2=read_cube(&b,out,d,n,chunks[c]);
        if (ok!=ok2 || a.error!=b.error || a.line_number!=b.line_number || a.size!=b.size ||
            a.components!=b.components || a.identity!=b.identity || a.kelvin!=b.kelvin || a.iso!=b.iso || a.colour!=b.colour || memcmp(ref,out,sizeof(ref))) {
            if (bad++<10) printf("FAIL %s, chunk %u: result %d/%d error %u/%u line %u/%u\n",name,(unsigned)chunks[c],
                ok,ok2,a.error,b.error,a.line_number,b.line_number);
        }
    }
    files++;
}
int main(int argc,char **argv)
{
    for (int i=1;i<argc;i++) {
        FILE *f=fopen(argv[i],"rb"); if (!f) { printf("FAIL: no %s\n",argv[i]); return 1; }
        fseek(f,0,SEEK_END); size_t n=ftell(f); rewind(f);
        char *d=malloc(n); if (fread(d,1,n,f)!=n) return 1; fclose(f);
        compare(argv[i],d,n);
        struct xpan_cube_parser p; read_cube(&p,out,d,n,65536);
        int tungsten=strstr(argv[i],"/V500T") || strstr(argv[i],"/E320T") || strstr(argv[i],"/T64");
        if (strstr(argv[i],"LUT_tools/film/") && (p.kelvin!=(tungsten ? 3200u:5500u) || p.iso<50 || p.iso>3200))
        { bad++; printf("FAIL: %s has no white balance or ISO\n",argv[i]); }
        int grey=strstr(argv[i],"/TRIX") || strstr(argv[i],"/P3200") || strstr(argv[i],"/MONO");
        if ((p.colour==0)!=grey) { bad++; printf("FAIL: %s taken for %s\n",argv[i],grey ? "colour":"black and white"); }
        free(d);
    }
    /* Black and white: one entry with a colour is enough, 1 % is rounding */
    for (int t=0;t<8;t++) for (int order=0;order<3;order++) {
        static const char *const last[2]={"0.5 0.505 0.5\n","0.5 0.52 0.5\n"};
        char d[300]; size_t n=sprintf(d,"LUT_3D_SIZE 2\n");
        for (int r=0;r<8;r++) n+=sprintf(d+n,"%s",r==t ? (order==2 ? "0.48 0.5 0.5\n":last[order]):"0.5 0.5 0.5\n");
        struct xpan_cube_parser p; compare("grey",d,n);
        if (!read_cube(&p,out,d,n,4096) || (p.colour==0)!=(order==0)) { bad++; printf("FAIL: black and white, entry %d, case %d\n",t,order); }
    }
    /* The scaling, against 64-bit division: random values and every rounding border */
    srand(1);
    for (unsigned i=0;i<4000000;i++) {
        uint32_t m=(uint32_t)(((uint64_t)rand()<<20^rand())%1000000000u);
        if (scale_billion(m)!=((uint64_t)m*65535+500000000u)/1000000000u) bad++;
    }
    for (uint64_t v=0;v<65535;v++) for (int d=-2;d<=2;d++) {
        int64_t m=(int64_t)(((2*v+1)*1000000000u)/131070)+d;
        if (m>=0 && m<1000000000 && scale_billion((uint32_t)m)!=((uint64_t)m*65535+500000000u)/1000000000u) bad++;
    }
    /* White balance and ISO of a LUT: which comments give one, and where */
    static const struct { const char *head,*tail; unsigned kelvin,iso; } wb[]={
        {"# WB: 5500 K\n","",5500},{"#WB 3200\n","",3200},{"  # wb = 5549k  \r\n","",5500},{"# WB: 2500 K\n","",2500},
        {"# XPan\n# WB: 5500 K\n# WB of film\n","",5500},{"# WB: 5500 K tungsten\n","",0},{"# WB: 1000 K\n","",0},
        {"# WB: 99999999999 K\n","",0},{"# WB:\n","",0},{"# WBC 5500\n","",0},{"# W\n#\n","",0},{"TITLE \"a\" # WB: 5500\n","",0},
        {"","# WB: 5500 K\n",0},{"","",0},
        {"# ISO: 400\n","",0,400},{"#iso=50\r\n# WB: 3200 K\n","",3200,50},{"# WB: 3200 K\n# ISO 800\n# isolated\n","",3200,800},
        {"# ISO: 400 K\n","",0,0},{"# ISO: 5\n# ISO: 99999999999\n# ISO:\n# IS\n# I\n","",0,0},{"","# ISO: 400\n",0,0},{"# ISO: 400/27\n","",0,0}};
    for (unsigned i=0;i<sizeof(wb)/sizeof(*wb);i++) for (int order=0;order<2;order++) {
        char d[900]; size_t n=sprintf(d,"%s%s%s0 0 0\n%s",order ? "LUT_3D_SIZE 2\n":"",wb[i].head,order ? "":"LUT_3D_SIZE 2\n",wb[i].tail);
        for (int r=1;r<8;r++) n+=sprintf(d+n,"0.5 0.5 0.5\n");
        struct xpan_cube_parser p; compare("white balance",d,n);
        if (!read_cube(&p,out,d,n,4096) || p.kelvin!=wb[i].kelvin || p.iso!=wb[i].iso) { bad++; printf("FAIL: \"%s\" gives %u K, ISO %u\n",wb[i].head,p.kelvin,p.iso); }
    }
    /* Odd files: every kind of number, separator, comment, error, line end */
    static const char *const nums[]={"0","1","0.5","0.123456","0.123456789","0.1234567891","1.0","1.000000","1.000001",
        "0.","1.",".25","00.5","+0.5","-0.0","-0.1","1e-3","5E-1","2","0.999999999","0.0000000001","x","0.5x","0..5","","12","0.000000001"};
    static const char *const seps[]={" ","  ","\t"," \t"," "," "," "," "};
    static const char *const ends[]={"\n","\r\n"," \n","  \r\n"," # c\n","#c\n","\n\n","\n# note 0.1 0.2 0.3\n"," 0.5\n","\n","\n","\n"};
    static char d[8192];
    for (unsigned t=0;t<60000;t++) {
        size_t n=0; unsigned size=2+t%2,rows=size*size*size, odd=rand()%4;   /* odd 0: only plain lines */
        n+=sprintf(d+n,"TITLE \"t\"\nLUT_3D_SIZE %u\n",size);
        if (rand()%8==0) rows+=rand()%3-1;
        for (unsigned r=0;r<rows;r++) {
            int strange=odd && rand()%(6*odd)==0;
            if (strange && rand()%2) n+=sprintf(d+n," ");
            for (int c=0;c<3;c++) {
                if (strange && rand()%3==0) n+=sprintf(d+n,"%s",nums[rand()%(sizeof(nums)/sizeof(*nums))]);
                else n+=sprintf(d+n,"%.*f",rand()%10,(rand()%100000)/100000.0);
                if (c<2) n+=sprintf(d+n,"%s",seps[strange ? rand()%8:0]);
            }
            n+=sprintf(d+n,"%s",strange ? ends[rand()%(sizeof(ends)/sizeof(*ends))]:"\n");
        }
        if (rand()%6==0) n--;                /* no line end at the end of the file */
        compare("odd file",d,n);
        struct xpan_cube_parser p; direct+=read_cube(&p,out,d,n,4096);
    }
    if (bad) printf("FAIL: Cube reader, %d differences\n",bad);
    else printf("ok: Cube reader, %d files read alike by both paths (%d odd ones valid)\n",files,direct);
    return bad!=0;
}
