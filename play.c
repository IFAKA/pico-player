/* Pico only: core 1 decodes H.264 as it arrives, core 0 fetches it, turns it into colour pixels and feeds the screen by DMA. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <malloc.h>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "hardware/spi.h"
#include "hardware/dma.h"
#include "hardware/sync.h"
#include "pico/mutex.h"
#include "ih264_typedefs.h"
#include "iv.h"
#include "ivd.h"
#include "ih264d.h"
#include "lcd.h"
#include "picoapp.h"
#include <string.h>
#include "store.h"
#include "bt_pico.h" /* picoos's */
#include "sound.h"
#include "plat.h"
#include "box.h"
#include "pico/stdio_usb.h"
#include "pico/cyw43_arch.h"
extern volatile int want;
static int can_return; /* there is a list to show again */
static void back_to_list(void);
#include "hardware/watchdog.h"
static void back_to_list(void){stream_grid(); back_to_os();}

#define CS 17
#define SCK 18
#define MOSI 19
#define DC 20
#define RST 21
#define BL 22
void lcd_io_sleep(int ms){sleep_ms(ms);}
void lcd_io_reset(void){gpio_put(RST,1);sleep_ms(10);gpio_put(RST,0);sleep_ms(20);gpio_put(RST,1);sleep_ms(150);}
void lcd_io_cmd(uint8_t cmd,const uint8_t *d,size_t n){
    gpio_put(CS,0);gpio_put(DC,0);spi_write_blocking(spi0,&cmd,1);gpio_put(DC,1);
    if(n)spi_write_blocking(spi0,d,n);
    gpio_put(CS,1);
}

/* Decoded pictures wait here for the screen, in the order shown, inside the decoder's own picture buffers (no copies). */
typedef struct{const uint8_t *y,*uv; int ys,uvs,w,h; unsigned due;} pic_t;
static pic_t q[4]; static volatile unsigned qr,qw; /* core 0 reads, core 1 writes */
static volatile int srow; /* rows of q[qr] the screen has taken */
static const uint8_t *fy,*fuv; static int fys,fuvs,fw,fh; static unsigned fdue; /* the one on the screen */
static uint32_t guard_us; /* waited for the screen */
static void push(const pic_t *p);
/* The decoder is about to write macroblock row `row` of the picture at `base`. If that memory still has a picture to
   show, it stays behind the screen: this saves a fifth picture buffer (55 KB) and nothing tears. */
void app_row(const uint8_t *base,int row){
    uint32_t a=time_us_32();
    for(unsigned i=qr;i!=qw&&!want;){
        if((unsigned)(q[i&3].y-base)>=16||(i==qr&&srow>=(row+1)*16)){i++; continue;}
        __wfe(); if((int)(qr-i)>0)i=qr;
    }
    guard_us+=time_us_32()-a;
}
/* One lock around every heap call. The SDK locks malloc, calloc, realloc and free only, and the C library's own lock is
   empty: the decoder's memalign (core 1) could cut the heap while core 0 took memory for the network. */
auto_init_recursive_mutex(heap_lock);
void __malloc_lock(struct _reent *r){(void)r; recursive_mutex_enter_blocking(&heap_lock);}
void __malloc_unlock(struct _reent *r){(void)r; recursive_mutex_exit(&heap_lock);}
/* The decoder's pictures (up to four 256x144) are one 216 KB block. It is set aside here, because by the time
   the decoder asks, Wi-Fi and TLS have left the free memory in pieces. */
