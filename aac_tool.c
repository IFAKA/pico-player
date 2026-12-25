/* Mac tool: FILE.m4a or FILE.aac (ADTS) -> raw 16 bit sound, through the code the Pico runs (aac.h, demux.h).
 * cc -O2 aac_tool.c -o d && ./d in.m4a > out.s16 */
#include <stdio.h>
#include <stdlib.h>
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
int main(int argc,char **argv){
    FILE *f=argc==2?fopen(argv[1],"rb"):0;
    if(!f){fprintf(stderr,"usage: %s FILE.aac\n",argv[0]); return 2;}
    static unsigned char d[1<<23]; size_t n=fread(d,1,sizeof d,f);
    adts(d,n);
    fprintf(stderr,"frames %d bad %d channels %d\n",frames,bad,channels);
    return !frames;
}
