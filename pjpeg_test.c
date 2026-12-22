/* pjpeg.h on the Mac: cc -O2 pjpeg_test.c -lm && ./a.out in.jpg out.ppm [den] [arena bytes]
 * Writes the whole picture, then checks that parts of it, read from the row notes, are the same pixels. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "pjpeg.h"
static int W,X,Y,CW_,bad,check; static uint16_t *full;
static void row(void *u,int y,const uint16_t *p){
    if(!check)memcpy(full+y*W,p,W*2); else bad+=!!memcmp(full+y*W+X,p,CW_*2);
}
static void yrow(void *u,int y,const uint8_t *yy,const uint8_t *cb,int hb,const uint8_t *cr,int hr,int off){
    for(int x=0;x<CW_;x++){
        int Y=yy[x],b=cb?cb[(off+x)>>hb]-128:0,c=cr?cr[(off+x)>>hr]-128:0;
        int r=Y+((91881*c)>>16),g=Y-((22554*b+46802*c)>>16); b=Y+((116130*b)>>16);
        r=r<0?0:r>255?255:r; g=g<0?0:g>255?255:g; b=b<0?0:b>255?255:b;
        if(full[y*W+X+x]!=(uint16_t)((r&0xF8)<<8|(g&0xFC)<<3|b>>3))bad++;
    }
}
int main(int argc,char **argv){
    static unsigned char d[1<<22]; static _Alignas(16) unsigned char arena[1<<22],idx[40960];
    FILE *f=fopen(argv[1],"rb"); unsigned n=fread(d,1,sizeof d,f);
    int den=argc>3?atoi(argv[3]):1,w,h; unsigned cap=argc>4?atoi(argv[4]):200704;
    if(!pj_size(d,n,arena,cap,&w,&h))return puts("not a jpeg"),1;
    int ix=pj_index(d,n,arena,cap,(pj_idx*)idx,sizeof idx); if(ix!=1)return printf("no row notes %d\n",ix),1;
    W=(w+den-1)/den; int H=(h+den-1)/den; full=malloc(W*H*2);
    int r=pj_draw(d,n,(pj_idx*)idx,den,0,0,W,H,arena,cap,row,0);
    check=1; srand(1);
    for(int i=0;i<30&&r==1;i++){
        CW_=W<320?W/2+1:320; int ch=H<240?H/2+1:240; X=rand()%(W-CW_+1); Y=i==0?H-ch:rand()%(H-ch+1);
        r=pj_draw(d,n,(pj_idx*)idx,den,X,Y,CW_,ch,arena,cap,row,0);
        if(r==1)r=pj_draw_ycc(d,n,(pj_idx*)idx,den,X,Y,CW_,ch,arena,cap,yrow,0);
    }
    FILE *out=fopen(argv[2],"wb"); fprintf(out,"P6\n%d %d\n255\n",W,H);
    for(int i=0;i<W*H;i++){unsigned c=full[i]; fputc((c>>11)*255/31,out); fputc((c>>5&63)*255/63,out); fputc((c&31)*255/31,out);}
    printf("%dx%d den %d -> %d, rows that differ %d\n",w,h,den,r,bad); return r!=1||bad;
}