unsigned char pictures[PICTURES] __attribute__((aligned(128)));
static void *al(void *c,WORD32 a,WORD32 n){
    if(a==256&&n<=PICTURES)return pictures; /* the decoder's pictures, whatever their number (2 for 1 reference frame, up to 4) */
    void *p=memalign(16,n);
    if(!p){struct mallinfo mi=mallinfo(); printf("video failed: out of memory (%d bytes asked, %d free in pieces)\n",(int)n,mi.fordblks); sleep_ms(8000); back_after_error();}
    return p;
}
static void fr(void *c,void *p){if(p!=pictures)free(p);}
static volatile unsigned errs;
static unsigned fpos; /* how far the file has been read */
static int get(void *p,unsigned n){fpos+=n; return stream_get(p,n);}
static int put(const void *p,unsigned n);
static void keep(void);
static int song_put(const void *p,unsigned n); static void song_keep(void);
#include "demux.h"
#include "song.h"
#include "film.h"
static void push(const pic_t *p){
    uint32_t a=time_us_32(); while(qw-qr==4&&!want)if(film!=1||!film_work())__wfe(); /* four ahead: time to help with the sound */ guard_us+=time_us_32()-a;
    if(want)return;
    q[qw&3]=*p; __dmb(); qw++; __sev();
}
static unsigned seen; /* pictures so far, in the order shown */ static volatile int lag; /* us the last picture was shown after its time */
static int isb; static pic_t held; /* a B picture (nothing is built from it) shows at once; the others after the B's that follow them */
int app_frame(const UWORD8 *y,const UWORD8 *uv,int ys,int uvs,int w,int h){
    pic_t p={y,uv,ys,uvs,w,h,0};
    if(isb){p.due=seen++; push(&p);} else held=p;
    return 1;
}
static void show_held(void){if(held.y){held.due=seen++; push(&held); held.y=0;}}
#ifdef BENCH
static volatile unsigned tdec[2],ndec[2],wdec[2];
#endif
unsigned char nal[NAL_MAX+8] __attribute__((aligned(4))); /* the decoder works in it, and needs 8 more */ static unsigned len,skipped; static int fresh,left_out; static iv_obj_t *dec;
static void emit(void){
    if(!len)return;
    int type=nal[4]&31; isb=type==1&&!(nal[4]&0x60);
    if((type==1||type==5)&&!isb)show_held();
#ifdef BENCH
    uint32_t from=time_us_32(); guard_us=0;
#endif
    ivd_video_decode_ip_t di={0}; ivd_video_decode_op_t dp={0};
    di.u4_size=sizeof di; dp.u4_size=sizeof dp; di.e_cmd=IVD_CMD_VIDEO_DECODE; di.pv_stream_buffer=nal; di.u4_num_Bytes=len;
    static unsigned char dummy[4];
    di.s_out_buffer.u4_num_bufs=3;
    for(int i=0;i<3;i++){di.s_out_buffer.pu1_bufs[i]=dummy; di.s_out_buffer.u4_min_out_buf_size[i]=i?18432:73728;}
    if(ih264d_api_function(dec,&di,&dp))errs++;
#ifdef BENCH
    if(type==1||type==5){unsigned t=time_us_32()-from-guard_us; tdec[isb]+=t; ndec[isb]++; if(t>wdec[isb])wdec[isb]=t;}
#endif
    len=0;
}
static int put(const void *src,unsigned n){
    const unsigned char *s=src;
    if(song_on)return song_put(src,n);
    if(s==start4){fresh=1; return 1;}
    if(fresh){
        fresh=0;
        left_out=(s[0]&31)==1&&!(s[0]&0x60)&&lag>(int)frame_us; /* too late: leave out one B picture, then see again */
        if(left_out){emit(); seen++; skipped++; lag=0;} else{emit(); memcpy(nal,start4,4); len=4;}
    }
    if(left_out)return 1;
    if(len+n>NAL_MAX){printf("picture too big, left out\n"); len=0; left_out=1; seen++; return 1;} /* a glitch until the next whole picture, but it plays on */
    memcpy(nal+len,s,n); len+=n; return 1;
}
static volatile int ended,parked; static volatile unsigned seekto,seekms;
static void keep(void){ if(song_on)song_keep(); }
static int song_wait(void){ if(!want)sleep_us(2000); return !want; } /* core 1 */
/* core 1 rests in RAM: core 0 writes flash on the way to the next song (queue, list), and nothing may run from it then */
static void __no_inline_not_in_flash_func(song_rest)(int until_want){ while(want!=until_want)__wfe(); }
static void song_core1(void){
    for(;;){
        demux();
        if(!want){ended=1; __sev(); song_rest(1);} /* all of it is read; a jump back may still come */
        parked=1; __sev(); song_rest(0);
        fpos=seekto;
    }
}
static void configure(void){
    ivd_ctl_set_config_ip_t si={0}; ivd_ctl_set_config_op_t so={0}; si.u4_size=sizeof si; so.u4_size=sizeof so;
    /* out in the order decoded, which needs 2 buffers less; app_frame puts them in the order shown */
    si.e_cmd=IVD_CMD_VIDEO_CTL; si.e_sub_cmd=IVD_CMD_CTL_SETPARAMS; si.e_vid_dec_mode=IVD_DECODE_FRAME; si.e_frm_skip_mode=IVD_SKIP_NONE; si.e_frm_out_mode=IVD_DECODE_FRAME_OUT;
    ih264d_api_function(dec,&si,&so);
}
#ifdef BENCH
void prof_start(void),prof_print(void);
#endif
static void decode(void){
#ifdef BENCH
    prof_start();
#endif
    ih264d_create_ip_t ci={0}; ih264d_create_op_t co={0};
    ci.s_ivd_create_ip_t.u4_size=sizeof ci; ci.s_ivd_create_ip_t.e_cmd=IVD_CMD_CREATE;
    ci.s_ivd_create_ip_t.e_output_format=IV_YUV_420P; ci.s_ivd_create_ip_t.pf_aligned_alloc=al; ci.s_ivd_create_ip_t.pf_aligned_free=fr;
    co.s_ivd_create_op_t.u4_size=sizeof co;
    if(ih264d_api_function(0,&ci,&co)){printf("create fail\n");for(;;)__wfe();}
    iv_obj_t *h=co.s_ivd_create_op_t.pv_handle; h->pv_fxns=(void*)ih264d_api_function; h->u4_size=sizeof(iv_obj_t); dec=h;
    ih264d_ctl_set_num_cores_ip_t ni={sizeof ni,IVD_CMD_VIDEO_CTL,(IVD_CONTROL_API_COMMAND_TYPE_T)IH264D_CMD_CTL_SET_NUM_CORES,1}; ih264d_ctl_set_num_cores_op_t no={sizeof no}; ih264d_api_function(h,&ni,&no);
    configure();
    for(;;){
        demux();
        if(!want)break;
        len=0; fresh=0; left_out=0; held.y=0; /* a half-read picture is dropped */
        parked=1; __sev(); while(want)__wfe();
        ivd_ctl_reset_ip_t ri={0}; ivd_ctl_reset_op_t ro={0}; ri.u4_size=sizeof ri; ro.u4_size=sizeof ro; ri.e_cmd=IVD_CMD_VIDEO_CTL; ri.e_sub_cmd=IVD_CMD_CTL_RESET;
        ih264d_api_function(dec,&ri,&ro);
        configure();
        fpos=seekto; seen=(unsigned)(seekms*1000ull/frame_us);
        replay_sets();
    }
    emit(); show_held();
    ended=1; __sev();
    for(;;)__wfe();
}

static int dw=LCD_W,dh=LCD_W*9/16,px0,py0; /* the picture on the screen: the video's own shape, as big as fits it */
static char film_line[54]; /* a video with its sound here: the volume, over the controls */
static int hinted,osd_on,dirty,want_pause,frozen,dma_ch;
#define C_WHITE 0xFFFF
#define C_GREY 0xADF9
#define C_DIM 0x7C72
#define C_CYAN 0x073F
#define C_TRACK 0x29E8
static uint16_t line[2][LCD_W*2] __attribute__((aligned(4)));
#include "paint.h"
_Static_assert(LCD_W<=PAINT_W,"paint.h");
/* The controls, as in the drawing: 7x7 icons, a bit a pixel, the left one highest. */
static const uint8_t ic_play[7]={0x60,0x78,0x7E,0x7F,0x7E,0x78,0x60},ic_pause[7]={0x66,0x66,0x66,0x66,0x66,0x66,0x66},
    ic_wait[7]={0x7F,0x22,0x14,0x08,0x14,0x22,0x7F},ic_next[7]={0x45,0x65,0x75,0x7F,0x75,0x65,0x45},ic_list[7]={0x7F,0,0,0x7F,0,0,0x7F},
    ic_search[7]={0x38,0x44,0x44,0x44,0x38,0x06,0x03},ic_quit[7]={0x41,0x22,0x14,0x08,0x14,0x22,0x41};
