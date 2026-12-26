/* `yt` as an app inside picoos (its core.h): the search box, the grid and the video, with no restart, so Wi-Fi and the
 * keyboard stay connected. It stands in the player's slot of flash. Core 0 fetches the video, turns pictures into colour
 * pixels and feeds the screen; core 1 decodes H.264. Everything goes through struct core: no SDK.
 * Its memory starts below the other apps' (video.ld) and it borrows the memory of picoos's words, scripts, find and ssh
 * for the decoder. `music` with no headphones runs here too (the cover, the sound on the computer), without queue, album
 * or radio. video_test.py runs all of it on the Mac. */
#include <ctype.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "core.h"
#include "plat.h"
#include "box.h"
#include "ih264_typedefs.h"
#include "iv.h"
#include "ivd.h"
#include "ih264d.h"

#ifdef __arm__
#define barrier() __asm volatile("dmb":::"memory")
#define wake() __asm volatile("sev")
#define doze() __asm volatile("wfe")
#else /* the Mac test: core 1 is a thread */
void host_doze(void);
#define barrier() __sync_synchronize()
#define wake() ((void)0)
#define doze() host_doze()
#endif

static const struct core *os;

#define LCD_W 320
#define LCD_H 240
#define PICTURES 221184       /* the decoder's pictures; before that, grid.h's */
#define NAL_MAX 18432         /* the biggest compressed picture seen at 144p is 16350 */
#define ARENA (52*1024)       /* the decoder's other memory: what the borrowed memory does not hold */
static unsigned char pictures[PICTURES] __attribute__((aligned(128)));
static unsigned char arena[ARENA] __attribute__((aligned(16)));
static unsigned char nal[NAL_MAX+8] __attribute__((aligned(4)));
static uint32_t stack1[2048];

/* ---- the screen ---- */
#define C_WHITE 0xFFFF
#define C_GREY 0xADF9
#define C_DIM 0x7C72
#define C_CYAN 0x073F
#define C_TRACK 0x29E8
static uint16_t line[2][LCD_W*2];
static int lcd_busy;
static void lcd_blit(int x,int y,int w,int h,const uint8_t *px){os->blit(x,y,w,h,px);}
static void rect(int x,int y,int w,int h,int colour){
    static uint8_t buf[LCD_W*2*2];
    if(w<=0||h<=0)return;
    for(int i=0;i<w*(h<2?h:2);i++){buf[2*i]=colour>>8; buf[2*i+1]=colour;}
    for(int r=0;r<h;r+=2)os->blit(x,y+r,w,h-r<2?h-r:2,buf);
}
static void text(int x,int y,int sc,const char *t,int fg){ /* 5x7 letters, sc times bigger, on black */
    static uint8_t px[6*2*8*2*2];
    for(;*t&&x+6*sc<=LCD_W;x+=6*sc){
        int w=6*sc,h=8*sc,n=0; const uint8_t *g=letter(&t);
        for(int r=0;r<h;r++)for(int k=0;k<w;k++){int on=k/sc<5&&r/sc<7&&(g[k/sc]>>(r/sc)&1); px[n++]=on?fg>>8:0; px[n++]=on?fg&255:0;}
        os->blit(x,y,w,h,px);
    }
}
static void lcd_bar(int done,int total,int colour){ /* a line at the bottom; colour 0 = clear the screen */
    int w=colour?(int)((long long)done*LCD_W/total):LCD_W,y=colour?LCD_H-14:0,h=colour?4:LCD_H;
    rect(0,y,w,h,colour);
}
/* what grid.h asks of the SDK: its moving bar is stepped from our waiting loops */
typedef struct repeating_timer{int unused;} repeating_timer_t;
static bool (*timer_fn)(repeating_timer_t *); static repeating_timer_t *timer_at;
static int add_repeating_timer_ms(int ms,bool (*fn)(repeating_timer_t *),void *u,repeating_timer_t *t){(void)ms;(void)u; timer_fn=fn; timer_at=t; return 1;}
static void cancel_repeating_timer(repeating_timer_t *t){(void)t; timer_fn=0;}
static uint32_t time_us_32(void){return os->millis()*1000u;}
static void animate(void){
    static unsigned last;
    if(timer_fn&&os->millis()-last>=30){last=os->millis(); timer_fn(timer_at);}
}
void load_end(void),wait_say(const char *a,const char *b),load_say(const char *t),grid_wait(const char *rows);
#include "grid.h"

static void notice(const char *t){
    char b[27]; int n=strlen(t); if(n>26)n=26; int pad=(26-n)/2;
    snprintf(b,sizeof b,"%*s%.*s%*s",pad,"",n,t,26-n-pad,""); text(4,LCD_H/2-8,2,b,C_WHITE);
}
static void trouble(const char *why){ /* the reason stays for 3 s */
#ifdef HOSTLOG
    fprintf(stderr,"trouble %s\n",why);
#endif
    load_end(); lcd_bar(0,1,0); rect(0,LCD_H-14,LCD_W,4,0xF800); notice(why);
    os->sleep(3000);
}

/* ---- keys: the bytes themselves, because the computer that plays the sound talks in ESC[9x~ ---- */
#define FROM_COMPUTER 1000 /* + 97, 98, 99 */
static int key(void){ /* one key without waiting, 0 = none; arrows come as h j k l, Esc as 27 */
    int c=os->read_byte(0);
    if(c<0)return 0;
    if(c=='\n')c='\r';
    if(c!=27)return c;
    int d=os->read_byte(20); if(d<0)return 27;
    if(d!='['&&d!='O')return -1;
    int n=0;
    do{ d=os->read_byte(20); if(d>='0'&&d<='9'&&n<1000)n=n*10+d-'0'; }while(d>=0&&(d<0x40||d>0x7E));
    if(d=='~')return n>=97&&n<=99?FROM_COMPUTER+n:-1;
    return d=='A'?'k':d=='B'?'j':d=='C'?'l':d=='D'?'h':-1;
}
static void tell(const char *what){os->write(what,strlen(what));} /* to the computer on the cable */

