/* pjpeg.h on the Mac: cc -O2 pjpeg_test.c -lm && ./a.out in.jpg out.ppm [den] [arena bytes] */
#include <stdio.h>
#include <stdlib.h>
#include "pjpeg.h"
static int W; static FILE *out;
static void row(void *u,int y,const uint16_t *p){
    for(int x=0;x<W;x++){unsigned c=p[x]; fputc((c>>11)*255/31,out); fputc((c>>5&63)*255/63,out); fputc((c&31)*255/31,out);}
}
int main(int argc,char **argv){
    static unsigned char d[1<<22]; static _Alignas(16) unsigned char arena[1<<22];
    FILE *f=fopen(argv[1],"rb"); unsigned n=fread(d,1,sizeof d,f);
    int den=argc>3?atoi(argv[3]):1,w,h; unsigned cap=argc>4?atoi(argv[4]):221184;
    if(!pj_size(d,n,arena,cap,&w,&h))return puts("not a jpeg"),1;
    W=(w+den-1)/den; int H=(h+den-1)/den;
    out=fopen(argv[2],"wb"); fprintf(out,"P6\n%d %d\n255\n",W,H);
    int r=pj_draw(d,n,den,0,0,W,H,arena,cap,row,0);
    printf("%dx%d den %d -> %d\n",w,h,den,r); return r!=1;
}