static int state,cover; /* 0 playing, 1 paused, 2 waiting; cover: a song, its square picture */
static char now_text[12],len_text[12]; static int bar_w;
static void put_rect(uint16_t *o,int sy,int x0,int w,int x,int y,int rw,int rh,int fg){
    if(sy<y||sy>=y+rh)return;
    for(int i=x-x0;i<x-x0+rw;i++)if(i>=0&&i<w)o[i]=__builtin_bswap16((uint16_t)fg);
}
static void put_text(uint16_t *o,int sy,int x0,int w,int x,int y,const char *t,int fg){
    int r=sy-y; if(r<0||r>6)return;
    for(;*t&&x<=LCD_W-6;x+=6){
        const uint8_t *g=letter(&t);
        for(int k=0;k<5;k++)if(g[k]>>r&1)put_rect(o,sy,x0,w,x+k,sy,1,1,fg);
    }
}
static void put_icon(uint16_t *o,int sy,int x0,int w,int x,int y,const uint8_t *bits,int sc,int fg){
    if(sy<y||sy>=y+7*sc)return;
    for(int c=0;c<7;c++)if(bits[(sy-y)/sc]>>(6-c)&1)put_rect(o,sy,x0,w,x+c*sc,sy,sc,1,fg);
}
static int in_zone(int sy){ return sy>=(cover?LCD_H-64:film_line[0]?LCD_H-48:LCD_H-32)||(!cover&&sy<30&&track_title[0]); }
/* one screen row, pixels x0..x0+w-1: darkened under the controls, then the controls */
static void __noinline overlay(uint16_t *o,int sy,int x0,int w){ /* in flash: RAM is what the decoder needs */
    if(!osd_on||!in_zone(sy))return;
    for(int i=0;i<w;i++)o[i]=__builtin_bswap16((uint16_t)((__builtin_bswap16(o[i])>>2)&0x39E7));
    if(cover){put_text(o,sy,x0,w,8,LCD_H-58,track_title,C_WHITE); put_text(o,sy,x0,w,8,LCD_H-46,track_by,C_GREY);}
    else{put_text(o,sy,x0,w,8,6,track_title,C_WHITE); put_text(o,sy,x0,w,8,18,track_by,C_GREY);}
    if(!cover)put_text(o,sy,x0,w,8,LCD_H-42,film_line,C_GREY);
    put_rect(o,sy,x0,w,8,LCD_H-26,LCD_W-16,3,C_TRACK); put_rect(o,sy,x0,w,8,LCD_H-26,bar_w,3,C_CYAN);
    put_text(o,sy,x0,w,8,LCD_H-13,now_text,C_WHITE); put_text(o,sy,x0,w,LCD_W-8-6*(int)strlen(len_text),LCD_H-13,len_text,C_GREY);
    put_icon(o,sy,x0,w,56,LCD_H-17,state==0?ic_play:state==1?ic_pause:ic_wait,2,C_CYAN);
    static const struct {int x; const uint8_t *icon; const char *key;} hint[]={{100,ic_next,"n"},{140,ic_list,"b"},{180,ic_search,"/"},{220,ic_quit,"q"}};
    for(int i=0;i<4;i++){
        if((i==0&&!track_next[0]&&!is_music)||((i==1||i==2)&&!can_return))continue;
        put_icon(o,sy,x0,w,hint[i].x,LCD_H-13,hint[i].icon,1,C_DIM); put_text(o,sy,x0,w,hint[i].x+10,LCD_H-13,hint[i].key,C_DIM);
    }
}
static void film_radio(void);
static void __not_in_flash_func(show)(int dma){
    const uint16_t *last=0; int had=-1; /* the row before, and which of the video's it is */
    for(int y=0,b=0;y<dh;y+=2,b^=1){
        if(film==1&&y%32==0)film_radio(); /* every 3 ms */
        uint16_t *o=line[b];
        for(int k=0;k<2;k++){
            int sy=(y+k)*fh/dh; const uint8_t *py=fy+sy*fys,*puv=fuv+(sy>>1)*fuvs;
            if(sy==had&&!osd_on)memcpy(o,last,dw*2); else paint_row(o,py,puv,fw,dw); /* a small video's rows come twice */
            last=o; had=sy; o+=dw;
            overlay(o-dw,py0+y+k,px0,dw);
        }
        if(!frozen){srow=(y+2)*fh/dh&~1; __sev();} /* the decoder may write over these rows now */
        dma_channel_wait_for_finish_blocking(dma);
        dma_channel_transfer_from_buffer_now(dma,line[b],dw*2*2);
    }
}
void text(int x,int y,int sc,const char *t,int fg){ /* 5x7 letters, sc times bigger, on black */
    uint8_t px[6*2*8*2*2]; /* on the stack: 384 bytes only while writing a letter */
    for(;*t&&x+6*sc<=LCD_W;x+=6*sc){
        int w=6*sc,h=8*sc,n=0; const uint8_t *g=letter(&t);
        for(int r=0;r<h;r++)for(int k=0;k<w;k++){int on=k/sc<5&&r/sc<7&&(g[k/sc]>>(r/sc)&1); px[n++]=on?fg>>8:0; px[n++]=on?fg&255:0;}
        uint8_t cc[4]={x>>8,x,(x+w-1)>>8,(x+w-1)&255},rr[4]={y>>8,y,(y+h-1)>>8,(y+h-1)&255},wr=0x2C;
        lcd_busy++; lcd_io_cmd(0x2A,cc,4); lcd_io_cmd(0x2B,rr,4);
        gpio_put(CS,0);gpio_put(DC,0);spi_write_blocking(spi0,&wr,1);gpio_put(DC,1);
        spi_write_blocking(spi0,px,n); gpio_put(CS,1); lcd_busy--;
    }
}
void notice(const char *t){ /* no picture on the screen: one line, centred, big */
    char b[27]; int n=strlen(t); if(n>26)n=26; int pad=(26-n)/2;
    snprintf(b,sizeof b,"%*s%.*s%*s",pad,"",n,t,26-n-pad,""); text(4,LCD_H/2-8,2,b,C_WHITE);
}
void box_draw(int music,const char *words,int up){
    char b[124]; /* the words are 95 bytes at most */
    text(4,LCD_H/2-40,2,music==2?"search Pinterest:":music?"search YouTube Music:":"search YouTube:",C_GREY);
    snprintf(b,sizeof b,"%s_%25s",box_tail(words,25),""); text(4,LCD_H/2-8,2,b,C_WHITE);
    text(4,LCD_H-40,1,up?"Wi-Fi ready     ":"joining Wi-Fi...",up?C_CYAN:C_GREY);
    text(4,LCD_H-18,1,"Enter search   Esc back",C_DIM);
}
void rect(int x,int y,int w,int h,int colour){
    uint8_t buf[LCD_W*2],col[4]={x>>8,x,(x+w-1)>>8,(x+w-1)&255},row[4]={y>>8,y,(y+h-1)>>8,(y+h-1)&255},wr=0x2C;
    for(int i=0;i<w;i++){buf[2*i]=colour>>8; buf[2*i+1]=colour;}
    lcd_busy++; lcd_io_cmd(0x2A,col,4); lcd_io_cmd(0x2B,row,4);
    gpio_put(CS,0);gpio_put(DC,0);spi_write_blocking(spi0,&wr,1);gpio_put(DC,1);
    for(int r=0;r<h;r++)spi_write_blocking(spi0,buf,w*2);
    gpio_put(CS,1); lcd_busy--;
}
#include "grid.h"
/* pictures[] in song mode: the grid's and the cover's memory, then the decoder's (struct song), then the speaker's */
#define SONG_AT ((sizeof(thumb_t)+7)&~7u)
#define SPEAKER_AT ((SONG_AT+sizeof(struct song)+7)&~7u)
_Static_assert(SPEAKER_AT+32768<=PICTURES,"too little left for what waits for the headphones");
void *song_speaker(int *size){*size=PICTURES-SPEAKER_AT; return pictures+SPEAKER_AT;}
#define FILM_SPEAKER 10240 /* about 0.17 s */
static struct film *film_at;
void *film_memory(void **speaker,int *size){
    film_at=memalign(8,sizeof *film_at+FILM_SPEAKER); *speaker=film_at+1; *size=FILM_SPEAKER; return film_at;
}
void film_free(void){free(film_at); film_at=0;}
_Static_assert(sizeof(struct film)%8==0,"the speaker's memory is not aligned");
#define COVER 160
void song_cover(const unsigned char *jpg,unsigned n){ /* the song screen: the square middle of the video's picture */
    load_end(); lcd_bar(0,1,0); rect(0,0,LCD_W,COVER+4,0);
    if(!n||!thumb_read(jpg,n)){rect((LCD_W-COVER)/2,4,COVER,COVER,0x2104); return;}
    int h=T->h_,w=T->w,side=h<w?h:w; uint16_t *o=line[0];
    for(int y=0;y<COVER;y++){
        const uint16_t *s=T->px+((h-side)/2+y*side/COVER)*w+(w-side)/2;
        for(int x=0;x<COVER;x++)o[x]=s[x*side/COVER];
        lcd_blit((LCD_W-COVER)/2,4+y,COVER,1,(const uint8_t*)o);
    }
}
static int box_byte(int ms){return getchar_timeout_us(ms<0?0:ms*1000);}
int box_key(char *w,unsigned cap,int *changed){ /* one key, if any: 1 Enter, -1 leave */
    int k=keys_read(box_byte); *changed=k!=KEY_EOF;
    return *changed?box_typed(w,cap,k):0;
}
static uint32_t stack1[2048];
static void window(int x,int y,int w,int h){ /* then the pixels: CS stays low until the caller raises it */
    uint8_t col[4]={x>>8,x,(x+w-1)>>8,(x+w-1)&255},row[4]={y>>8,y,(y+h-1)>>8,(y+h-1)&255},wr=0x2C;
    lcd_io_cmd(0x2A,col,4); lcd_io_cmd(0x2B,row,4);
    gpio_put(CS,0);gpio_put(DC,0);spi_write_blocking(spi0,&wr,1);gpio_put(DC,1);
}
static void frame(void){
    window(px0,py0,dw,dh); show(dma_ch);
    dma_channel_wait_for_finish_blocking(dma_ch); while(spi_is_busy(spi0)); gpio_put(CS,1);
}
static void paint_sides(void){ /* the controls' rows where there is no picture */
    for(int sy=0;sy<LCD_H;sy++){
        if(!in_zone(sy))continue;
        uint16_t *o=line[0]; memset(o,0,LCD_W*2); overlay(o,sy,0,LCD_W);
        if(sy<py0||sy>=py0+dh){window(0,sy,LCD_W,1); spi_write_blocking(spi0,(uint8_t*)o,LCD_W*2); gpio_put(CS,1);}
        else if(px0){
            window(0,sy,px0,1); spi_write_blocking(spi0,(uint8_t*)o,px0*2); gpio_put(CS,1);
            window(px0+dw,sy,LCD_W-px0-dw,1); spi_write_blocking(spi0,(uint8_t*)(o+px0+dw),(LCD_W-px0-dw)*2); gpio_put(CS,1);
        }
    }
}
static void redraw(void){ if(frozen)frame(); paint_sides(); dirty=0; } /* a picture is only ours while `frozen` */
void lcd_bar(int done,int total,int colour){ /* loading and errors: a line at the bottom; colour 0 = clear the screen */
    int w=colour?(int)((long long)done*LCD_W/total):LCD_W,y=colour?LCD_H-14:0,h=colour?4:LCD_H;
    if(w)rect(0,y,w,h,colour);
}
static void song_say(const char *t){ /* one line between the cover and the controls */
    char b[54]; int n=strlen(t); if(n>53)n=53; int pad=(53-n)/2;
    snprintf(b,sizeof b,"%*s%.*s%*s",pad,"",n,t,53-n-pad,""); text(1,166,1,b,C_GREY);
}
void status(const char *t){ /* loading: words; with a picture: the icon by the clock */
    if(song_on&&!loading&&!waiting){song_say(t); return;}
    if(!hinted){
        if(waiting){ /* 16 letters a line */
            char a[17]; const char *b=strlen(t)>16?strchr(t,' '):0;
            snprintf(a,sizeof a,"%.*s",b?(int)(b-t):16,t); wait_say(a,b?b+1:"");
        }
        else if(loading)load_say(t);
        else notice(t);
        return;
    }
    state=!*t?0:!strcmp(t,"PAUSED")?1:2; redraw();
}
void back_after_error(void){if(can_return)back_to_list(); back_to_os();}
void back_to_os(void){
    if(get_core_num()==0&&(song_on||film))sound_stop();
    if(get_core_num()==0)bt_bye(); /* the decoder fails on core 1: the radio is not its own */
    watchdog_hw->scratch[0]=0; watchdog_reboot(0,0,100); for(;;)tight_loop_contents();
}
void check_quit(void){if(getchar_timeout_us(0)=='q')back_to_os();}
static int song_move=2; /* 2: none; 1 next, -1 previous, 0 it ran out */
static uint64_t t0; static int stalled; static unsigned lastsec=~0u;
static unsigned shown_ms(void){return song_on?song_ms():(unsigned)(fdue*(uint64_t)frame_us/1000);}
static void osd_open(void),osd_update(unsigned ms),leave_keys(int c);
static uint32_t now_ms(void){return to_ms_since_boot(get_absolute_time());}
/* A video with its sound on the headphones. The sound is the clock: a picture is due when its moment is heard. */
static int film_again; /* try the headphones once more, from here */
static int film_run; /* both play; else both wait until there is a picture and some sound */
static unsigned film_holds; static int film_low; static uint64_t film_zero; /* for the report: the emptiest the speaker was; when the sound's 0 was, by the clock */ static const char *volume_line(int step),*song_line(int s);
static unsigned film_least=~0u; /* and the fewest bytes of sound that had arrived */
static void film_hold(const char *why){
    if(!film_run)return;
    film_run=0; film_holds++; sound_play(0); printf("sound: stops, %s; %d of %d wait, %u bytes of sound and %u of picture here\n",why,fm.most-sound_room(),fm.most,turns_have(1),turns_have(0));
}
static const char *film_why=""; static void osd_open(void); static uint64_t osd_until;
static void film_lose(const char *why){ /* the picture goes on alone; a computer on the cable may play the sound */
    film_run=0; film=2; film_why=why; sound_play(0); printf("sound: given up, %s (state %d, %d bad frames)\n",why,sound_state(),fm.bad); stream_sound();
    if(hinted)osd_open();
}
/* The radio takes 3 packets, 43 ms of sound, and says that it has sent them only when it is asked: so it is asked often */
static uint32_t film_asked,film_gap;
static void film_radio(void){
    uint32_t now=time_us_32(); if(film_run&&now-film_asked>film_gap)film_gap=now-film_asked;
    sound_poll(); film_asked=time_us_32();
}
static void film_tick(int64_t spare){ /* everywhere core 0 waits. spare: us until the next picture is due */
    int s=sound_state();
    static int calls; static uint64_t next; /* one call may go unanswered: the headphones are called 3 more times, 10 s apart */
    if(film==2&&s==SOUND_GONE&&segs&&!fm.broken&&!film_silent()&&calls<3){
        if(!next)next=time_us_64()+10000000;
        else if(time_us_64()>next){next=0; calls++; sound_start(film_at+1,FILM_SPEAKER); s=sound_state();}
    }
    if(film==2&&segs&&!fm.broken&&!film_silent()&&!film_again){ /* the headphones may call by themselves, later: then the sound is theirs again */
        if(s==SOUND_LOOKING)sound_poll();
        if(s==SOUND_READY){printf("sound: the headphones are back\n\033]7777;p\007"); film_again=1;}
    }
    if(film!=1)return;
    if(fm.broken||film_silent()){film_lose(fm.broken?"it could not be decoded":"YouTube refused it"); return;}
    if(s==SOUND_GONE||s==SOUND_NONE){film_lose("the headphones are not there"); return;}
    film_radio();
    int room=sound_room(); if(film_run&&room>film_low)film_low=room;
    if(spare>10000)film_step();
    else for(int i=0;i<12&&sound_room()>fm.most/2&&film_step();i++)film_radio(); /* little waits: the sound goes first, and pictures are left out if it must be */
    __sev(); /* a frame may wait for core 1 */
}
static void net(void){ watchdog_update(); stream_poll(); film_tick(1000000); }
static uint64_t film_t0(void){ /* the time 0 of the picture's clock, by the sound. Most headphones that do not say it need about 200 ms */
    int late=sound_delay(); return time_us_64()+(uint64_t)(late?late:200)*1000-film_ms()*1000ull;
}
static void song_park(void){ /* core 1 leaves the file and the speaker alone */
    want=1; __sev(); while(!parked){watchdog_update(); stream_poll(); sound_poll();}
}
static void song_seek(int at){ /* core 1 parked: on from the piece of the file that holds `at` */
    unsigned i=seg_at(at);
    sound_drop(); seekto=segoff[i]; song_jump(segms[i],now_ms()); stream_seek(seekto); ended=0; parked=0; __dmb(); want=0; __sev();
}
static void seek(int by){
    if(!segs)return;
    int at=(int)shown_ms()+by; if(at<0)at=0;
    if(song_on){song_park(); song_seek(at); osd_open(); return;}
    unsigned i=seg_at(at);
    osd_open(); osd_update(segms[i]); status("JUMPING"); stalled=1; if(film==1){film_run=0; sound_play(0);}
    seekto=segoff[i]; seekms=segms[i]; __dmb(); want=1; __sev();
    while(!parked){watchdog_update(); stream_poll();}
    if(film==1){sound_drop(); film_seek(seekms);}
    stream_seek(seekto); qr=qw; lag=0; t0=0; parked=0; __dmb(); want=0; __sev();
}
static void pause_play(void){
    uint64_t from=time_us_64();
    printf("\033]7777;p\007"); if(film==1){film_run=0; sound_play(0);} osd_open(); status("PAUSED");
    for(;;){
        net(); stream_idle();
        int c=getchar_timeout_us(0);
        if(c==27)stream_sound();
        leave_keys(c);
        if(c==' ')break;
    }
    if(t0)t0+=time_us_64()-from;
    film_again=film==2&&sound_state()==SOUND_GONE&&segs;
    status(""); osd_open();
}
static void clock_text(char *t,unsigned sec){
    if(sec>=3600)snprintf(t,12,"%u:%02u:%02u",sec/3600,sec/60%60,sec%60); else snprintf(t,12,"%u:%02u",sec/60,sec%60);
}
static void osd_update(unsigned ms){ /* the time, the length and the bar */
    lastsec=ms/1000; dirty=1; clock_text(now_text,ms/1000);
    len_text[0]=0; bar_w=0;
    if(totalms){clock_text(len_text,totalms/1000); bar_w=ms>=totalms?LCD_W-16:(int)((long long)ms*(LCD_W-16)/totalms);}
}
static void osd_open(void){
    int gone=film==2&&sound_state()==SOUND_GONE;
    if(film)snprintf(film_line,sizeof film_line,"%s%s",film==2&&!gone?"no sound: ":"",film==1?volume_line(0):gone?song_line(SONG_GONE):film_why);
    osd_on=1; osd_until=time_us_64()+(film==2?10000000:3000000); /* why there is no sound: long enough to read */ osd_update(shown_ms()); }