/* ---- what to do next: set by a key, seen by every loop ---- */
enum {A_NONE,A_QUIT,A_BACK,A_NEXT,A_PREV,A_ENDED,A_SEARCH,A_FAILED};
static int act;
static int loading_stops; /* b too: there is a list to go back to */
static int stopped(void){ /* while something loads: q leaves the app, Esc drops it */
    int c=key();
    if(c=='q'||c==3)act=A_QUIT; else if(c==27||(c=='b'&&loading_stops))act=A_BACK;
    animate();
    return act!=A_NONE;
}

static char url[2400],host[128]; static const char *path;
#define YTP_BUF url
#include "ythttp.h"
#include "ytjson.h"
#include "ytplayer.h"
#include "ytsearch.h"
#include "tracks.h"

#define RING 8192u /* what came and is not decoded yet; the network holds the rest */
static unsigned char ring[RING]; static volatile unsigned rd,wr;
#define LIST_CAP 3840
_Static_assert(LIST_CAP<=RING,"rows are gathered in the ring");
static char list[LIST_CAP];
static char query[100]; static int qpage;
static char request[3072];

/* ---- network: the one connection ---- */
static char peer[64]; /* who it is to; "" = closed */
static void shut(void){os->link_close(); peer[0]=0;}
static int dial(const char *to){
    shut();
    if(os->link_open(to,443,1,link_roots,LINK_ROOTS)!=PLAT_OK)return 0;
    snprintf(peer,sizeof peer,"%s",to); return 1;
}
static void status(const char *t);
static int online(void){ /* picoos joins the Wi-Fi by itself; 0 = still not, or a key ended the wait */
    unsigned from=os->millis();
    while(os->wifi_state()!=PLAT_WIFI_UP){
        status("JOINING WI-FI");
        if(stopped()||os->millis()-from>30000u)return 0;
        os->sleep(20);
    }
    return 1;
}
/* A question whose answer is read as it arrives: `request` to `to`, every byte to feed. 1 = feed has all it wants. */
static int ask_json(const char *to,int n,int (*feed)(const unsigned char *,unsigned)){
    if(n<=0||n>=(int)sizeof request||!online()||!dial(to)||os->link_send(request,(size_t)n)!=PLAT_OK){shut(); return 0;}
    unsigned heard=os->millis(); int r=0;
    while(!r&&!stopped()){
        static unsigned char chunk[1024];
        long got=os->link_recv(chunk,sizeof chunk,20);
        if(got<0||os->millis()-heard>20000u)break;
        if(!got)continue;
        heard=os->millis(); r=feed(chunk,(unsigned)got);
    }
    shut(); return r>0;
}

static char head[3584]; static unsigned hlen,hend; /* an answer's head; hend..hlen is the start of its body */
static int read_head(void){ /* the status, 0 = nothing sensible came */
    unsigned heard=os->millis(); hlen=hend=0;
    while(hlen<sizeof head-1){
        long got=os->link_recv(head+hlen,sizeof head-1-hlen,20);
        if(got<0||os->millis()-heard>10000u)return 0;
        animate();
        if(!got)continue;
        heard=os->millis(); hlen+=(unsigned)got; head[hlen]=0;
        char *e=strstr(head,"\r\n\r\n");
        if(e){ hend=(unsigned)(e-head)+4; return hlen>12?atoi(head+9):0; }
    }
    return 0;
}
static const char *header(const char *name){ /* its value, or NULL */
    size_t n=strlen(name);
    for(const char *p=head;(p=strchr(p,'\n'))&&p<head+hend;) if(!strncasecmp(++p,name,n)){p+=n; while(*p==' ')p++; return p;}
    return NULL;
}
static int split(void){ /* host and path of url */
    const char *slash=strncmp(url,"https://",8)?NULL:strchr(url+8,'/');
    if(!slash||slash-url-8>=(long)sizeof host)return 0;
    memcpy(host,url+8,(size_t)(slash-url-8)); host[slash-url-8]=0; path=slash; return 1;
}
/* a picture into ring[0..]; its size, 0 = not this time. The connection stays open: nearly all come from one server */
static unsigned picture(const char *from,const char *at){
    for(int i=0;i<2;i++){ /* the server may have closed the kept connection: once more on a new one */
        if(strcmp(peer,from)&&!dial(from))return 0;
        int n=snprintf(request,sizeof request,"GET %s HTTP/1.1\r\nHost: %s\r\n\r\n",at,from);
        if(os->link_send(request,(size_t)n)!=PLAT_OK){shut(); continue;}
        int code=read_head(); const char *cl=code?header("Content-Length:"):NULL; unsigned len=cl?strtoul(cl,NULL,10):0;
        if(!code){shut(); continue;}
        if(code!=200||!len||len>RING||hlen-hend>len){shut(); return 0;}
        unsigned have=hlen-hend,heard=os->millis(); memcpy(ring,head+hend,have);
        while(have<len){
            long got=os->link_recv(ring+have,len-have,20);
            if(got<0||os->millis()-heard>8000u){shut(); return 0;}
            if(got){have+=(unsigned)got; heard=os->millis();}
            animate();
        }
        return len;
    }
    return 0;
}

