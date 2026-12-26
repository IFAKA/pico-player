/* `play`: YouTube videos, YouTube Music songs and Pinterest pictures, one app inside picoos (its core.h), so Wi-Fi, keyboard and
 * headphones stay connected: `play`, `yt`, `music` and `pins` all start it, and the browser for a video link. Everything goes
 * through struct core: no SDK. It stands in the player's slot of flash, and its memory starts below the other apps'
 * (picoos's Makefile: RAM_AT). play.c: the screen, keys, network, search box and grid; video.h; music.h (songs on the
 * headphones); pins.h. video_test.py, music_test.py and pins in the first run all of it on the Mac. */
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
#include "sound.h"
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
#define SOUNDS (54*1024+512)    /* a video's sound on the headphones (film.h). The decoder's other memory is all borrowed */
#define THUMBS (132*1024)     /* grid.h's pictures; while a song plays, the song decoder's memory sits over the grid's */
#define SPEAKER (48*1024)     /* what waits for the headphones */
#define SONG_RING 24576u      /* a song's bytes, and the rows of a list */
#define VIDEO_RING 8192u      /* a video's bytes not decoded yet; the network holds the rest */
#define LIST_CAP 3840
#define ALL_CAP (12*1024-512) /* a whole album or playlist */
/* The big memory, once. A run is videos, songs or pins and never changes: nothing of another kind is live in it, core 1 runs
 * only for videos, and only songs hand a piece of it (speaker) to picoos, which lets go of it when the app ends. */
static union {
    /* video. nal stands between: a damaged picture that runs past `pictures` does not reach the sound */
    struct { unsigned char pictures[PICTURES],nal[NAL_MAX+8],sound[SOUNDS] __attribute__((aligned(8))); } v;
    struct { unsigned char thumbs[THUMBS],speaker[SPEAKER],ring[SONG_RING],box[8192]; char all[ALL_CAP],queue[LIST_CAP];
        char long_request[4096],resume[64],queued_row[200],all_query[100],album_ref[48]; } m; /* songs */
} mem __attribute__((aligned(128)));
_Static_assert(sizeof mem==sizeof mem.v,"songs need more than videos leave");
#define pictures mem.v.pictures
#define nal mem.v.nal
#define queue mem.m.queue
static uint32_t stack1[2048];
static int songs; /* this run: music on the headphones */
/* repeat (0 off, 1 this song, 2 the list), shuffle, volume in tens (videos have the same) */
static struct {unsigned char repeat,shuffle,volume; unsigned seed;} mode={0,0,2,0};

/* ---- the screen ---- */
#include "ui.h"
static uint16_t line[2][LCD_W*2];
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
        for(int r=0;r<h;r++)for(int k=0;k<w;k++){int on=k/sc<5&&r/sc<7&&(g[k/sc]>>(r/sc)&1); px[n++]=on?fg>>8:fg?0:255; px[n++]=on?fg&255:fg?0:255;}
        os->blit(x,y,w,h,px);
    }
}
static void lcd_bar(int done,int total,int colour){ /* a line at the bottom; colour 0 = clear the screen */
    int w=colour?(int)((long long)done*LCD_W/total):LCD_W,y=colour?LCD_H-14:0,h=colour?4:LCD_H;
    rect(0,y,w,h,colour);
}
#include "grid.h"

static char query[100]; static int is_music;
static void trouble(const char *why){ /* the reason stays for 3 s */
#ifdef HOSTLOG
    fprintf(stderr,"trouble %s\n",why);
#endif
    char b[54]; snprintf(b,sizeof b,"%s: %s",query[0]==3?"pins":songs||is_music?"music":"yt",why); load_end(); lcd_bar(0,1,0); bar(b,"");
    os->sleep(3000);
}