static void clock_line(void){ /* once per picture: the controls hide when their time is up */
    if(!hinted){hinted=1; osd_open(); return;}
    if(!osd_on)return;
    if(time_us_64()>osd_until){osd_on=0; dirty=1; return;}
    if(shown_ms()/1000!=lastsec)osd_update(shown_ms());
}
static const char *volume_line(int step){ static char b[40]; snprintf(b,sizeof b,"volume %d    - quieter   = louder",stream_volume(step)); return b; }
static void leave_keys(int c){ /* the keys that end the player */
    if(c=='+')c='=';
    if(c=='q')back_to_os();
    if(c=='n'){ if(song_on)song_move=1; else stream_next(); }
    if(c=='p'){ if(song_on)song_move=-1; else stream_prev(); }
    if(c=='r'||c=='s')status(stream_mode(c));
    if((c=='-'||c=='=')&&film==1){volume_line(c=='-'?-1:1); osd_open(); return;}
    if((c=='-'||c=='=')&&!song_on)printf("\033]7777;v;%c\007",c=='-'?'-':'+');
    if((c=='-'||c=='=')&&song_on)status(volume_line(c=='-'?-1:1));
    if(song_on&&c==9)status("no list while a song plays here: b goes to it");
    if(can_return&&(c=='a'||c=='i'))stream_about(c);
    if(can_return&&c=='b')back_to_list();
    if(can_return&&is_music&&!song_on&&c==9){printf("\033]7777;keep\007"); sleep_ms(50); back_to_list();} /* Tab: the list, and the computer plays on */
    if(can_return&&c=='/'){ /* a new search: the music plays on under it */
        if(is_music){printf("\033]7777;keep\007"); sleep_ms(50);}
        stream_search();
    }
}
static int sound; /* what the computer said about its sound: 1 asked, 2 it is loading, 3 start */
static void keys(void){ /* space pauses; left and right (h l) jump 10 s, down and up (j k) 60 s; q stops */
    if(film_again){film_again=0; sound_start(film_at+1,FILM_SPEAKER); film=1; seek(0); return;}
    int c=getchar_timeout_us(0),by=0;
    if(c<0)return;
    if(c=='@'){ /* "@seconds": the computer played on while the list was up; the picture goes where the sound is */
        int to=0;
        for(int d;(d=getchar_timeout_us(100000))>='0'&&d<='9';)to=to*10+d-'0';
        seek(to*1000-(int)shown_ms()); return;
    }
    if(!osd_on&&c!='q')osd_open(); /* any key shows the controls again */
    leave_keys(c);
    if(c==' ')want_pause=1; /* paused once a picture is held, so it can be drawn again */
    if(c=='h')by=-10000; else if(c=='l')by=10000; else if(c=='j')by=-60000; else if(c=='k')by=60000;
    if(c==27&&getchar_timeout_us(2000)=='['){
        int e=getchar_timeout_us(2000);
        if(e=='9'){ /* ESC[99~: picoos on the computer has just connected; 98 and 97 answer wait_sound() */
            int k=getchar_timeout_us(2000); getchar_timeout_us(2000);
            if(k=='9')stream_sound(); else if(k=='8')sound=2; else if(k=='7')sound=3;
        }
        by=e=='D'?-10000:e=='C'?10000:e=='B'?-60000:e=='A'?60000:0;
    }
    if(by)seek(by);
}
static void wait_sound(void){ /* the first picture is ready: hold it until the computer has the sound, so both start together */
    if(!stdio_usb_connected())return; /* nobody plays it */
    uint64_t from=time_us_64();
    sound=1; printf("\033]7777;wait\007");
    while(sound<3&&time_us_64()-from<(sound==2?15000000u:500000u)){watchdog_update(); stream_poll(); keys();}
    printf("waited %u ms for the sound\n",(unsigned)((time_us_64()-from)/1000));
}
void low_power(void){ /* 96 MHz: the screen's wire still runs at 48 MHz */
    set_sys_clock_khz(96000,true);
    clock_configure(clk_peri,0,CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLK_SYS,clock_get_hz(clk_sys),clock_get_hz(clk_sys));
    spi_set_baudrate(spi0,75000000);
}
int kb_asleep(void){int s=plat_bt_now(); return s!=PLAT_BT_NONE&&s!=PLAT_BT_UP;}
APP_LABEL("yt music pins", "videos, songs, pictures");