/* ---- the video's bytes: core 0 puts them in the ring, core 1 takes them ---- */
static unsigned got,total,heard_at,retry_at; static int linked,tries,dead; static volatile int over;
static int connect_video(void){ /* ask for everything from byte `got` on; 1 = its bytes are coming */
    for(int hop=0;hop<5;hop++){
        if(!dial(host))return 0;
        static char tail[256];
        int n=snprintf(tail,sizeof tail," HTTP/1.1\r\nHost: %s\r\nUser-Agent: pico\r\nRange: bytes=%u-\r\nConnection: close\r\n\r\n",host,got);
        if(os->link_send("GET ",4)!=PLAT_OK||os->link_send(path,strlen(path))!=PLAT_OK||os->link_send(tail,(size_t)n)!=PLAT_OK)break;
        int code=read_head();
        if(code/100==3){
            const char *to=header("Location:"); size_t len=to?strcspn(to,"\r\n"):0;
            if(len<9||len>=sizeof url)break;
            memcpy(url,to,len); url[len]=0; if(!split())break;
            continue;
        }
        const char *cl=header("Content-Length:");
        if((code!=206&&!(code==200&&!got))||!cl)break;
        total=got+strtoul(cl,NULL,10);
        unsigned k=hlen-hend,at=wr%RING,first=RING-at<k?RING-at:k; /* the caller saw to it that the head fits */
        memcpy(ring+at,head+hend,first); memcpy(ring,head+hend+first,k-first); barrier(); wr+=k; got+=k; wake();
        linked=1; heard_at=os->millis(); if(got>=total){over=1; shut();}
        return 1;
    }
    shut(); return 0;
}
static void pump(void){ /* never waits, but for a connection that has to be made again */
    if(over||dead){wake(); return;}
    unsigned now=os->millis(),room=RING-(wr-rd);
    if(!linked){
        if(room<sizeof head||(int)(now-retry_at)<0||os->wifi_state()!=PLAT_WIFI_UP){ os->key_ready(0); return; }
        if(++tries>8){dead=1; return;}
        if(!connect_video())retry_at=os->millis()+1000u*(unsigned)tries;
        return;
    }
    if(!room){heard_at=now; return;}
    unsigned at=wr%RING,n=RING-at<room?RING-at:room;
    long k=os->link_recv(ring+at,n,0);
    if(k>0){ barrier(); wr+=(unsigned)k; got+=(unsigned)k; heard_at=now; tries=0; if(got>=total){over=1; shut();} wake(); }
    else if(k<0||now-heard_at>8000u){shut(); linked=0; retry_at=now;}
}
static void open_from(unsigned byte){ shut(); rd=wr=0; got=byte; over=dead=tries=0; linked=0; retry_at=os->millis(); }

/* ---- core 1: the file apart, and the decoder ---- */
static unsigned fpos; /* how far the file has been read */
static int get(void *p,unsigned n){
    unsigned char *d=p; fpos+=n;
    while(n){
        unsigned have=wr-rd;
        if(!have){ if(over&&wr==rd)return 0; doze(); continue; }
        barrier();
        unsigned k=have<n?have:n,at=rd%RING,first=RING-at<k?RING-at:k;
        memcpy(d,ring+at,first); memcpy(d+first,ring,k-first); barrier(); rd+=k; d+=k; n-=k;
    }
    return 1;
}
static int put(const void *p,unsigned n);
static void keep(void){}
static union {unsigned char b[2048]; long align;} boxmem; /* demux.h holds one moov or moof at a time */
static void *box_alloc(size_t n){return n<=sizeof boxmem?boxmem.b:NULL;}
#define malloc(n) box_alloc(n)
#define free(p) ((void)(p))
#include "demux.h"
#undef malloc
#undef free
static unsigned seg_at(int ms){ unsigned i=0; while(i+1<segs&&(int)segms[i+1]<=ms)i++; return i; }

/* Decoded pictures wait here for the screen, in the order shown, inside the decoder's own picture buffers (no copies). */
typedef struct{const uint8_t *y,*uv; int ys,uvs,w,h; unsigned due;} pic_t;
static pic_t q[4]; static volatile unsigned qr,qw; /* core 0 reads, core 1 writes */
static volatile int srow; /* rows of q[qr] the screen has taken */
static void push(const pic_t *p){
    while(qw-qr==4)doze();
    q[qw&3]=*p; barrier(); qw++; wake();
}
/* The decoder is about to write macroblock row `row` of the picture at `base`. If that memory still has a picture to
   show, it stays behind the screen: this saves a fifth picture buffer (55 KB) and nothing tears. */
void app_row(const UWORD8 *base,int row){
    for(unsigned i=qr;i!=qw;){
        if((unsigned)(q[i&3].y-base)>=16||(i==qr&&srow>=(row+1)*16)){i++; continue;}
        doze(); if((int)(qr-i)>0)i=qr;
    }
}
static unsigned seen; /* pictures so far, in the order shown */ static volatile int lag; /* ms the last picture was shown after its time */
static int isb; static pic_t held; /* a B picture (nothing is built from it) shows at once; the others after the B's that follow them */
int app_frame(const UWORD8 *y,const UWORD8 *uv,int ys,int uvs,int w,int h){
    pic_t p={y,uv,ys,uvs,w,h,0};
    if(isb){p.due=seen++; push(&p);} else held=p;
    return 1;
}
static void show_held(void){if(held.y){held.due=seen++; push(&held); held.y=0;}}

/* The decoder's memory: the borrowed piece of picoos first, then our own. It is all given back at once, with core 1. */
static struct {unsigned char *p; size_t left;} pool[2];
static volatile int broke; /* core 1: 1 out of memory, 2 no decoder */
static void stop_here(int why){broke=why; wake(); for(;;)doze();}
static void *al(void *c,WORD32 a,WORD32 n){
    (void)c;
    if(a==256&&n<=PICTURES)return pictures; /* the decoder's pictures, whatever their number (2 for 1 reference frame, up to 4) */
    size_t need=((size_t)n+15)&~(size_t)15;
    for(int i=0;i<2;i++)if(pool[i].left>=need){ void *p=pool[i].p; pool[i].p+=need; pool[i].left-=need; return p; }
#ifdef HOSTLOG
    fprintf(stderr,"al %d align %d, left %zu %zu\n",(int)n,(int)a,pool[0].left,pool[1].left);
#endif
    stop_here(1); return NULL;
}
static void fr(void *c,void *p){(void)c;(void)p;}

