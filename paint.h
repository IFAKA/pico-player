/* One row of a decoded picture (brightness, then colour for every second pixel) to the screen's 16 bit colours, high byte first,
 * stretched to dw pixels. Each of the video's pixels is worked out once, then repeated. Plain C: the Mac tests it (paint_test.c). */
#include <stdint.h>
#define PAINT_W 320 /* wider videos go the slow way */
static int16_t tv_r[256],tv_g[256],tu_g[256],tu_b[256]; static uint16_t xs[PAINT_W]; /* what of the colour each part gets; the video's pixel for each of the screen's */
static void paint_begin(void){ for(int i=0;i<256;i++){tv_r[i]=(i-128)*102; tv_g[i]=(i-128)*-52; tu_g[i]=(i-128)*-25; tu_b[i]=(i-128)*129;} }
static void paint_size(int fw,int dw){ for(int x=0;x<dw;x++)xs[x]=x*fw/dw; }
#ifdef __arm__
#define FIT(to,bits,v,by) __asm__("usat %0,%1,%2,asr %3":"=r"(to):"I"(bits),"r"(v),"I"(by):"cc") /* v>>by, kept inside so many bits */
#define SWAP2(v) ({uint32_t r_; __asm__("rev16 %0,%1":"=r"(r_):"r"(v)); r_;})
#else
#define FIT(to,bits,v,by) ((to)=((v)>>(by))<0?0u:((v)>>(by))>(1<<(bits))-1?(1u<<(bits))-1:(uint32_t)((v)>>(by)))
#define SWAP2(v) (((v)&0xFF00FFu)<<8|((v)>>8&0xFF00FFu))
#endif
static inline __attribute__((always_inline)) uint32_t paint_dot(int y,int rv,int guv,int bu){
    int l=y*75-1168; uint32_t r,g,b; FIT(r,5,l+rv,9); FIT(g,6,l+guv,8); FIT(b,5,l+bu,9);
    return r<<11|g<<5|b;
}
static inline __attribute__((always_inline)) void paint_row(uint16_t *o,const uint8_t *py,const uint8_t *puv,int fw,int dw){
    static uint32_t row[PAINT_W/2]; const uint16_t *s=(const uint16_t*)row,*x=xs; uint16_t *end=o+dw;
    if(fw>PAINT_W){
        for(;o<end;x++){int u=puv[*x&~1],v=puv[*x|1]; uint32_t c=paint_dot(py[*x],tv_r[v],tv_g[v]+tu_g[u],tu_b[u]); *o++=(uint16_t)SWAP2(c);}
        return;
    }
    for(uint32_t *t=row,*e=row+(fw+1)/2;t<e;py+=2,puv+=2){
        int rv=tv_r[puv[1]],guv=tv_g[puv[1]]+tu_g[puv[0]],bu=tu_b[puv[0]];
        uint32_t two=paint_dot(py[0],rv,guv,bu)|paint_dot(py[1],rv,guv,bu)<<16; *t++=SWAP2(two);
    }
    if(fw*5==dw*4&&fw%4==0){ /* 256 to 320, nearly every video: 0 0 1 2 3 */
        for(;o<end;o+=5,s+=4){uint16_t a=s[0],b=s[1],c=s[2],d=s[3]; o[0]=a; o[1]=a; o[2]=b; o[3]=c; o[4]=d;}
        return;
    }
    while(o<end)*o++=s[*x++];
}