static const char *song_line(int s){
    static char b[54];
    if(cyw43_tcpip_link_status(&cyw43_state,CYW43_ITF_STA)!=CYW43_LINK_UP&&(s==SONG_BUFFERING||s==SONG_LOADING))return "no network";
    if(s==SONG_CONNECTING){snprintf(b,sizeof b,"connecting to %.30s",sound_name()); return b;}
    if(s==SONG_GONE){snprintf(b,sizeof b,"%.20s is not there: switch it on, then space",sound_name()); return b;}
    return s==SONG_LOADING?"loading":s==SONG_BUFFERING?"buffering":s==SONG_PAUSED?"paused":s==SONG_PLAYING?volume_line(0):"";
}
static void song_start(void){ /* core 1 from the song's first byte */
    want=0; parked=0; ended=0; fpos=0; is_song=0; segs=0; totalms=0; setlen=0;
    sound_drop(); song_begin(pictures+SONG_AT,now_ms());
    multicore_launch_core1_with_stack(song_core1,stack1,sizeof stack1);
}
static void song_run(void){ /* a song on the headphones: the screen, the keys, and the next one without a restart */
    int paused=0,shown=-1; unsigned sec=~0u;
    py0=4; dh=COVER; px0=(LCD_W-COVER)/2; dw=COVER; cover=1; hinted=1; osd_on=1;
    song_start(); watchdog_enable(8300,true);
    for(;;){
        watchdog_update(); stream_poll(); sound_poll(); if(paused)stream_idle();
        keys();
        sound_play(song_flows(ended)&&!paused);
        int s=song_state(ended,paused,now_ms());
        if(want_pause){
            want_pause=0;
            if(s==SONG_GONE){ /* try the headphones again, from where it was */
                int at=(int)song_ms(),size; void *mem=song_speaker(&size); song_park(); sound_start(mem,size); song_seek(at);
            }else paused=!paused;
            s=song_state(ended,paused,now_ms()); shown=-1;
        }
        if(s==SONG_BROKEN){song_say("cannot play this song"); sleep_ms(3000); watchdog_update(); back_after_error();}
        if(s==SONG_ENDED&&song_move==2)song_move=0;
        if(s!=shown){shown=s; state=s==SONG_PLAYING?0:s==SONG_PAUSED?1:2; dirty=1;}
        if(song_ms()/1000!=sec){sec=song_ms()/1000; osd_update(song_ms()); if(s==SONG_BUFFERING||s==SONG_LOADING)song_say(song_line(s));}
        if(dirty){paint_sides(); song_say(song_line(s)); dirty=0;} /* the line is in a row paint_sides blanks */
        if(song_move!=2){
            int how=song_move,at=(int)song_ms(); song_move=2;
            song_park(); sound_drop();
            if(stream_song_move(how)){song_start(); paused=0; shown=-1; sec=~0u;}
            else if(!how){song_say("the end"); sleep_ms(2000); watchdog_update(); if(can_return)back_to_list(); back_to_os();}
            else song_seek(at); /* there is no other one: on with this one */
        }
    }
}