static unsigned len,skipped,errs; static int fresh,left_out; static iv_obj_t *dec;
static void emit(void){
    if(!len)return;
    int type=nal[4]&31; isb=type==1&&!(nal[4]&0x60);
    if((type==1||type==5)&&!isb)show_held();
    ivd_video_decode_ip_t di={0}; ivd_video_decode_op_t dp={0};
    di.u4_size=sizeof di; dp.u4_size=sizeof dp; di.e_cmd=IVD_CMD_VIDEO_DECODE; di.pv_stream_buffer=nal; di.u4_num_Bytes=len;
    static unsigned char dummy[4];
    di.s_out_buffer.u4_num_bufs=3;
    for(int i=0;i<3;i++){di.s_out_buffer.pu1_bufs[i]=dummy; di.s_out_buffer.u4_min_out_buf_size[i]=i?18432:73728;}
    if(ih264d_api_function(dec,&di,&dp))errs++;
    len=0;
}
static int put(const void *src,unsigned n){
    const unsigned char *s=src;
    if(s==start4){fresh=1; return 1;}
    if(fresh){
        fresh=0;
        left_out=(s[0]&31)==1&&!(s[0]&0x60)&&lag>(int)(frame_us/1000); /* too late: leave out one B picture, then see again */
        if(left_out){emit(); seen++; skipped++; lag=0;} else{emit(); memcpy(nal,start4,4); len=4;}
    }
    if(left_out)return 1;
    if(len+n>NAL_MAX){len=0; left_out=1; seen++; return 1;} /* a picture too big: a glitch until the next whole one */
    memcpy(nal+len,s,n); len+=n; return 1;
}
static volatile int ended; static int jumped; /* core 1 starts in the middle of the file: give it the parameter sets first */
static void decode(void){
    ih264d_create_ip_t ci={0}; ih264d_create_op_t co={0};
    ci.s_ivd_create_ip_t.u4_size=sizeof ci; ci.s_ivd_create_ip_t.e_cmd=IVD_CMD_CREATE;
    ci.s_ivd_create_ip_t.e_output_format=IV_YUV_420P; ci.s_ivd_create_ip_t.pf_aligned_alloc=al; ci.s_ivd_create_ip_t.pf_aligned_free=fr;
    co.s_ivd_create_op_t.u4_size=sizeof co;
    if(ih264d_api_function(0,&ci,&co))stop_here(2);
    iv_obj_t *h=co.s_ivd_create_op_t.pv_handle; h->pv_fxns=(void*)ih264d_api_function; h->u4_size=sizeof(iv_obj_t); dec=h;
    ih264d_ctl_set_num_cores_ip_t ni={sizeof ni,IVD_CMD_VIDEO_CTL,(IVD_CONTROL_API_COMMAND_TYPE_T)IH264D_CMD_CTL_SET_NUM_CORES,1}; ih264d_ctl_set_num_cores_op_t no={sizeof no}; ih264d_api_function(h,&ni,&no);
    /* out in the order decoded, which needs 2 buffers less; app_frame puts them in the order shown */
    ivd_ctl_set_config_ip_t si={0}; ivd_ctl_set_config_op_t so={0}; si.u4_size=sizeof si; so.u4_size=sizeof so;
    si.e_cmd=IVD_CMD_VIDEO_CTL; si.e_sub_cmd=IVD_CMD_CTL_SETPARAMS; si.e_vid_dec_mode=IVD_DECODE_FRAME; si.e_frm_skip_mode=IVD_SKIP_NONE; si.e_frm_out_mode=IVD_DECODE_FRAME_OUT;
    ih264d_api_function(dec,&si,&so);
    if(jumped)replay_sets();
    demux();
    emit(); show_held();
    barrier(); ended=1; wake();
    for(;;)doze();
}
/* core 1 from byte `byte` of the file; `ms` is the moment that byte holds */
static void start_at(unsigned byte,unsigned ms){
    os->core1_stop();
    size_t lent=0; void *more=os->lend(&lent);
    pool[0].p=more; pool[0].left=lent; pool[1].p=arena; pool[1].left=sizeof arena;
    qr=qw=0; srow=0; held.y=0; len=0; fresh=left_out=0; ended=0; broke=0; lag=0; skipped=errs=0;
    jumped=byte!=0; fpos=byte; seen=(unsigned)(ms*1000ull/frame_us);
    open_from(byte);
    pump(); /* the first handshake before core 1 runs: nothing else needs the processor then */
    os->core1_start(decode,stack1,sizeof stack1);
}