/* ---- keys: the bytes themselves, because the computer that plays the sound talks in ESC[9x~ ---- */
#define FROM_COMPUTER 1000 /* + 97, 98, 99 */
static int key(void){ /* one key without waiting, 0 = none; arrows come as h j k l, Esc as 27 */
    int c=os->read_byte(0);
    if(c<0)return 0;
    if(c=='\n')c='\r';
    if(c==127)c=8;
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
enum {A_NONE,A_QUIT,A_BACK,A_NEXT,A_PREV,A_ENDED,A_SEEK,A_SEARCH,A_ABOUT,A_FAILED};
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

/* The bytes not taken yet of what plays. In a video core 0 puts them in and core 1 takes them. */
/* a video's ring is the head of what picoos lends; its room in our RAM holds decoder code. The decoder gets what follows. */
static unsigned char *vring,*ring; static unsigned ring_size; static volatile unsigned rd,wr;
static char list[LIST_CAP];
static volatile unsigned srd,swr; /* a video's sound bytes (turns.h), taken and put */
static void idle1(void);
static int qpage;
/* a song's questions are longer than a video's, and only its side of `mem` has the room */
static char video_request[3072];
#define request (songs?mem.m.long_request:video_request)
#define REQUEST_MAX (songs?sizeof mem.m.long_request:sizeof video_request)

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
        status("joining Wi-Fi...");
        if(stopped()||os->millis()-from>30000u)return 0;
        os->sleep(20);
    }
    return 1;
}
/* A question whose answer is read as it arrives: `request` to `to`, every byte to feed. 1 = feed has all it wants. */
static unsigned char chunk[1024];
static int ask_json(const char *to,int n,int (*feed)(const unsigned char *,unsigned)){
    if(n<=0||n>=(int)REQUEST_MAX||!online()||!dial(to)||os->link_send(request,(size_t)n)!=PLAT_OK){shut(); return 0;}
    unsigned heard=os->millis(); int r=0;
    while(!r&&!stopped()){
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
        int n=snprintf(request,REQUEST_MAX,"GET %s HTTP/1.1\r\nHost: %s\r\n\r\n",at,from);
        if(os->link_send(request,(size_t)n)!=PLAT_OK){shut(); continue;}
        int code=read_head(); const char *cl=code?header("Content-Length:"):NULL; unsigned len=cl?strtoul(cl,NULL,10):0;
        if(!code){shut(); continue;}
        if(code!=200||!len||len>ring_size||hlen-hend>len){shut(); return 0;}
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

/* ---- the bytes of a video or a song ---- */
static unsigned got,total,heard_at,retry_at; static int linked,tries,dead; static volatile int over;
#include "turns.h"
static int two; /* this video is fetched as picture and sound in turns */
static int connect_media(void){ /* ask for everything from byte `got` on; 1 = its bytes are coming */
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
        unsigned k=hlen-hend,at=wr%ring_size,first=ring_size-at<k?ring_size-at:k; /* the caller saw to it that the head fits */
        memcpy(ring+at,head+hend,first); memcpy(ring,head+hend+first,k-first); barrier(); wr+=k; got+=k; wake();
        linked=1; heard_at=os->millis(); if(got>=total){over=1; shut();}
        return 1;
    }
    shut(); return 0;
}
static void relink(unsigned at){shut(); linked=0; retry_at=at; turns_again();}
/* MEASURING why a video's sound stutters; goes once that is known. waited: ms with no piece coming, only a question out */
static struct {unsigned at,dry,nopic,got[2],asks,waited,asked_at,aac_ms,aac_n,show_ms,shown,skip,slept,recv_ms,empty_at,empty_ms,late,stops,still_at,still_ms,starve_ms,pics;} st;
static int ask_piece(unsigned now){ /* the next one, if it is its time; 0 = the connection is lost */
    static char tail[256]; int t=turns_next(tail,sizeof tail,host); if(t<0)return 1;
    const char *at=t?tk[1].path:path;
    st.asks++; if(tn.asked==1){st.asked_at=now; heard_at=now;}
    return os->link_send("GET ",4)==PLAT_OK&&os->link_send(at,strlen(at))==PLAT_OK&&os->link_send(tail,strlen(tail))==PLAT_OK;
}
static void pump_two(void){ /* the same for turns.h: one connection, kept, pieces of the two files */
    if(turns_over(0)&&!over){over=1; wake();}
    if(dead){wake(); return;}
    unsigned now=os->millis();
    if(!linked){
        if(!turns_want(0)&&!turns_want(1))return;
        if((int)(now-retry_at)<0||os->wifi_state()!=PLAT_WIFI_UP){ os->key_ready(0); return; }
        if(++tries>8){dead=1; return;}
        turns_again(); heard_at=now;
        if(!dial(host))retry_at=os->millis()+1000u*(unsigned)tries; else linked=1;
        return;
    }
    turns_unstick();
    for(int i=0;i<8;i++){
        if(!ask_piece(now)){relink(now); return;}
        if(!tn.asked){heard_at=now; return;} /* the rings are full: silence is ours */
        if(tn.at==tn.end){
            unsigned r0=os->millis();
            long k=os->link_recv(chunk,sizeof chunk,0);
            unsigned r1=os->millis(); st.recv_ms+=r1-r0;
            if(!k&&!st.empty_at)st.empty_at=r1;
            if(k>0&&st.empty_at){st.empty_ms+=r1-st.empty_at; st.empty_at=0;} /* a piece asked, nothing there */
            if(k<0||(!k&&now-heard_at>8000u)){relink(now); return;}
            if(!k)return;
            tn.at=0; tn.end=(unsigned short)k; heard_at=now;
        }
        unsigned used=0,had0=tk[0].got,had1=tk[1].got; int head_due=!tn.left;
        int r=turns_feed(chunk+tn.at,tn.end-tn.at,&used);
        st.got[0]+=tk[0].got-had0; st.got[1]+=tk[1].got-had1;
        if(r){
            if(r>0&&tn.track[0]==1)tk[1].off=1; /* refused: the picture goes on alone */
            else if(r>0&&head[9]=='3'){ /* the picture's file moved */
                hend=tn.hlen; const char *to=header("Location:"); size_t len=to?strcspn(to,"\r\n"):0;
                if(len>8&&len<sizeof url){memcpy(url,to,len); url[len]=0; if(!split())dead=1;}
            }
            relink(now); return;
        }
        if(head_due&&tn.left&&st.asked_at){st.waited+=os->millis()-st.asked_at; st.asked_at=0;}
        if(tn.asked&&!tn.left&&!st.asked_at)st.asked_at=now;
        if(!used){heard_at=now; return;} /* the picture's ring is full */
        tn.at=(unsigned short)(tn.at+used); tries=0; wake();
    }
}
static void pump(void){ /* never waits, but for a connection that has to be made again */
    if(two){pump_two(); return;}
    if(over||dead){wake(); return;}
    unsigned now=os->millis(),room=ring_size-(wr-rd);
    if(!linked){
        if(room<sizeof head||(int)(now-retry_at)<0||os->wifi_state()!=PLAT_WIFI_UP){ os->key_ready(0); return; }
        if(++tries>8){dead=1; return;}
        if(!connect_media())retry_at=os->millis()+1000u*(unsigned)tries;
        return;
    }
    if(!room){heard_at=now; return;}
    unsigned at=wr%ring_size,n=ring_size-at<room?ring_size-at:room;
    long k=os->link_recv(ring+at,n,0);
    if(k>0){ barrier(); wr+=(unsigned)k; got+=(unsigned)k; heard_at=now; tries=0; if(got>=total){over=1; shut();} wake(); }
    else if(k<0||now-heard_at>8000u){shut(); linked=0; retry_at=now;}
}
static void open_from(unsigned byte){ shut(); rd=wr=0; got=byte; over=dead=tries=0; linked=0; retry_at=os->millis(); }

/* ---- demux.h: the file apart. A video's pictures go to the decoder on core 1, a song's sound to the headphones ---- */
static unsigned fpos; /* how far the file has been read */
static void tick(void);
static int get(void *p,unsigned n){
    unsigned char *d=p; fpos+=n;
    while(n){
        if(songs&&act)return 0;
        unsigned have=wr-rd;
        if(!have){
            if(over&&wr==rd)return 0;
            if(!songs){unsigned f0=os->millis(); idle1(); st.starve_ms+=os->millis()-f0; continue;} /* MEASURING: the decoder has no bytes */
            if(dead)return 0;
            tick(); if(wr==rd&&!act)os->sleep(2); continue;
        }
        barrier();
        unsigned k=have<n?have:n,at=rd%ring_size,first=ring_size-at<k?ring_size-at:k;
        memcpy(d,ring+at,first); memcpy(d+first,ring,k-first); barrier(); rd+=k; d+=k; n-=k;
    }
    return 1;
}
static int put(const void *p,unsigned n);
static void keep(void);
static union {unsigned char b[2048]; long align;} boxmem; /* demux.h holds one moov or moof at a time; a song's are bigger */
static void *box_alloc(size_t n){return songs?n<=sizeof mem.m.box?mem.m.box:NULL:n<=sizeof boxmem?boxmem.b:NULL;}
#define malloc(n) box_alloc(n)
#define free(p) ((void)(p))
#include "demux.h"
#include "song.h"
#include "film.h"
_Static_assert(sizeof(struct film)<=SOUNDS,"the sound does not fit its memory");
#define film_mem ((struct film *)mem.v.sound)
#undef malloc
#undef free
#define SONG_AT ((offsetof(thumb_t,small)+7)&~7u)
_Static_assert(sizeof(thumb_t)<=THUMBS&&SONG_AT+sizeof(struct song)<=THUMBS,"the song decoder does not fit the pictures' memory");

/* ---- what plays ---- */
static char vid[12],ask[12],title[44],by[28],next_link[64];
static int take(const char *link){ /* 1 = it is now what plays */
    const char *id=strstr(link,"v=");
    if(!id||strlen(id+2)<11)return 0;
    memcpy(vid,id+2,11); memcpy(ask,id+2,11); is_music=!strncmp(link,"https://music.",14); return 1;
}
static const char *msg="";
static void clock_text(char *t,unsigned sec){
    if(sec>=3600)snprintf(t,12,"%u:%02u:%02u",sec/3600,sec/60%60,sec%60); else snprintf(t,12,"%u:%02u",sec/60,sec%60);
}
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
static int resolve_ask(int itag){ /* ask /player for the address of this format */
    ytp_itag=itag; ytp_reset();
    int n=ytp_request(request,REQUEST_MAX,ask);
    return ask_json(yth_host,n,ytp_feed);
}
static int resolve(int itag){return resolve_ask(itag)&&split();} /* split into host and path */

static int search_page(void);
#include "video.h"
#include "music.h"

static void status(const char *t){
    if(!songs&&started){msg=t; redraw(); return;}
    if(waiting){ char a[17]; const char *b=strlen(t)>16?strchr(t,' '):0; snprintf(a,sizeof a,"%.*s",b?(int)(b-t):16,t); wait_say(a,b?b+1:""); }
    else if(loading)load_say(t);
    else if(song_screen)song_say(t);
    else bar(t,STOP_KEYS);
}

/* ---- the search box, the list and the grid ---- */
static void box_draw(const char *words,int music,int up){
    char b[124];
    text(4,LCD_H/2-40,2,music==3?"search Pinterest":music?"search YouTube Music":"search YouTube",UI_GREY);
    snprintf(b,sizeof b,"%s_%25s",box_tail(words,25),""); text(4,LCD_H/2-8,2,b,UI_INK);
    bar(up?"":"joining Wi-Fi...","enter search  esc back");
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
/* One page of the list, or what a key of a song asked about. 0 = nothing came: the list on screen stays */
static int search_page(void){
    char *rows=(char *)ring,*every=(char *)ring+8192; int again; /* `every` only for songs: their ring is long enough */
    _Static_assert(8192+ALL_CAP<=SONG_RING&&LIST_CAP<=VIDEO_RING,"rows are gathered in the ring");
    linked=0; status("searching...");
    yts_start(rows,LIST_CAP,qpage,query);
    do{
        again=0;
        if(songs&&ys.mode==YM_INSIDE){ys.all=every; ys.allcap=ALL_CAP; every[0]=0;}
        int ok=ask_json(query[0]==2?"music.youtube.com":yth_host,yts_request(request,REQUEST_MAX,query),yts_feed);
        (void)ok; /* rows that came are the page, however the answer ended */
        if(act)return 0;
        if(ys.found&&ys.mode>=YM_ALBUM_OF){ /* the song's album or artist was found: now what is inside, same name and way back */
            ys.id[ys.idl]=0; char rest[sizeof query]; snprintf(rest,sizeof rest,"%s",query+2+strcspn(query+2,"\x1f\x1e"));
            snprintf(query,sizeof query,"\x02\x06%s%s",ys.id,rest);
            yts_start(rows,LIST_CAP,0,query); again=1;
        }
    }while(again);
    if(!ys.lines)return 0;
    yts_finish(); memcpy(list,rows,LIST_CAP);
    if(ys.all){memcpy(mem.m.all,every,ALL_CAP); snprintf(all_query,sizeof all_query,"%s",query); album_ref[0]=0; if(ys.olen)snprintf(album_ref,sizeof album_ref,"%s",ys.olak);}
    return 1;
}
enum {G_STAY,G_SEARCH,G_PLAY};
static void music_into(int kind,const char *id,int idn,const char *name){ /* inside an album, artist or playlist; a song's album / artist */
    char next[sizeof query]; const char *back=query+1;
    int n=snprintf(next,sizeof next,"\x02%c%.*s\x1f%.24s\x1e",kind,idn,id,name);
    if(n+strlen(back)>=sizeof next){const char *root=strrchr(back,30); if(root)back=root+1;} /* too long a way back: straight to the words */
    snprintf(next+n,sizeof next-n,"%s",back); strcpy(query,next); qpage=0;
}
static void music_kind(int kind){ /* the same words as songs (0), albums, artists or playlists */
    char next[sizeof query],mark[2]={(char)kind,0}; const char *s=strrchr(query,30); s=s?s+1:query+1; s+=*s>=3&&*s<=5;
    snprintf(next,sizeof next,"\x02%s%s",mark,s); strcpy(query,next); qpage=0;
}
static int enqueue(const char *row,int front){ /* how many wait, -1: full */
    unsigned len=(unsigned)strcspn(row,"\n\1"),old=(unsigned)strlen(queue);
    if(old+len+2>LIST_CAP)return -1;
    if(front)memmove(queue+len+1,queue,old+1); else queue[old+len+1]=0;
    char *at=front?queue:queue+old; memcpy(at,row,len); at[len]='\n';
    int n=0; for(const char *s=queue;(s=strchr(s,'\n'));s++)n++;
    return n;
}
static int music_key(int c,int sel){
    char link[200],words[108],who[30],note[40]; const char *back=strchr(query,30);
    if(back&&(c=='b'||c==27||c==8)){memmove(query+1,back+1,strlen(back)); qpage=0; return G_SEARCH;}
    if(c=='s'||c=='a'||c=='r'||c=='t'){music_kind(c=='a'?3:c=='r'?4:c=='t'?5:0); return G_SEARCH;}
    if((c!='o'&&c!='i'&&c!='e'&&c!='w'&&c!='\r')||!grid_link(list,sel,link,sizeof link))return G_STAY;
    grid_words(list,sel,words,who);
    if(link[0]=='b'){ if(c!='\r')return G_STAY; music_into(6,link+2,(int)strcspn(link+2," "),words); return G_SEARCH; }
    if(c=='o'||c=='i'){const char *id=strstr(link,"v="); if(!id)return G_STAY; music_into(c=='o'?7:14,id+2,11,c=='o'?words:who); return G_SEARCH;}
    if(c=='\r')return take(link)?G_PLAY:G_STAY;
    const char *row=list; while(sel--)row=strchr(row,'\n')+1;
    int n=enqueue(row,c=='w'); snprintf(note,sizeof note,n<0?"queue is full":"queued: %d waiting",n); grid_say(note); return G_STAY;
}
/* The grid until a song or a video is chosen (G_PLAY, *cell), another list is wanted (G_SEARCH) or the app ends (-1) */
static int browse(int *cell){
    dimmed=0; load_end(); lcd_bar(0,1,0);
    int n=grid_draw(list,qpage),sel=0,next=0;
    if(!n)return -1;
    for(;;){
        int c=key(),to=sel,pick=-1;
        if(c=='q'||c==27||c==3){ if(!(c==27&&strchr(query,30)))return -1; }
        if(c=='/')return ask_words()?G_SEARCH:G_STAY;
        if(c=='n'&&n==9&&qpage<9){qpage++; return G_SEARCH;}
        if(c=='p'&&qpage){qpage--; return G_SEARCH;}
        if(c>='1'&&c<'1'+n){pick=to=c-'1'; c='\r';}
        else if(c=='h'&&sel)to=sel-1;
        else if(c=='l'&&sel+1<n)to=sel+1;
        else if(c=='k'&&sel>=3)to=sel-3;
        else if(c=='j'&&sel+3<n)to=sel+3;
        if(c){
            int at=pick>=0?pick:sel,r=G_STAY; char link[64];
            if(songs)r=music_key(c,at);
            else if(c=='\r'&&grid_link(list,at,link,sizeof link)&&take(link))r=G_PLAY;
            if(r!=G_STAY){*cell=at; return r;}
        }
        if(to!=sel){grid_mark(list,sel,to,qpage); sel=to;}
        if(c)continue;
        if(next<n){ /* no key waiting: the next picture */
            char link[200],at[180]=""; const char *id=NULL,*from="i.ytimg.com"; unsigned len;
            if(grid_link(list,next,link,sizeof link))id=link[0]=='b'?strchr(link,' '):strstr(link,"v=");
            if(id&&link[0]=='b'&&id[1]!='i'){ /* a cover: as wide as the others, cut to the cell's shape, never progressive */
                from=id[1]=='l'?"lh3.googleusercontent.com":"yt3.googleusercontent.com"; snprintf(at,sizeof at,"/%s=w120-h68-p-l80-rj",id+2);
            }else if(id)snprintf(at,sizeof at,"/vi/%.11s/default.jpg",id+2);
            if(at[0]&&os->wifi_state()==PLAT_WIFI_UP&&(len=picture(from,at)))grid_pic(next,ring,len);
            next++;
        }else os->sleep(10);
    }
}

/* ---- pins: Pinterest, pins.h over our link and screen ---- */
static jmp_buf pins_out;
static int pin_key(void){int c=key(); return c>0&&c<FROM_COMPUTER?c:-1;}
static void pin_ask(char *words){ if(!ask_words())longjmp(pins_out,1); strcpy(words,query+1); }
static void pins_fail(const char *why){ trouble(why); longjmp(pins_out,1); }
#include "pins.h"
static int pins(const char *words){
    static char typed[sizeof query];
    size_t lent=0; unsigned char *more=os->lend(&lent);
    if(!more||lent<COLOURS+4096){trouble("pins: not from a program"); return PLAT_EIO;}
    pins_memory(more,(unsigned)lent);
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
    act=A_NONE; list[0]=0; qpage=0; songs=0;
    if(words[0]==3)return pins(words+1);
    int search=1,cell=0,direct=!strncmp(words,"https://",8);
    unsigned volume_was=mode.volume=2; phones=0;
    if(words[0]!=3){ /* headphones saved? then songs and videos are heard there */
        char saved[2]={0};
        if(os->load("/.music",saved,1)==1&&saved[0]>='0'&&saved[0]<='0'+10)mode.volume=(unsigned char)(saved[0]-'0');
        volume_was=mode.volume;
    }
    if(words[0]==2){ /* music: on the headphones if some are saved, else it plays like a video, its sound on the computer */
        os->sound_aac(0,2); sound_start(mem.m.speaker,SPEAKER); /* songs are made here: SBC */
        if(sound_state()!=SOUND_NONE){
            songs=1; ring=mem.m.ring; ring_size=SONG_RING; queue[0]=0;
            sound_volume(mode.volume*10);
        }
    }else{
        film_call(film_mem);
        if(sound_state()!=SOUND_NONE){phones=1; sound_volume(mode.volume*10);}
    }
    if(!songs){
        size_t lent=0; vring=os->lend(&lent);
        if(!vring||lent<VIDEO_RING){trouble("video: not from a program"); return PLAT_EIO;}
        ring=vring; ring_size=VIDEO_RING;
    }
    if(direct){
        if(!take(words)){trouble("not a YouTube video link"); return PLAT_EINVAL;}
        query[0]=0; lcd_bar(0,1,0);
        int how=play_video(-1);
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
        int how=songs?play_songs(cell):play_video(cell);
        if(how==A_QUIT)break;
        if(how==A_SEARCH&&ask_words())search=1;
        if(how==A_ABOUT){ music_into(about=='a'?7:14,vid,11,about=='a'?title:by); search=1; }
    }
out:
    if(songs){sound_play(0); sound_drop(); shut();}
    else{os->core1_stop(); shut(); os->speed(0); if(phones){sound_play(0); sound_drop();}}
    if(mode.volume!=volume_was){char d=(char)('0'+mode.volume); os->save("/.music",&d,1);}
    load_end();
    return PLAT_OK;
}

#ifdef __arm__ /* what the C library asks for: no heap, no files */
void *_sbrk(ptrdiff_t n){(void)n; return (void *)-1;}
void __assert_func(const char *f,int l,const char *fn,const char *what){(void)f;(void)l;(void)fn;(void)what; for(;;);}
void *memalign(size_t a,size_t n){(void)a;(void)n; return NULL;}
void __aeabi_unwind_cpp_pr0(void){} /* setjmp asks for it */
#endif

APP("play","videos, songs, pictures",run);
