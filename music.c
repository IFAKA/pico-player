/* `music` as an app inside picoos (its core.h): the search box, the grid and the songs on the headphones, with no restart,
 * so Wi-Fi, keyboard and headphones stay connected. Everything goes through struct core: no SDK, one core, one TLS
 * connection at a time. picoos starts it when headphones are paired; with none, `music` is the player's (stream.c).
 * The list, the queue and the way back are only in RAM. music_test.py runs all of it on the Mac. */
#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "core.h"
#include "plat.h"
#include "sound.h"
#include "box.h"

static const struct core *os;

#define LCD_W 320
#define LCD_H 240
#define PICTURES (132*1024u)  /* grid.h's pictures; while a song plays, the decoder's memory sits over the grid's */
#define SPEAKER (48*1024)     /* what waits for the headphones: nothing else ever writes here */
static unsigned char pictures[PICTURES] __attribute__((aligned(8)));
static unsigned char speaker[SPEAKER] __attribute__((aligned(8)));

void sound_start(void *mem,int size){os->sound_start(mem,size);}
int sound_state(void){return os->sound_state();}
const char *sound_name(void){return os->sound_name();}
void sound_play(int on){os->sound_play(on);}
void sound_drop(void){os->sound_drop();}
uint32_t sound_played(void){return os->sound_played();}
void sound_poll(void){os->sound_poll();}
void sound_volume(int p){os->sound_volume(p);}
void sound_stop(void){}
int sound_room(void){return os->sound_room();}
void sound_write(const int16_t *lr,int n){os->sound_write(lr,n);}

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
    static uint8_t buf[LCD_W*2*4];
    if(w<=0||h<=0)return;
    for(int i=0;i<w*(h<4?h:4);i++){buf[2*i]=colour>>8; buf[2*i+1]=colour;}
    for(int r=0;r<h;r+=4)os->blit(x,y+r,w,h-r<4?h-r:4,buf);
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
static int song_screen; /* the cover is up: words go under it */
static void song_say(const char *t){
    char b[54]; int n=strlen(t); if(n>53)n=53; int pad=(53-n)/2;
    snprintf(b,sizeof b,"%*s%.*s%*s",pad,"",n,t,53-n-pad,""); text(1,166,1,b,C_GREY);
}
static void status(const char *t){
    if(waiting){ char a[17]; const char *b=strlen(t)>16?strchr(t,' '):0; snprintf(a,sizeof a,"%.*s",b?(int)(b-t):16,t); wait_say(a,b?b+1:""); }
    else if(loading)load_say(t);
    else if(song_screen)song_say(t);
    else notice(t);
}
static void trouble(const char *why){ /* the reason stays for 3 s */
    load_end(); lcd_bar(0,1,0); rect(0,LCD_H-14,LCD_W,4,0xF800); notice(why);
    os->sleep(3000);
}

/* ---- keys ---- */
static int key(void){ /* one key without waiting, 0 = none; arrows come as h j k l */
    if(!os->key_ready(0))return 0;
    int k=os->read_key();
    switch(k){
    case KEY_UP: return 'k';
    case KEY_DOWN: return 'j';
    case KEY_LEFT: return 'h';
    case KEY_RIGHT: return 'l';
    case KEY_ENTER: return '\r';
    case KEY_BACKSPACE: return 8;
    }
    return k>0&&k<128?k:0;
}