/* ---- while a video plays ---- */
static char vid[12],ask[12],title[44],by[28],next_link[64];
static int is_music;
static int dw=LCD_W,dh=LCD_W*9/16,px0,py0; /* the picture on the screen: the video's own shape, as big as fits it */
static int hinted,osd_on,dirty,want_pause,frozen,state,cover,stalled; /* state: 0 playing, 1 paused, 2 waiting */
static int16_t ty[256],tv_r[256],tv_g[256],tu_g[256],tu_b[256]; static uint16_t xs[LCD_W];
static const uint8_t *fy,*fuv; static int fys,fuvs,fw,fh; static unsigned fdue; /* the one on the screen */
static unsigned t0; static int started; static unsigned lastsec; static unsigned osd_until;
static char now_text[12],len_text[12]; static int bar_w;
static inline int c8(int v){return v<0?0:v>255?255:v;}
/* The controls, as in the drawing: 7x7 icons, a bit a pixel, the left one highest. */
static const uint8_t ic_play[7]={0x60,0x78,0x7E,0x7F,0x7E,0x78,0x60},ic_pause[7]={0x66,0x66,0x66,0x66,0x66,0x66,0x66},
    ic_wait[7]={0x7F,0x22,0x14,0x08,0x14,0x22,0x7F},ic_next[7]={0x45,0x65,0x75,0x7F,0x75,0x65,0x45},ic_list[7]={0x7F,0,0,0x7F,0,0,0x7F},
    ic_search[7]={0x38,0x44,0x44,0x44,0x38,0x06,0x03},ic_quit[7]={0x41,0x22,0x14,0x08,0x14,0x22,0x41};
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
static int in_zone(int sy){ return sy>=(cover?LCD_H-64:LCD_H-32)||(!cover&&sy<30&&title[0]); }
/* one screen row, pixels x0..x0+w-1: darkened under the controls, then the controls */
static void __attribute__((noinline)) overlay(uint16_t *o,int sy,int x0,int w){
    if(!osd_on||!in_zone(sy))return;
    for(int i=0;i<w;i++)o[i]=__builtin_bswap16((uint16_t)((__builtin_bswap16(o[i])>>2)&0x39E7));
    if(cover){put_text(o,sy,x0,w,8,LCD_H-58,title,C_WHITE); put_text(o,sy,x0,w,8,LCD_H-46,by,C_GREY);}
    else{put_text(o,sy,x0,w,8,6,title,C_WHITE); put_text(o,sy,x0,w,8,18,by,C_GREY);}
    put_rect(o,sy,x0,w,8,LCD_H-26,LCD_W-16,3,C_TRACK); put_rect(o,sy,x0,w,8,LCD_H-26,bar_w,3,C_CYAN);
    put_text(o,sy,x0,w,8,LCD_H-13,now_text,C_WHITE); put_text(o,sy,x0,w,LCD_W-8-6*(int)strlen(len_text),LCD_H-13,len_text,C_GREY);
    put_icon(o,sy,x0,w,56,LCD_H-17,state==0?ic_play:state==1?ic_pause:ic_wait,2,C_CYAN);
    static const struct {int x; const uint8_t *icon; const char *key;} hint[]={{100,ic_next,"n"},{140,ic_list,"b"},{180,ic_search,"/"},{220,ic_quit,"q"}};
    for(int i=0;i<4;i++){
        if(i==0&&!next_link[0])continue;
        put_icon(o,sy,x0,w,hint[i].x,LCD_H-13,hint[i].icon,1,C_DIM); put_text(o,sy,x0,w,hint[i].x+10,LCD_H-13,hint[i].key,C_DIM);
    }
}
static void show(void){
    os->window(px0,py0,dw,dh);
    for(int y=0,b=0;y<dh;y+=2,b^=1){
        uint16_t *o=line[b];
        for(int k=0;k<2;k++){
            int sy=(y+k)*fh/dh; const uint8_t *py=fy+sy*fys,*puv=fuv+(sy>>1)*fuvs;
            for(int x=0;x<dw;x++){
                int sx=xs[x],l=ty[py[sx]],u=puv[sx&~1],v=puv[sx|1];
                int r=c8((l+tv_r[v])>>6),g=c8((l+tv_g[v]+tu_g[u])>>6),bl=c8((l+tu_b[u])>>6);
                *o++=__builtin_bswap16((uint16_t)((r>>3)<<11|(g>>2)<<5|bl>>3));
            }
            overlay(o-dw,py0+y+k,px0,dw);
        }
        if(!frozen){srow=(y+2)*fh/dh&~1; wake();} /* the decoder may write over these rows now */
        os->pixels((const uint8_t *)line[b],dw*2*2); /* waits for the one before, and goes on while this one is sent */
    }
    os->pixels(NULL,0);
}
static void paint_sides(void){ /* the controls' rows where there is no picture */
    for(int sy=0;sy<LCD_H;sy++){
        if(!in_zone(sy))continue;
        uint16_t *o=line[0]; memset(o,0,LCD_W*2); overlay(o,sy,0,LCD_W);
        if(sy<py0||sy>=py0+dh)os->blit(0,sy,LCD_W,1,(const uint8_t *)o);
        else if(px0){
            os->blit(0,sy,px0,1,(const uint8_t *)o);
            os->blit(px0+dw,sy,LCD_W-px0-dw,1,(const uint8_t *)(o+px0+dw));
        }
    }
}
static void redraw(void){ if(frozen)show(); paint_sides(); dirty=0; } /* a picture is only ours while `frozen` */
static void status(const char *t){ /* loading: words; with a picture: the icon by the clock */
    if(!started){
        if(waiting){ char a[17]; const char *b=strlen(t)>16?strchr(t,' '):0; snprintf(a,sizeof a,"%.*s",b?(int)(b-t):16,t); wait_say(a,b?b+1:""); }
        else if(loading)load_say(t);
        else notice(t);
        return;
    }
    state=!*t?0:!strcmp(t,"PAUSED")?1:2; redraw();
}
static unsigned shown_ms(void){return (unsigned)(fdue*(uint64_t)frame_us/1000);}
static void clock_text(char *t,unsigned sec){
    if(sec>=3600)snprintf(t,12,"%u:%02u:%02u",sec/3600,sec/60%60,sec%60); else snprintf(t,12,"%u:%02u",sec/60,sec%60);
}
static void osd_update(unsigned ms){ /* the time, the length and the bar */
    lastsec=ms/1000; dirty=1; clock_text(now_text,ms/1000);
    len_text[0]=0; bar_w=0;
    if(totalms){clock_text(len_text,totalms/1000); bar_w=ms>=totalms?LCD_W-16:(int)((long long)ms*(LCD_W-16)/totalms);}
}
static void osd_open(void){ osd_on=1; osd_until=os->millis()+3000; osd_update(shown_ms()); }
static void clock_line(void){ /* once per picture: the controls hide when their time is up */
    if(!hinted){hinted=1; osd_open(); return;}
    if(!osd_on)return;
    if((int)(os->millis()-osd_until)>0){osd_on=0; dirty=1; return;}
    if(shown_ms()/1000!=lastsec)osd_update(shown_ms());
}
static void seek(int by){
    if(!segs||!started)return;
    int at=(int)shown_ms()+by; if(at<0)at=0;
    unsigned i=seg_at(at);
    osd_open(); osd_update(segms[i]); status("JUMPING"); stalled=1;
    os->core1_stop(); t0=0; start_at(segoff[i],segms[i]);
}
static int sound; /* what the computer said about its sound: 1 asked, 2 it is loading, 3 start */
static char sound_link[64];
static void sound_say(const char *how){ char b[96]; snprintf(b,sizeof b,"\033]7777;%s;%s\007",how,sound_link); tell(b); }
static void keys(void){ /* space pauses; left and right (h l) jump 10 s, down and up (j k) 60 s; q stops */
    int c=key(),by_=0;
    if(!c)return;
    if(c==FROM_COMPUTER+99){ sound_say("alt"); return; } /* the computer has just connected */
    if(c==FROM_COMPUTER+98){ sound=2; return; }
    if(c==FROM_COMPUTER+97){ sound=3; return; }
    if(c=='@'){ /* "@seconds": the computer played on; the picture goes where the sound is */
        int to=0; for(int d;(d=os->read_byte(100))>='0'&&d<='9';)to=to*10+d-'0';
        seek(to*1000-(int)shown_ms()); return;
    }
    if(!osd_on&&c!='q'&&started)osd_open(); /* any key shows the controls again */
    if(c=='+')c='=';
    if(c=='q'||c==3)act=A_QUIT;
    else if(c=='b'||c==27)act=A_BACK;
    else if(c=='/')act=A_SEARCH;
    else if(c=='n'&&next_link[0])act=A_NEXT;
    else if(c=='p'&&is_music)act=A_PREV;
    else if(c=='-'||c=='='){ char b[20]; snprintf(b,sizeof b,"\033]7777;v;%c\007",c=='-'?'-':'+'); tell(b); }
    else if(c==' ')want_pause=1; /* paused once a picture is held, so it can be drawn again */
    else if(c=='h')by_=-10000; else if(c=='l')by_=10000; else if(c=='j')by_=-60000; else if(c=='k')by_=60000;
    if(by_)seek(by_);
}
static void pause_play(void){
    unsigned from=os->millis();
    tell("\033]7777;p\007"); osd_open(); status("PAUSED");
    while(!act){
        pump(); os->sleep(5);
        int c=key();
        if(c==' ')break;
        if(c==FROM_COMPUTER+99)sound_say("alt");
        if(c=='q'||c==3)act=A_QUIT; else if(c=='b'||c==27)act=A_BACK; else if(c=='/')act=A_SEARCH; else if(c=='n'&&next_link[0])act=A_NEXT;
    }
    if(t0)t0+=os->millis()-from;
    status(""); osd_open();
}
static void wait_sound(void){ /* the first picture is ready: hold it until the computer has the sound, so both start together */
    unsigned from=os->millis();
    sound=1; tell("\033]7777;wait\007");
    while(!act&&sound<3&&os->millis()-from<(sound==2?15000u:500u)){pump(); keys(); os->sleep(2);}
}