int main(void){
    clock_configure(clk_peri,0,CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLK_SYS,clock_get_hz(clk_sys),clock_get_hz(clk_sys));
    stdio_init_all();
    spi_init(spi0,75000000); spi_set_format(spi0,8,SPI_CPOL_0,SPI_CPHA_0,SPI_MSB_FIRST);
    gpio_set_function(SCK,GPIO_FUNC_SPI); gpio_set_function(MOSI,GPIO_FUNC_SPI);
    const int pins[]={CS,DC,RST,BL}; for(int i=0;i<4;i++){gpio_init(pins[i]);gpio_put(pins[i],i<3);gpio_set_dir(pins[i],GPIO_OUT);}
    lcd_init(); lcd_bar(0,1,0); gpio_put(BL,1);
    can_return=!memcmp(IN_FLASH(RET_AT),"RET2",4);
    stream_open(); load_end();
    can_return=!memcmp(IN_FLASH(RET_AT),"RET2",4);
    if(song_on)song_run();
    int dma=dma_ch=dma_claim_unused_channel(true); dma_channel_config c=dma_channel_get_default_config(dma);
    channel_config_set_transfer_data_size(&c,DMA_SIZE_8); channel_config_set_dreq(&c,spi_get_dreq(spi0,true));
    dma_channel_configure(dma,&c,&spi_get_hw(spi0)->dr,0,0,false);
    paint_begin();
    extern char __StackLimit,end; printf("free for decoder: %u KB\n",(unsigned)(&__StackLimit-&end)/1024);
    if(film){sound_drop(); film_begin(film_at);}
    multicore_launch_core1_with_stack(decode,stack1,sizeof stack1);
    watchdog_enable(8300,true); /* a frozen player restarts into picoos by itself: no unplugging */
    uint64_t mark=time_us_64(),stall_us=0; unsigned n=0,late=0,worst=0,total=0,stalls=0,undrawn=0; /* report every 150 pictures */
    for(;;){
        uint64_t waited=time_us_64();
        while(qr==qw||(film==1&&!film_run&&!(sound_state()==SOUND_READY&&film_ready()))){
            if(ended&&qr==qw){
#ifdef BENCH
                for(int i=0;i<2;i++)printf("%s: %u decoded, %u us each, worst %u, errors %u\n",i?"B":"P/I",ndec[i],ndec[i]?tdec[i]/ndec[i]:0,wdec[i],errs);
                prof_print();
#endif
                printf("video ended\n"); stream_ended(); osd_open(); status("THE END"); sleep_ms(2000); if(can_return)back_to_list(); back_to_os();}
            net(); keys(); if(time_us_64()-waited>250000)film_hold("no picture"); /* no picture: the sound waits for it */
            static int calling; if(!hinted&&!calling&&film==1&&sound_state()==SOUND_LOOKING&&time_us_64()-waited>700000){calling=1; status(song_line(SONG_CONNECTING));}
            if(hinted&&!stalled&&time_us_64()-waited>700000){osd_open(); status("BUFFERING"); stalled=1;}
        }
        static int begun; if(!begun){begun=1; if(film!=1){wait_sound(); continue;}} /* a key may have jumped meanwhile: look again */
        __dmb(); {const pic_t *p=&q[qr&3]; fy=p->y;fuv=p->uv;fys=p->ys;fuvs=p->uvs;fw=p->w;fh=p->h;fdue=p->due;}
        uint64_t now=time_us_64(),at;
        if(now-waited>700000){stalls++; stall_us+=now-waited;} /* the picture waited for the network */
        if(film_run&&film_dry()){film_hold("no sound"); continue;} /* no sound: the picture waits for it */
        if(film==1){
            uint64_t to=film_t0(); int64_t off=(int64_t)(to-t0);
            if(!film_run||off>100000||off<-100000)t0=to; else t0+=off/16;
            if(!film_run&&(int64_t)(now-t0-fdue*(uint64_t)frame_us)>40000)t0=now-fdue*(uint64_t)frame_us; /* behind the sound, which waits: as fast as they come */
            else if(!film_run){film_run=1; sound_play(1); film_zero=time_us_64()-film_ms()*1000ull;}
        }
        if(!t0)t0=now+frame_us-fdue*(uint64_t)frame_us; /* one picture of slack for the decoder */
        at=t0+fdue*(uint64_t)frame_us; /* keep the video's own timing */
        lag=now>at&&now<=at+(film_run?1000000:200000)?now-at:0;
        int skip=0,behind=0;
        if((int64_t)(now-at)>20000){late++; watchdog_update(); stream_poll(); /* late or not, the next pieces must be asked for */ if(film_run){behind=now>at+2*frame_us; if(now>at+250000)film_hold("late picture");} else if(now>at+200000){t0+=now-at+frame_us; now=at;}}
        else for(int64_t left;(left=(int64_t)(at-time_us_64()))>0;){watchdog_update(); stream_poll(); film_tick(left);}
        film_tick(0);
        if(film==1){ /* late, or little sound waits: this picture is not drawn, but one of four always is */
            static int in_a_row; skip=(behind||(film_run&&fm.most-sound_room()<fm.most/4))&&++in_a_row%4;
            if(film_run&&turns_have(1)<film_least)film_least=turns_have(1);
        }
        static int pfw,pfh;
        if(fw!=pfw||fh!=pfh){ /* keep the video's shape: as big as fits above the controls, centred */
            pfw=fw; pfh=fh;
            cover=is_music&&fw==fh;
            if((long)fw*LCD_H>(long)fh*LCD_W){dw=LCD_W; dh=(int)((long)LCD_W*fh/fw);} else {dh=LCD_H; dw=(int)((long)LCD_H*fw/fh);}
            dh&=~1; if(dh<2)dh=2; if(dw<2)dw=2; if(dw>LCD_W)dw=LCD_W;
            px0=(LCD_W-dw)/2; py0=(LCD_H-dh)/2;
            paint_size(fw,dw);
            if(has_thumb&&dw==LCD_W){has_thumb=0; rect(0,0,LCD_W,py0,0); rect(0,py0+dh,LCD_W,LCD_H-py0-dh,0);} /* black round it; the picture stays till the video covers it */
            else lcd_bar(0,1,0); /* black round it; wipes the loading words */
            osd_on=0; hinted=0;
        }
        clock_line(); frozen=want_pause; /* about to pause: the decoder must leave this picture alone */
        if(skip&&!frozen)undrawn++; else if(!cover||dirty){ /* a cover does not move: only when the clock or the controls change */
            uint64_t from=time_us_64(); frame();
            unsigned us=time_us_64()-from; total+=us; if(us>worst)worst=us;
        }
        if(dirty){paint_sides(); dirty=0;}
        if(frozen){want_pause=0; pause_play(); frozen=0;}
        static uint64_t told; /* twice a second, unseen: which moment is on the screen, for the computer's sound */
        uint64_t a=time_us_64(); if(film!=1&&a-told>500000){told=a; printf("\033]7777;t;%u\007",(unsigned)(fdue*(uint64_t)frame_us/1000));}
        srow=0; __dmb(); qr++; __sev();
        if(stalled){stalled=0; status(""); osd_open();}
        keys();
        if(!total&&!n)printf("heap free %u\n",(unsigned)mallinfo().fordblks);
        if(++n==150){now=time_us_64(); printf("%u MHz  video time %u s  pictures/s %.1f  late %u  draw %u us (worst %u)  skipped %u  errors %u  waited %u times %u ms  reconnects %u  heap free %u\n",(unsigned)(clock_get_hz(clk_sys)/1000000),(unsigned)(fdue*(uint64_t)frame_us/1000000),150e6/(now-mark),late,total/150,worst,skipped,errs,stalls,(unsigned)(stall_us/1000),stream_reconnects,(unsigned)mallinfo().fordblks); if(film)printf("sound: loudest %d, shown %.24s, volume %d, moment %u ms, picture %u ms, waits %d of %d, held %u times, not drawn %u, heard after %d ms, least waiting %d, behind the clock %d ms, %u bytes wait (least %u), radio left alone %u us at most\n",film_peak,track_title,stream_volume(0),(unsigned)film_ms(),(unsigned)(fdue*(uint64_t)frame_us/1000),fm.most-sound_room(),fm.most,film_holds,undrawn,sound_delay(),fm.most-film_low,(int)((int64_t)(now-film_zero)/1000)-(int)film_ms(),turns_have(1),film_least,(unsigned)film_gap); film_low=film_gap=film_peak=0; film_least=~0u; mark=now;n=late=worst=total=0;}
    }
}