/* ---- what to do next: set by a key, seen by every loop ---- */
enum {A_NONE,A_QUIT,A_BACK,A_NEXT,A_PREV,A_ENDED,A_SEEK,A_SEARCH,A_ABOUT,A_FAILED};
static int act;
static int stopped(void){ /* while something loads: q leaves the app, Esc or b drops it */
    int c=key();
    if(c=='q'||c==3)act=A_QUIT; else if(c==27||(c=='b'&&song_screen))act=A_BACK;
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

#define RING 24576u
static unsigned char ring[RING]; static unsigned rd,wr;
#define LIST_CAP 3840
#define ALL_CAP (12*1024-512)
static char list[LIST_CAP],all[ALL_CAP],all_query[100],olak[48],queue[LIST_CAP];
static char query[100]; static int qpage;
static char request[4096];

/* ---- network: the one connection ---- */
static char peer[64]; /* who it is to; "" = closed */
static void shut(void){os->link_close(); peer[0]=0;}
static int dial(const char *to){
    shut();
    if(os->link_open(to,443,1,link_roots,LINK_ROOTS)!=PLAT_OK)return 0;
    snprintf(peer,sizeof peer,"%s",to); return 1;
}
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

/* ---- the song's bytes ---- */
static unsigned got,total,heard_at,retry_at; static int linked,over,tries,dead;
static int connect_song(void){ /* ask for everything from byte `got` on; 1 = its bytes are coming */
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
        memcpy(ring+at,head+hend,first); memcpy(ring,head+hend+first,k-first); wr+=k; got+=k;
        linked=1; heard_at=os->millis(); if(got>=total){over=1; shut();}
        return 1;
    }
    shut(); return 0;
}
static void pump(void){ /* never waits, but for a connection that has to be made again */
    if(over||dead)return;
    unsigned now=os->millis(),room=RING-(wr-rd);
    if(!linked){
        if(room<sizeof head||(int)(now-retry_at)<0||os->wifi_state()!=PLAT_WIFI_UP){ os->key_ready(0); return; }
        if(++tries>8){dead=1; return;}
        if(!connect_song())retry_at=os->millis()+1000u*(unsigned)tries;
        return;
    }
    if(!room){heard_at=now; return;}
    unsigned at=wr%RING,n=RING-at<room?RING-at:room;
    long k=os->link_recv(ring+at,n,0);
    if(k>0){ wr+=(unsigned)k; got+=(unsigned)k; heard_at=now; tries=0; if(got>=total){over=1; shut();} }
    else if(k<0||now-heard_at>8000u){shut(); linked=0; retry_at=now;}
}
static void open_from(unsigned byte){ shut(); rd=wr=0; got=byte; over=dead=tries=0; linked=0; retry_at=os->millis(); }

/* ---- demux.h and song.h: from the ring to the headphones ---- */
static unsigned fpos;
static int get(void *p,unsigned n);
static int put(const void *p,unsigned n);
static void keep(void);
static union {unsigned char b[8192]; long align;} boxmem; /* demux.h holds one moov or moof at a time */
static void *box_alloc(size_t n){return n<=sizeof boxmem?boxmem.b:NULL;}
#define malloc(n) box_alloc(n)
#define free(p) ((void)(p))
#include "demux.h"
#include "song.h"
#undef malloc
#undef free
#define SONG_AT ((offsetof(thumb_t,small)+7)&~7u)
_Static_assert(SONG_AT+sizeof(struct song)<=PICTURES,"the decoder does not fit the pictures' memory");

static char vid[12],ask[12],title[44],by[28],next_link[64],resume[64],queued_row[200];
static int queued_now,paused,shown,all_in,dirty;
static unsigned shown_sec;
/* repeat (0 off, 1 this song, 2 the list), shuffle, volume in tens */
static struct {unsigned char repeat,shuffle,volume; unsigned seed;} mode={0,0,2,0};
#define SEED (mode.shuffle?mode.seed|1:0)

/* ---- the song screen ---- */
static const uint8_t ic_play[7]={0x60,0x78,0x7E,0x7F,0x7E,0x78,0x60},ic_pause[7]={0x66,0x66,0x66,0x66,0x66,0x66,0x66},
    ic_wait[7]={0x7F,0x22,0x14,0x08,0x14,0x22,0x7F},ic_next[7]={0x45,0x65,0x75,0x7F,0x75,0x65,0x45},ic_list[7]={0x7F,0,0,0x7F,0,0,0x7F},
    ic_search[7]={0x38,0x44,0x44,0x44,0x38,0x06,0x03},ic_quit[7]={0x41,0x22,0x14,0x08,0x14,0x22,0x41};