/* The video from its address to its last picture. Returns what ended it */
static int watch(void){
    int pfw=0,pfh=0;
    started=0; hinted=osd_on=dirty=want_pause=frozen=stalled=cover=state=0; t0=0; fdue=0;
    segs=0; totalms=0; setlen=0; stride=1; frame_us=33333; timescale=0; timed=0; is_song=0; trex_size=0;
    start_at(0,0);
    unsigned begun_at=os->millis();
    while(!act){
        unsigned waited=os->millis();
        while(qr==qw&&!act){
            if(ended&&qr==qw)return A_ENDED;
            if(broke){load_end(); trouble(broke==1?"video: not enough memory":"video: no decoder"); return A_FAILED;}
            if(dead){load_end(); trouble("connection lost"); return A_FAILED;}
            if(!started&&os->millis()-begun_at>30000u){load_end(); trouble("no picture came"); return A_FAILED;}
            pump(); keys(); os->sleep(1);
            if(started&&!stalled&&os->millis()-waited>700){osd_open(); status("BUFFERING"); stalled=1; waited=os->millis();}
        }
        if(act)break;
        if(!started){ started=1; load_end(); wait_sound(); continue; } /* a key may have jumped meanwhile: look again */
        barrier(); {const pic_t *p=&q[qr&3]; fy=p->y;fuv=p->uv;fys=p->ys;fuvs=p->uvs;fw=p->w;fh=p->h;fdue=p->due;}
        unsigned now=os->millis(),ms=(unsigned)(fdue*(uint64_t)frame_us/1000);
        if(!t0)t0=now+frame_us/1000-ms; /* one picture of slack for the decoder */
        unsigned at=t0+ms; /* keep the video's own timing */
        int behind=(int)(now-at);
        lag=behind>0&&behind<=200?behind:0;
        if(behind>200)t0+=(unsigned)behind+frame_us/1000;
        else while((int)(at-os->millis())>0){pump(); os->sleep(1);}
        if(fw!=pfw||fh!=pfh){ /* keep the video's shape: as big as fits above the controls, centred */
            pfw=fw; pfh=fh;
            cover=is_music&&fw==fh;
            if((long)fw*LCD_H>(long)fh*LCD_W){dw=LCD_W; dh=(int)((long)LCD_W*fh/fw);} else {dh=LCD_H; dw=(int)((long)LCD_H*fw/fh);}
            dh&=~1; if(dh<2)dh=2; if(dw<2)dw=2; if(dw>LCD_W)dw=LCD_W;
            px0=(LCD_W-dw)/2; py0=(LCD_H-dh)/2;
            for(int x=0;x<dw;x++)xs[x]=x*fw/dw;
            if(has_thumb&&dw==LCD_W){has_thumb=0; rect(0,0,LCD_W,py0,0); rect(0,py0+dh,LCD_W,LCD_H-py0-dh,0);} /* black round it; the picture stays till the video covers it */
            else lcd_bar(0,1,0); /* black round it; wipes the loading words */
            osd_on=0; hinted=0;
        }
        clock_line(); frozen=want_pause; /* about to pause: the decoder must leave this picture alone */
        if(!cover||dirty)show(); /* a cover does not move: only when the clock or the controls change */
        if(dirty){paint_sides(); dirty=0;}
        if(frozen){want_pause=0; pause_play(); frozen=0;}
        static unsigned told; /* twice a second, unseen: which moment is on the screen, for the computer's sound */
        if(os->millis()-told>500){told=os->millis(); char b[24]; snprintf(b,sizeof b,"\033]7777;t;%u\007",ms); tell(b);}
        srow=0; barrier(); qr++; wake();
        if(stalled){stalled=0; status(""); osd_open();}
        pump(); keys();
    }
    return act;
}

