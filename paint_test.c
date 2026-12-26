/* Mac check (song_test.py runs it): paint.h gives the pixels of the formula, one by one, for every colour and many widths. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "paint.h"
static int c8(int v){return v<0?0:v>255?255:v;}
static uint16_t dot(int y,int u,int v){
    int l=(y-16)*75+32,r=c8((l+(v-128)*102)>>6),g=c8((l+(v-128)*-52+(u-128)*-25)>>6),b=c8((l+(u-128)*129)>>6),c=(r>>3)<<11|(g>>2)<<5|b>>3; return (uint16_t)(c<<8|c>>8);
}
int main(void){
    paint_begin(); long bad=0; static uint8_t y[600],uv[600]; static uint16_t o[PAINT_W];
    paint_size(256,256);
    for(int u=0;u<256;u++)for(int v=0;v<256;v++){ for(int i=0;i<256;i++){y[i]=(uint8_t)i; uv[i]=(uint8_t)(i&1?v:u);} paint_row(o,y,uv,256,256); for(int i=0;i<256;i++)bad+=o[i]!=dot(i,u,v); }
    static const int size[][2]={{256,320},{192,320},{256,318},{82,136},{108,320},{320,320},{426,320},{81,136},{2,2},{255,320}};
    for(unsigned k=0;k<sizeof size/sizeof *size;k++){ int fw=size[k][0],dw=size[k][1];
        for(int i=0;i<600;i++){y[i]=(uint8_t)rand(); uv[i]=(uint8_t)rand();}
        paint_size(fw,dw); paint_row(o,y,uv,fw,dw);
        for(int x=0;x<dw;x++){int s=x*fw/dw; bad+=o[x]!=dot(y[s],uv[s&~1],uv[s|1]);} }
    printf("%ld pixels differ\n",bad); return bad!=0;
}