static void dot(uint16_t *o,int x,int w,int fg){ for(int i=x;i<x+w;i++)if(i>=0&&i<LCD_W)o[i]=__builtin_bswap16((uint16_t)fg); }
static void put_text(uint16_t *o,int r,int x,const char *t,int fg){
    if(r<0||r>6)return;
    for(;*t&&x<=LCD_W-6;x+=6){ const uint8_t *g=letter(&t); for(int k=0;k<5;k++)if(g[k]>>r&1)dot(o,x+k,1,fg); }
}
static void put_icon(uint16_t *o,int r,int x,const uint8_t *bits,int sc,int fg){
    if(r<0||r>=7*sc)return;
    for(int c=0;c<7;c++)if(bits[r/sc]>>(6-c)&1)dot(o,x+c*sc,sc,fg);
}
static void clock_text(char *t,unsigned sec){
    if(sec>=3600)snprintf(t,12,"%u:%02u:%02u",sec/3600,sec/60%60,sec%60); else snprintf(t,12,"%u:%02u",sec/60,sec%60);
}
static void paint(int state){ /* the 64 rows under the cover */
    char now[12],len[12]=""; unsigned ms=song_ms(); int bar=0;
    clock_text(now,ms/1000);
    if(totalms){clock_text(len,totalms/1000); bar=ms>=totalms?LCD_W-16:(int)((long long)ms*(LCD_W-16)/totalms);}
    static const struct {int x; const uint8_t *icon; const char *key;} hint[]={{100,ic_next,"n"},{140,ic_list,"b"},{180,ic_search,"/"},{220,ic_quit,"q"}};
    for(int y=LCD_H-64;y<LCD_H;y++){
        uint16_t *o=line[0]; memset(o,0,LCD_W*2);
        put_text(o,y-(LCD_H-58),8,title,C_WHITE); put_text(o,y-(LCD_H-46),8,by,C_GREY);
        if(y>=LCD_H-26&&y<LCD_H-23){dot(o,8,LCD_W-16,C_TRACK); dot(o,8,bar,C_CYAN);}
        put_text(o,y-(LCD_H-13),8,now,C_WHITE); put_text(o,y-(LCD_H-13),LCD_W-8-6*(int)strlen(len),len,C_GREY);
        put_icon(o,y-(LCD_H-17),56,state==SONG_PLAYING?ic_play:state==SONG_PAUSED?ic_pause:ic_wait,2,C_CYAN);
        for(int i=0;i<4;i++){ put_icon(o,y-(LCD_H-13),hint[i].x,hint[i].icon,1,C_DIM); put_text(o,y-(LCD_H-13),hint[i].x+10,hint[i].key,C_DIM); }
        os->blit(0,y,LCD_W,1,(const uint8_t *)o);
    }
}
#define COVER 160
static void cover(unsigned n){ /* the square middle of the video's picture, from ring */
    load_end(); lcd_bar(0,1,0);
    if(!n||!thumb_read(ring,n)){rect((LCD_W-COVER)/2,4,COVER,COVER,0x2104); return;}
    int h=T->h_,w=T->w,side=h<w?h:w; uint16_t *o=line[0];
    for(int y=0;y<COVER;y++){
        const uint16_t *s=T->px+((h-side)/2+y*side/COVER)*w+(w-side)/2;
        for(int x=0;x<COVER;x++)o[x]=s[x*side/COVER];
        os->blit((LCD_W-COVER)/2,4+y,COVER,1,(const uint8_t *)o);
    }
}
static void volume_say(void){ char b[54]; snprintf(b,sizeof b,"volume %d    -/= change    space pause    h l jump",mode.volume*10); song_say(b); }
static void say_state(int s){
    char b[54];
    if(os->wifi_state()!=PLAT_WIFI_UP&&(s==SONG_BUFFERING||s==SONG_LOADING))song_say("no network");
    else if(s==SONG_CONNECTING){snprintf(b,sizeof b,"connecting to %.30s",sound_name()); song_say(b);}
    else if(s==SONG_GONE){snprintf(b,sizeof b,"%.20s is not there: switch it on, then space",sound_name()); song_say(b);}
    else if(s==SONG_PLAYING)volume_say();
    else song_say(s==SONG_LOADING?"loading":s==SONG_BUFFERING?"buffering":s==SONG_PAUSED?"paused    space plays":"");
}