/* ---- from a link to the screen ---- */
static int take(const char *link){ /* 1 = it is now the video */
    const char *id=strstr(link,"v=");
    if(!id||strlen(id+2)<11)return 0;
    memcpy(vid,id+2,11); memcpy(ask,id+2,11); is_music=!strncmp(link,"https://music.",14); return 1;
}
static void remember(void){ /* this video's words and the next one's link, from the list */
    char length[12];
    track_find(list,vid,title,sizeof title,by,sizeof by,length,sizeof length,next_link,sizeof next_link);
}
static int player_url(void){ /* the address of the video, split into host and path */
    ytp_itag=160; ytp_reset();
    int n=ytp_request(request,sizeof request,ask);
    return ask_json(yth_host,n,ytp_feed)&&split();
}
static int play_one(int cell){
    act=A_NONE; remember(); loading_stops=1; started=0;
    load_start(title,cell); load_step(LCD_W/8);
    snprintf(sound_link,sizeof sound_link,"https://%s.youtube.com/watch?v=%.11s",is_music?"music":"www",vid);
    sound_say("snd");
    if(!online())return act?act:(trouble("no Wi-Fi"),A_FAILED);
    load_step(LCD_W*3/8); status("ASKING YOUTUBE");
    if(!player_url())return act?act:(trouble("YouTube said no"),A_FAILED);
    load_step(LCD_W*3/4); status("LOADING VIDEO");
    os->speed(1);
    int how=watch();
    os->core1_stop(); shut(); linked=0; os->speed(0);
    return how;
}
static int step(int how){ /* 1 = vid is the next or previous one */
    char link[64]; track_step(list,vid,how,0,link,sizeof link);
    if(how==TRACK_NEXT&&!link[0]&&next_link[0])snprintf(link,sizeof link,"%s",next_link);
    return link[0]&&take(link);
}
/* The chosen video, then what follows it. Returns A_QUIT, A_BACK (the list) or A_SEARCH */
static int play(int cell){
    for(;;){
        int how=play_one(cell); cell=-1;
        if(how==A_NEXT&&step(TRACK_NEXT))continue;
        if(how==A_PREV&&(step(TRACK_PREV)||1))continue; /* no one before: this one again */
        if(how==A_ENDED&&is_music&&step(TRACK_NEXT))continue;
        load_end(); loading_stops=0;
        tell("\033]7777;stop\007");
        if(how==A_ENDED){ status("THE END"); os->sleep(2000); }
        act=A_NONE;
        return how==A_QUIT||how==A_SEARCH?how:A_BACK;
    }
}

/* ---- the search box, the list and the grid ---- */
static void box_draw(const char *words,int music,int up){
    char b[124];
    text(4,LCD_H/2-40,2,music==3?"search Pinterest:":music?"search YouTube Music:":"search YouTube:",C_GREY);
    snprintf(b,sizeof b,"%s_%25s",box_tail(words,25),""); text(4,LCD_H/2-8,2,b,C_WHITE);
    text(4,LCD_H-40,1,up?"Wi-Fi ready     ":"joining Wi-Fi...",up?C_CYAN:C_GREY);
    text(4,LCD_H-18,1,"Enter search   Esc back",C_DIM);
}
static int ask_words(void){ /* 1 = query is new, 0 = left */
    char words[95]=""; int up=-1,changed=1,music=query[0]==2||query[0]==3?query[0]:0; /* the mark: 2 music, 3 pins */
    load_end(); lcd_bar(0,1,0);
    for(;;){
        int now=os->wifi_state()==PLAT_WIFI_UP;
        if(changed||now!=up){up=now; box_draw(words,music,up); changed=0;}
        if(!os->key_ready(20))continue;
        int k=os->read_key(); if(k==KEY_EOF)return 0;
        int r=box_typed(words,sizeof words-1-(music!=0),k); changed=1;
        if(r<0)return 0;
        if(r>0&&*words)break;
    }
    char mark[2]={(char)music,0}; snprintf(query,sizeof query,"%s%s",mark,words); qpage=0; return 1;
}
static int search_page(void){ /* one page of the list; 0 = nothing came, the list stays */
    char *rows=(char *)ring;
    linked=0; status("SEARCHING");
    yts_start(rows,LIST_CAP,qpage,query);
    (void)ask_json(query[0]==2?"music.youtube.com":yth_host,yts_request(request,sizeof request,query),yts_feed); /* rows that came are the page, however the answer ended */
    if(act||!ys.lines)return 0;
    yts_finish(); memcpy(list,rows,LIST_CAP); return 1;
}
enum {G_STAY,G_SEARCH,G_PLAY};
/* The grid until a video is chosen (G_PLAY, *cell), another list is wanted (G_SEARCH) or the app ends (-1) */
static int browse(int *cell){
    dimmed=0; load_end(); lcd_bar(0,1,0);
    int n=grid_draw(list,qpage),sel=0,next=0;
    if(!n)return -1;
    for(;;){
        int c=key(),to=sel,pick=-1;
        if(c=='q'||c==27||c==3)return -1;
        if(c=='/')return ask_words()?G_SEARCH:G_STAY;
        if(c=='n'&&n==9&&qpage<9){qpage++; return G_SEARCH;}
        if(c=='p'&&qpage){qpage--; return G_SEARCH;}
        if(c>='1'&&c<'1'+n)pick=to=c-'1';
        else if(c=='\r')pick=sel;
        else if(c=='h'&&sel)to=sel-1;
        else if(c=='l'&&sel+1<n)to=sel+1;
        else if(c=='k'&&sel>=3)to=sel-3;
        else if(c=='j'&&sel+3<n)to=sel+3;
        if(pick>=0){
            char link[64];
            if(grid_link(list,pick,link,sizeof link)&&take(link)){*cell=pick; return G_PLAY;}
            continue;
        }
        if(to!=sel){grid_mark(list,sel,to,qpage); sel=to;}
        if(c)continue;
        if(next<n){ /* no key waiting: the next picture */
            char link[200],at[64]=""; unsigned size;
            const char *id=grid_link(list,next,link,sizeof link)?strstr(link,"v="):NULL;
            if(id)snprintf(at,sizeof at,"/vi/%.11s/default.jpg",id+2);
            if(at[0]&&os->wifi_state()==PLAT_WIFI_UP&&(size=picture("i.ytimg.com",at)))grid_pic(next,ring,size);
            next++;
        }else os->sleep(10);
    }
}

