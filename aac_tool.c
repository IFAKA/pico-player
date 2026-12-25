/* Mac tool: FILE.m4a or FILE.aac (ADTS) -> raw 16 bit sound, through the code the Pico runs (aac.h, demux.h).
 * cc -O2 aac_tool.c -o d && ./d in.m4a > out.s16 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aac.h"
static struct aac aac;
static short pcm[2048];
static int frames,bad,channels;
static void block(const unsigned char *p,int n){
    int r=aac_frame(&aac,p,n,pcm);
    if(r<0){bad++; memset(pcm,0,sizeof pcm); r=channels;}
    frames++;
    fwrite(pcm,2,1024u*(unsigned)r,stdout);
}
static int open_asc(const unsigned char *p,int n){
    int r=aac_open(&aac,p,n);
    if(r){fprintf(stderr,"aac_open: %d\n",r); return 0;}
    channels=aac.channels; return 1;
}
static void adts(const unsigned char *d,size_t n){
    size_t i=0;
    while(i+7<=n&&d[i]==0xFF&&(d[i+1]&0xF6)==0xF0){
        size_t len=(size_t)(d[i+3]&3)<<11|d[i+4]<<3|d[i+5]>>5,head=d[i+1]&1?7:9;
        if(len<head||i+len>n)break;
        if(!channels){
            unsigned rate=d[i+2]>>2&15,ch=(d[i+2]&1)<<2|d[i+3]>>6;
            unsigned char asc[2]={(unsigned char)(2<<3|rate>>1),(unsigned char)(rate<<7|ch<<3)};
            if(!open_asc(asc,2))return;
        }
        block(d+i+head,(int)(len-head)); i+=len;
    }
}
/* an m4a goes through demux.h, fed in pieces of random size as from the network */
static const unsigned char *in; static size_t in_len,fpos;
static unsigned char rec[10000]; static unsigned have;
static int get(void *d,unsigned n){
    unsigned char *o=d;
    while(n){
        unsigned k=1+(unsigned)rand()%1500; if(k>n)k=n;
        if(k>in_len-fpos)return 0;
        memcpy(o,in+fpos,k); o+=k; fpos+=k; n-=k;
    }
    return 1;
}
static int put(const void *s,unsigned n){ if(n>sizeof rec-have)return 0; memcpy(rec+have,s,n); have+=n; return 1; }
static void keep(void){ /* one record: its length, then the config (the first) or a frame */
    if(have>=2){
        int n=rec[0]<<8|rec[1];
        if((unsigned)n+2==have){ if(!channels)open_asc(rec+2,n); else block(rec+2,n); }
    }
    have=0;
}
#include "demux.h"
int main(int argc,char **argv){
    FILE *f=argc==2?fopen(argv[1],"rb"):0;
    if(!f){fprintf(stderr,"usage: %s FILE.m4a|FILE.aac\n",argv[0]); return 2;}
    static unsigned char d[1<<23]; size_t n=fread(d,1,sizeof d,f);
    if(n>8&&!memcmp(d+4,"ftyp",4)){in=d; in_len=n; demux();}
    else adts(d,n);
    fprintf(stderr,"frames %d bad %d channels %d\n",frames,bad,channels);
#ifdef AAC_COUNT
    fprintf(stderr,"hits");
    for(int i=0;i<16;i++)fprintf(stderr," book%d=%lu",i,aac_hit_book[i]);
    for(int i=0;i<4;i++)fprintf(stderr," seq%d=%lu",i,aac_hit_seq[i]);
    fprintf(stderr," sine=%lu kbd=%lu pulse=%lu tns=%lu ms=%lu grouped=%lu escape=%lu pnspair=%lu\n",aac_hit_shape[0],aac_hit_shape[1],
        aac_hit_pulse,aac_hit_tns,aac_hit_ms,aac_hit_grouped,aac_hit_esc,aac_hit_pns_pair);
#endif
    return !frames;
}