/* ---- the lists: what comes next ---- */
static const char *whole_rows(void){ return all[0]&&!strcmp(all_query,query)?all:NULL; } /* the whole album or playlist on screen */
static const char *list_rows(void){ /* what next and previous walk: the whole one when this song is on it */
    char link[64]; const char *a=whole_rows();
    return a&&track_step(a,vid,TRACK_NEXT,0,link,sizeof link)?a:list;
}
static void remember(void){ /* this song's words and the next one's link */
    char len[12],any[64];
    track_find(list,vid,title,sizeof title,by,sizeof by,len,sizeof len,next_link,sizeof next_link);
    const char *a=whole_rows();
    if(a&&track_step(a,vid,TRACK_NEXT,0,any,sizeof any))
        track_find(a,vid,title,sizeof title,by,sizeof by,len,sizeof len,next_link,sizeof next_link);
    if(queued_now){
        if(!title[0])track_find(queued_row,vid,title,sizeof title,by,sizeof by,len,sizeof len,next_link,sizeof next_link);
        snprintf(next_link,sizeof next_link,"%s",resume);
    }
}
static int take(const char *link){ /* 1 = it is now the song */
    const char *id=strstr(link,"v=");
    if(!id||strlen(id+2)<11)return 0;
    memcpy(vid,id+2,11); memcpy(ask,id+2,11); return 1;
}