/* ---- pins: Pinterest, the player's pins.h over our link and screen ---- */
static jmp_buf pins_out;
static int pin_key(void){int c=key(); return c>0&&c<FROM_COMPUTER?c:-1;}
static void pin_ask(char *words){ if(!ask_words())longjmp(pins_out,1); strcpy(words,query+1); }
#define PINS_LINK
#define key() pin_key()
#define ask_words(x) pin_ask(words)
#define back_to_os() longjmp(pins_out,1)
#define sleep_ms(ms) os->sleep(ms)
#define printf(...) ((void)0)
#define cyw43_arch_poll() ((void)0)
#define kb_asleep() 0
#define woke(c) 1
#define time_reached(t) 1
#define keyboard_call() ((void)0)
static const int kb_skip,hush;
static void pins_fail(const char *why){ trouble(why); longjmp(pins_out,1); }
#include "pins.h"
#undef key
#undef ask_words
#undef back_to_os
#undef sleep_ms
#undef printf
static int pins(const char *words){
    static char typed[sizeof query];
    size_t lent=0; file=os->lend(&lent); file_cap=(unsigned)lent;
    if(!file){trouble("pins: not from a program"); return PLAT_EIO;}
    snprintf(query,sizeof query,"\x03%s",words);
    if(!setjmp(pins_out)){
        if(*words)strcpy(typed,query+1); else pin_ask(typed);
        pins_wait();
        pins_loop(typed);
    }
    shut(); load_end(); return PLAT_OK;
}

static int run(const struct core *core,const char *words){
    os=core; os->screen(1);
    for(int i=0;i<256;i++){ty[i]=(i-16)*75+32; tv_r[i]=(i-128)*102; tv_g[i]=(i-128)*-52; tu_g[i]=(i-128)*-25; tu_b[i]=(i-128)*129;}
    act=A_NONE; list[0]=0; qpage=0;
    if(words[0]==3)return pins(words+1);
    int search=1,cell=0,direct=!strncmp(words,"https://",8);
    if(direct){
        if(!take(words)){trouble("not a YouTube video link"); return PLAT_EINVAL;}
        query[0]=0; lcd_bar(0,1,0);
        int how=play(-1);
        if(how!=A_SEARCH||!ask_words())goto out;
    }else{
        snprintf(query,sizeof query,"%s",words);
        if(!query[query[0]==2]&&!ask_words())goto out;
    }
    for(;;){
        act=A_NONE;
        if(search){
            static char was[sizeof query]; static int was_page;
            load_end(); lcd_bar(0,1,0); grid_wait(0);
            if(search_page()){snprintf(was,sizeof was,"%s",query); was_page=qpage;}
            else{
                if(act==A_QUIT)break;
                if(!act)trouble(os->wifi_state()==PLAT_WIFI_UP?"nothing found":"no Wi-Fi");
                if(list[0]){strcpy(query,was); qpage=was_page;} /* the one on screen before */
                else if(!ask_words())break;
                else continue;
            }
            search=0;
        }
        int r=browse(&cell);
        if(r<0)break;
        if(r==G_SEARCH){search=1; continue;}
        if(r!=G_PLAY)continue;
        int how=play(cell);
        if(how==A_QUIT)break;
        if(how==A_SEARCH&&ask_words())search=1;
    }
out:
    os->core1_stop(); shut(); os->speed(0); load_end();
    return PLAT_OK;
}

#ifdef __arm__ /* what the C library asks for: no heap, no files */
void *_sbrk(ptrdiff_t n){(void)n; return (void *)-1;}
void __assert_func(const char *f,int l,const char *fn,const char *what){(void)f;(void)l;(void)fn;(void)what; for(;;);}
void *memalign(size_t a,size_t n){(void)a;(void)n; return NULL;}
void __aeabi_unwind_cpp_pr0(void){} /* setjmp asks for it */
#endif

APP("yt", "videos", run);