/* One page of the list, or what a key asked about. 0 = nothing came: the list on screen stays */
static int search_page(void){
    char *rows=(char *)ring,*every=(char *)ring+8192; int again;
    _Static_assert(8192+ALL_CAP<=RING,"ring");
    linked=0; status("SEARCHING");
    yts_start(rows,LIST_CAP,qpage,query);
    do{
        again=0;
        if(ys.mode==YM_INSIDE){ys.all=every; ys.allcap=ALL_CAP; every[0]=0;}
        int ok=ask_json(query[0]==2?"music.youtube.com":yth_host,yts_request(request,sizeof request,query),yts_feed);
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
    if(ys.all){memcpy(all,every,ALL_CAP); snprintf(all_query,sizeof all_query,"%s",query); olak[0]=0; if(ys.olen)snprintf(olak,sizeof olak,"%s",ys.olak);}
    return 1;
}
static int first_of_list(void){ char link[64]; track_step(list,"",TRACK_FIRST,0,link,sizeof link); return link[0]&&take(link); }
static int radio(void){ /* the album or playlist is over: its radio, and when that ends the last song's */
    if(query[0]!=2||query[1]!=6)return 0;
    const char *id=query+2; int len=(int)strcspn(id,"\x1f\x1e");
    char seed[64],note[sizeof query];
    if(!strncmp(id,"MPRE",4)&&!strncmp(olak,"OLAK5uy_",8))snprintf(seed,sizeof seed,"RDAMPL%.47s",olak);
    else if(!strncmp(id,"VL",2))snprintf(seed,sizeof seed,"RDAMPL%.*s",len-2,id+2);
    else snprintf(seed,sizeof seed,"RDAMVM%.11s",ask);
    snprintf(note,sizeof note,"\x02\x06%s%s",seed,id+len); strcpy(query,note); qpage=0;
    return search_page()&&first_of_list();
}
static int step(int how){ char link[64]; track_step(list_rows(),vid,how,SEED,link,sizeof link); return link[0]&&take(link); }
static int go_next(void){ /* 1 = vid is the next song */
    if(queue[0]){
        size_t n=strcspn(queue,"\n"); char link[64];
        if(n&&queue[n]&&n+2<sizeof queued_row){
            memcpy(queued_row,queue,n+1); queued_row[n+1]=0; memmove(queue,queue+n+1,strlen(queue+n+1)+1);
            const char *tab=strchr(queued_row,'\t');
            if(tab){
                if(!queued_now)snprintf(resume,sizeof resume,"%s",next_link);
                track_copy(link,sizeof link,tab+1,queued_row+n); queued_now=1;
                if(take(link))return 1;
            }
        }else queue[0]=0;
    }
    queued_now=0;
    if(mode.shuffle&&(step(TRACK_NEXT)||step(TRACK_FIRST)))return 1;
    if(next_link[0]&&take(next_link))return 1;
    if(mode.repeat==2&&step(TRACK_FIRST))return 1;
    if(list_rows()!=list)return radio();
    char any[64];
    if(qpage>=9||!track_step(list,vid,TRACK_NEXT,0,any,sizeof any))return 0;
    qpage++;
    if(search_page()&&first_of_list())return 1;
    qpage--; return 0;
}
static int go_prev(void){ queued_now=0; return step(TRACK_PREV)||((mode.shuffle||mode.repeat==2)&&step(TRACK_LAST)); }

/* ---- while a song plays ---- */
static int seek_ms;
static void song_keys(void){
    int c=key(),by_=0;
    if(!c)return;
    if(c=='+')c='=';
    if(c=='q'||c==3)act=A_QUIT;
    else if(c=='b')act=A_BACK;
    else if(c=='/')act=A_SEARCH;
    else if(c=='n')act=A_NEXT;
    else if(c=='p')act=A_PREV;
    else if(c=='a'||c=='i'){seek_ms=c; act=A_ABOUT;}
    else if(c=='r'){mode.repeat=(mode.repeat+1)%3; song_say(mode.repeat==1?"REPEAT SONG":mode.repeat==2?"REPEAT ALL":"REPEAT OFF");}
    else if(c=='s'){mode.shuffle^=1; mode.seed=os->millis()*2654435761u; song_say(mode.shuffle?"SHUFFLE ON":"SHUFFLE OFF");}
    else if(c=='-'||c=='='){ int v=mode.volume+(c=='-'?-1:1); mode.volume=(unsigned char)(v<0?0:v>10?10:v); sound_volume(mode.volume*10); volume_say(); }
    else if(c=='\t')song_say("no list while a song plays: b goes to it");
    else if(c==' '){
        if(sound_state()==SOUND_GONE)sound_start(speaker,SPEAKER); /* try the headphones again */
        else paused^=1;
        shown=-1;
    }
    else if(c=='h')by_=-10000; else if(c=='l')by_=10000; else if(c=='j')by_=-60000; else if(c=='k')by_=60000;
    if(by_&&segs){ seek_ms=(int)song_ms()+by_; if(seek_ms<0)seek_ms=0; act=A_SEEK; }
}
static void tick(void){ /* the network, the sound, the keys and the screen: from every wait of the decoder, and after each frame */
    pump(); sound_poll(); song_keys();
    sound_play(song_flows(all_in)&&!paused);
    int s=song_state(all_in,paused,os->millis());
    if(s!=shown){shown=s; say_state(s); dirty=1;}
    if(song_ms()/1000!=shown_sec){shown_sec=song_ms()/1000; dirty=1;}
    if(dirty){dirty=0; paint(s);}
}
static int get(void *p,unsigned n){
    unsigned char *d=p; fpos+=n;
    while(n){
        if(act)return 0;
        unsigned have=wr-rd;
        if(!have){ if(over||dead)return 0; tick(); if(wr==rd&&!act)os->sleep(2); continue; }
        unsigned k=have<n?have:n,at=rd%RING,first=RING-at<k?RING-at:k;
        memcpy(d,ring+at,first); memcpy(d+first,ring,k-first); rd+=k; d+=k; n-=k;
    }
    return 1;
}
static int put(const void *p,unsigned n){return song_put(p,n);}
static void keep(void){song_keep(); tick();}
static int song_wait(void){ tick(); if(!act)os->sleep(2); return !act; }

/* Without an account, albums list video uploads: find the song itself in a songs search. `vid` stays for next and previous */
static void song_version(void){
    char any[64]; const char *a=whole_rows();
    if(!a||!title[0]||!track_step(a,vid,TRACK_NEXT,0,any,sizeof any))return;
    char q[sizeof query];
    snprintf(q,sizeof q,"\x02%s %.*s",title,(int)strcspn(by,",&"),by);
    yts_start((char *)ring,1200,0,q);
    ask_json("music.youtube.com",yts_request(request,sizeof request,q),yts_feed);
    yts_finish(); track_song((char *)ring,vid,title,by,ask);
}
static int player_url(void){ /* the address of the song's sound, split into host and path */
    ytp_itag=140; ytp_reset();
    int n=ytp_request(request,sizeof request,ask);
    return ask_json(yth_host,n,ytp_feed)&&split();
}

/* One song, from the address to its last sample. Returns what ended it */
static int play_one(int cell){
    act=A_NONE; paused=0; all_in=0; shown=-1; shown_sec=~0u;
    remember(); sound_drop();
    if(cell<0){lcd_bar(0,1,0);}
    load_start(title,cell); status("FINDING SONG"); song_screen=1;
    if(!online())return act?act:(trouble("no Wi-Fi"),A_FAILED);
    song_version();
    if(act)return act;
    char at[40]; snprintf(at,sizeof at,"/vi/%.11s/default.jpg",ask);
    unsigned n=picture("i.ytimg.com",at);
    cover(n); paint(SONG_LOADING); song_say("asking YouTube");
    if(!player_url())return act?act:(song_say("YouTube said no"),os->sleep(3000),A_FAILED);
    song_say("loading");
    is_song=0; segs=0; totalms=0; setlen=0; fpos=0; trex_size=0; timed=0;
    song_begin(pictures+SONG_AT,os->millis()); sound_volume(mode.volume*10);
    open_from(0); pump(); /* the first handshake from here, not from deep inside the decoder: the stack is picoos's */
    for(;;){
        demux();
        if(act==A_SEEK){
            act=A_NONE;
            unsigned i=seg_at(seek_ms);
            sound_drop(); song_jump(segms[i],os->millis()); fpos=segoff[i]; open_from(segoff[i]); shown=-1;
            continue;
        }
        if(act)break;
        if(dead){song_say("connection lost"); os->sleep(3000); return A_FAILED;}
        all_in=1; /* all of it is decoded: let the speaker run out, a jump back may still come */
        while(!act){ tick(); if(shown==SONG_ENDED||shown==SONG_BROKEN)break; os->sleep(2); }
        if(act==A_SEEK){all_in=0; act=A_NONE; unsigned i=seg_at(seek_ms); sound_drop(); song_jump(segms[i],os->millis()); fpos=segoff[i]; open_from(segoff[i]); shown=-1; continue;}
        if(!act)act=shown==SONG_BROKEN?A_FAILED:A_ENDED;
        if(act==A_FAILED){song_say("cannot play this song"); os->sleep(3000);}
        break;
    }
    return act;
}
/* The chosen song, then what follows it, until a key or the end. Returns A_QUIT, A_BACK (the list), A_SEARCH or A_ABOUT */
static int play(int cell){
    queued_now=0; resume[0]=0;
    for(;;){
        int how=play_one(cell); cell=-1;
        sound_play(0); sound_drop(); shut(); linked=0;
        if(how==A_QUIT||how==A_BACK||how==A_SEARCH||how==A_ABOUT||how==A_FAILED)break;
        act=A_NONE; status(how==A_PREV?"PREVIOUS":"NEXT");
        if(how==A_ENDED&&mode.repeat==1)continue;
        if(how==A_PREV?go_prev():go_next())continue;
        if(act){how=act; break;}
        if(how==A_ENDED){song_say("the end"); os->sleep(2000); how=A_BACK; break;}
        song_say("no other song"); os->sleep(1000); /* there is no other one: this one again */
    }
    song_screen=0; load_end();
    return act==A_ABOUT?A_ABOUT:act==A_QUIT?A_QUIT:act==A_SEARCH?A_SEARCH:A_BACK;
}

/* ---- the search box and the grid ---- */
static void box_draw(const char *words,int up){
    char b[124];
    text(4,LCD_H/2-40,2,"search YouTube Music:",C_GREY);
    snprintf(b,sizeof b,"%s_%25s",box_tail(words,25),""); text(4,LCD_H/2-8,2,b,C_WHITE);
    text(4,LCD_H-40,1,up?"Wi-Fi ready     ":"joining Wi-Fi...",up?C_CYAN:C_GREY);
    text(4,LCD_H-18,1,"Enter search   Esc back",C_DIM);
}
static int ask_words(void){ /* 1 = query is new, 0 = left */
    char words[95]=""; int up=-1,changed=1;
    lcd_bar(0,1,0);
    for(;;){
        int now=os->wifi_state()==PLAT_WIFI_UP;
        if(changed||now!=up){up=now; box_draw(words,up); changed=0;}
        if(!os->key_ready(20))continue;
        int k=os->read_key(); if(k==KEY_EOF)return 0;
        int r=box_typed(words,sizeof words-1,k); changed=1;
        if(r<0)return 0;
        if(r>0&&*words)break;
    }
    snprintf(query,sizeof query,"\x02%s",words); qpage=0; return 1;
}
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
enum {G_STAY,G_SEARCH,G_PLAY};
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
/* The grid until a song is chosen (G_PLAY, *cell), another list is wanted (G_SEARCH) or the app ends (-1) */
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
            int r=music_key(c,pick>=0?pick:sel);
            if(r!=G_STAY){*cell=pick>=0?pick:sel; return r;}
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

static int run(const struct core *core,const char *words){
    os=core; os->screen(1);
    char saved[2]={0};
    if(os->load("/.music",saved,1)==1&&saved[0]>='0'&&saved[0]<='0'+10)mode.volume=(unsigned char)(saved[0]-'0');
    unsigned volume_was=mode.volume;
    act=A_NONE; queue[0]=0; list[0]=0;
    sound_start(speaker,SPEAKER);
    if(sound_state()==SOUND_NONE){trouble("no headphones: bt sound"); return PLAT_ENODEV;}
    sound_volume(mode.volume*10);
    snprintf(query,sizeof query,"%s",*words?words:"\x02");
    qpage=0;
    int search=1,cell=0;
    if(!query[1]&&!ask_words())goto out;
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
        if(how==A_SEARCH){ if(ask_words())search=1; continue; }
        if(how==A_ABOUT){ music_into(seek_ms=='a'?7:14,vid,11,seek_ms=='a'?title:by); search=1; }
    }
out:
    sound_play(0); sound_drop(); shut();
    if(mode.volume!=volume_was){saved[0]=(char)('0'+mode.volume); os->save("/.music",saved,1);}
    return PLAT_OK;
}

#ifdef __arm__ /* what the C library asks for: no heap, no files */
void *_sbrk(ptrdiff_t n){(void)n; return (void *)-1;}
void __assert_func(const char *f,int l,const char *fn,const char *what){(void)f;(void)l;(void)fn;(void)what; for(;;);}
#endif

APP("music", "songs on the headphones", run);
