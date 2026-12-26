/* Mac check of `play` (video_test.py and music_test.py run it): play.c as built for the Pico, on a pretend picoos.
 *   ./play_test MEDIA.mp4|.m4a PICTURE.jpg OUTDIR "words" "MS:KEY ..." > heard.s16
 * A key is pressed MS pretend milliseconds after the one before it. KEY: a letter, sp, enter, esc, shot (the screen is
 * written to OUTDIR/N.ppm), count (pictures shown so far), gone / back (the headphones), none (no headphones saved).
 * Requests are written to stderr, what the headphones got to stdout. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include "core.h"
#include "plat.h"
#include "sound.h"

static unsigned now,ticked; static unsigned char fb[240][320][2];
#define FIFO 8192
static int16_t fifo[FIFO*2]; static unsigned waiting_n,played,owed; static int playing,state=SOUND_NONE,no_phones;
/* A slow network, when NET_RTT (ms) is set: a request reaches the server half a round trip later, its answer leaves at
 * NET_KBS KB/s, never more than a TCP window (lwipopts.h) ahead of what was read, and comes half a round trip after that.
 * The processor costs what the board's stats said: 30 ms to draw a picture, 22 ms to make a frame of sound. */
#define WINDOW 23360u
#define MS_MAX 700000
static unsigned rtt,kbs,cpu_owed; static unsigned long long put,sent,taken; /* bytes queued by the server, sent, read */
static unsigned long long *arrived,*read_by,*asked_by,unread; static unsigned net_ms; /* unread: the most that sat in the network at once, the heap's on a Pico */
static void net_to(unsigned t){
    for(;rtt&&net_ms<t&&net_ms+rtt<MS_MAX;net_ms++){
        unsigned m=net_ms+1,half=rtt/2;
        read_by[m]=taken; if(asked_by[m]<asked_by[m-1])asked_by[m]=asked_by[m-1];
        unsigned long long can=m>half?asked_by[m-half]:0,room=(m>half?read_by[m-half]:0)+WINDOW;
        if(can>room)can=room;
        if(can>sent+kbs*1024/1000)can=sent+kbs*1024/1000;
        if(can>sent)sent=can;
        arrived[m+half]=sent; if(arrived[m]>taken&&arrived[m]-taken>unread)unread=arrived[m]-taken;
    }
}
static void clock_to(unsigned t){
    now=t; if(now>600000){fprintf(stderr,"hang\n"); exit(1);}
    net_to(now);
    for(;ticked+10<=now;ticked+=10){
        if(!playing||state!=SOUND_READY){continue;}
        owed+=441; unsigned n=owed/128*128; owed%=128; if(n>waiting_n)n=waiting_n;
        fwrite(fifo,4,n,stdout); memmove(fifo,fifo+2*n,(waiting_n-n)*4); waiting_n-=n; played+=n;
    }
}
static void s_start(void *m,int size){ if(size<8192){fprintf(stderr,"speaker too small\n"); exit(1);} memset(m,0,(size_t)size); state=no_phones?SOUND_NONE:SOUND_READY; }
static int s_state(void){return state;}
static const char *s_name(void){return "Test";}
static void s_play(int on){playing=on;}
static void s_drop(void){waiting_n=played=owed=0;}
static uint32_t s_played(void){return played;}
static void s_poll(void){}
static void s_volume(int p){fprintf(stderr,"volume %d\n",p);}
static int s_room(void){return (int)(FIFO-waiting_n)/128*128;}
static void s_write(const int16_t *lr,int n){
    if(n>s_room()){fprintf(stderr,"wrote more than fits\n"); exit(1);}
    memcpy(fifo+2*waiting_n,lr,(size_t)n*4); waiting_n+=(unsigned)n;
    if(rtt)__atomic_add_fetch(&cpu_owed,11,__ATOMIC_RELAXED); /* half a HE-AAC frame */
}
static int s_aac(const uint8_t *au,int n){ /* AAC_RAW=FILE: `bt aac on`; the frames go to FILE, silence to the headphones */
    static FILE *f; const char *to=getenv("AAC_RAW"); if(!to)return 0;
    if(au){static const int16_t quiet[2048]; if(!f)f=fopen(to,"wb"); unsigned char h[2]={n>>8,n}; fwrite(h,1,2,f); fwrite(au,1,(size_t)n,f); fflush(f); s_write(quiet,1024);}
    return 1;
}

static unsigned frames; static void count(void){fprintf(stderr,"frames %u\n",frames);}
static const char *script; static unsigned key_at; static int pending,shots; static const char *outdir;
static void shot(void){
    char path[512]; snprintf(path,sizeof path,"%s/%d.ppm",outdir,++shots); FILE *f=fopen(path,"wb"); fprintf(f,"P6 320 240 255\n");
    for(int y=0;y<240;y++)for(int x=0;x<320;x++){unsigned c=fb[y][x][0]<<8|fb[y][x][1]; fputc((c>>11)<<3,f); fputc((c>>5&63)<<2,f); fputc((c&31)<<3,f);}
    fclose(f);
}
static char bytes[64]; static unsigned nbytes,atbyte; /* what read_byte still has to give */
static void next_key(void){ /* the next one that is due becomes `pending` */
    while(!pending&&atbyte>=nbytes&&*script){
        unsigned ms; char word[16]; int used;
        if(sscanf(script," %u:%15s%n",&ms,word,&used)<2)return;
        if(now<key_at+ms)return;
        key_at+=ms; script+=used; fprintf(stderr,"key %s at %u\n",word,now);
        if(!strcmp(word,"shot"))shot(); else if(!strcmp(word,"count"))count(); else if(!strcmp(word,"gone"))state=SOUND_GONE; else if(!strcmp(word,"back"))state=SOUND_READY; else{
            pending=!strcmp(word,"sp")?' ':!strcmp(word,"enter")?'\r':!strcmp(word,"esc")?27:word[0];
            nbytes=atbyte=0;
        }
    }
}
static unsigned step=8; /* songs look at the clock less often */
static int c_key_ready(int ms){ for(int i=0;;i++){next_key(); if(pending)return 1; if(i>=ms)return 0; clock_to(now+1);} }
static int c_read_key(void){ if(!c_key_ready(600000))return KEY_EOF; int k=pending; pending=0; return k=='\r'?KEY_ENTER:k; }
static int c_read_byte(int ms){ if(!c_key_ready(ms<0?600000:ms))return -1; int k=pending; pending=0; return k; }
static unsigned c_millis(void){static unsigned k; if(cpu_owed)clock_to(now+__atomic_exchange_n(&cpu_owed,0,__ATOMIC_RELAXED)); if(!(++k%step))clock_to(now+1); return now;} /* time passes for a loop that only looks at it */
static void c_sleep(unsigned ms){usleep(rtt?ms*1000:100); clock_to(now+ms);} /* slow network: core 1 gets real time */
static int c_wifi(void){return PLAT_WIFI_UP;}
static void c_screen(int on){(void)on;}
static void c_blit(int x,int y,int w,int h,const uint8_t *px){
    if(x<0||y<0||x+w>320||y+h>240){fprintf(stderr,"blit outside: %d %d %d %d\n",x,y,w,h); exit(1);}
    for(int r=0;r<h;r++)memcpy(fb[y+r][x],px+2*w*r,2*(size_t)w);
}

static int wx,wy,ww,wh; static size_t wat;
static void c_window(int x,int y,int w,int h){ if(x<0||y<0||w<1||h<1||x+w>320||y+h>240){fprintf(stderr,"window outside: %d %d %d %d\n",x,y,w,h); exit(1);} wx=x; wy=y; ww=w; wh=h; wat=0; }
static void c_pixels(const uint8_t *px,size_t n){
    if(!px){ if(wat!=(size_t)ww*wh*2){fprintf(stderr,"window not filled: %zu of %d\n",wat,ww*wh*2); exit(1);} frames++; if(rtt)clock_to(now+30); return; }
    if(wat+n>(size_t)ww*wh*2){fprintf(stderr,"too many pixels\n"); exit(1);}
    for(size_t i=0;i<n;i++,wat++)fb[wy+wat/2/ww][wx+wat/2%ww][wat&1]=px[i];
}
static pthread_t core1; static int core1_on; static void (*core1_fn)(void);
void host_doze(void){pthread_testcancel(); usleep(20);}
int ithread_usleep(unsigned u){(void)u; return 0;} /* only the decoder's Mac build asks for it */
static void *core1_run(void *a){(void)a; core1_fn(); return NULL;}
static void c_core1_stop(void){ if(core1_on){pthread_cancel(core1); pthread_join(core1,NULL); core1_on=0;} }
static int c_core1_start(void (*fn)(void),uint32_t *stack,size_t n){(void)stack;(void)n; c_core1_stop(); core1_fn=fn; core1_on=!pthread_create(&core1,NULL,core1_run,NULL); return core1_on;}
static void *c_lend(size_t *n){static _Alignas(16) unsigned char mem[128*1024]; *n=sizeof mem; return mem;} /* more than the Pico lends: pointers are twice as wide here */
static void c_speed(int fast){fprintf(stderr,"speed %d\n",fast);}
static void c_write(const char *s,size_t n){ if(n>8&&!memcmp(s,"\r\nstats:",8))fprintf(stderr,"%.*s",(int)n-2,s+2); if(n>7&&!memcmp(s,"\033]7777;",7)&&memcmp(s+7,"t;",2))fprintf(stderr,"mac %.*s\n",(int)n-8,s+7); }
static unsigned char *song,*jpg,*sounds,*he; static size_t song_len,jpg_len,sounds_len,he_len; /* sounds: a video's sound, MEDIA.m4a beside it */
static char req[8192]; static size_t req_len; static char reply[1<<16]; static const unsigned char *body; static size_t reply_len,body_len; static int open_,answered,closes;
#define STREAM (1u<<25)
static unsigned char *stream;
static int c_open(const char *host,int port,int secure,const struct root *roots,int n){
    (void)port; if(!secure||!roots||n<1){fprintf(stderr,"unchecked connection\n"); exit(1);}
    fprintf(stderr,"connect %s\n",host); open_=1; req_len=0; answered=closes=0;
    if(rtt){clock_to(now+3*rtt);} put=sent=taken=0; memset(arrived,0,MS_MAX*sizeof *arrived); memset(asked_by,0,MS_MAX*sizeof *asked_by); memset(read_by,0,MS_MAX*sizeof *read_by);
    return PLAT_OK;
}
static int row(char *o,int max,const char *title,const char *id){
    return snprintf(o,(size_t)max,"{\"compactVideoRenderer\":{\"videoId\":\"%s\",\"title\":{\"runs\":[{\"text\":\"%s\"}]},\"lengthText\":{\"runs\":[{\"text\":\"0:20\"}]},\"shortBylineText\":{\"runs\":[{\"text\":\"Chan\"}]}}}",id,title);
}
static int song_row(char *o,int max,const char *title,const char *id){
    return snprintf(o,(size_t)max,"{\"musicResponsiveListItemRenderer\":{\"flexColumns\":[{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":[{\"text\":\"%s\"}]}}},"
        "{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":[{\"text\":\"Band\"},{\"text\":\" \\u2022 \"},{\"text\":\"Disc\"},{\"text\":\" \\u2022 \"},{\"text\":\"0:08\"}]}}}],"
        "\"playlistItemData\":{\"videoId\":\"%s\"}}}",title,id);
}
static void answer(void){
    char line[200]; snprintf(line,sizeof line,"%.*s",(int)strcspn(req,"\r"),req); fprintf(stderr,"%s\n",line);
    answered=1; body=NULL; body_len=reply_len=0; req_len=0; closes|=strstr(req,"Connection: close")!=NULL;
    if(strstr(line,"/search")){
        char j[4096]; int songs=strstr(req,"Host: music.youtube.com")!=NULL;
        int (*r)(char *,int,const char *,const char *)=songs?song_row:row;
        int n=snprintf(j,sizeof j,"{\"a\":[");
        n+=r(j+n,(int)sizeof j-n,songs?"First Song":"First Video","AAAAAAAAAAA"); j[n++]=',';
        n+=r(j+n,(int)sizeof j-n,songs?"Second Song":"Second Video","BBBBBBBBBBB"); j[n++]=',';
        n+=r(j+n,(int)sizeof j-n,songs?"Third Song":"Third Video","CCCCCCCCCCC"); snprintf(j+n,sizeof j-n,"]}");
        reply_len=(size_t)snprintf(reply,sizeof reply,"HTTP/1.1 200 OK\r\n\r\n%s",j);
    }else if(strstr(line,"/resource/")){
        char j[4096]; int n=0;
        for(int i=0;i<8;i++)n+=snprintf(j+n,sizeof j-n,"\"236x\":{\"width\":236,\"height\":354,\"url\":\"https://i.pinimg.com/236x/ab/cd/ef/%032d.jpg\"},",i);
        reply_len=(size_t)snprintf(reply,sizeof reply,"HTTP/1.1 200 OK\r\n\r\n{%s}",j);
    }else if(strstr(line,"x/ab/cd/ef/")){
        reply_len=(size_t)snprintf(reply,sizeof reply,"HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n",jpg_len); body=jpg; body_len=jpg_len;
    }else if(strstr(line,"/player")){
        reply_len=(size_t)snprintf(reply,sizeof reply,"HTTP/1.1 200 OK\r\n\r\n{\"streamingData\":{\"adaptiveFormats\":[{\"itag\":160,\"url\":\"https://media.test/a.mp4\"},%s{\"itag\":140,\"url\":\"https://media.test/a.m4a\"}]}}",
            he?"{\"itag\":139,\"url\":\"https://media.test/h.m4a\"},":"");
    }else if(!strncmp(line,"GET /vi/",8)){
        reply_len=(size_t)snprintf(reply,sizeof reply,"HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n",jpg_len); body=jpg; body_len=jpg_len;
    }else if((!strncmp(line,"GET /a.mp4",10)||!strncmp(line,"GET /a.m4a",10)||!strncmp(line,"GET /h.m4a",10))){
        const char *r=strstr(req,"Range: bytes="); size_t from=r?strtoul(r+13,NULL,10):0,to=0;
        const unsigned char *file=he&&!strncmp(line,"GET /h.m4a",10)?he:sounds&&!strncmp(line,"GET /a.m4a",10)?sounds:song; size_t all=file==song?song_len:file==he?he_len:sounds_len;
        if(r){const char *d=strchr(r+13,'-'); if(d&&d[1]>='0'&&d[1]<='9')to=strtoul(d+1,NULL,10); else to=all?all-1:0;}
        if(from>all)from=all;
        if(to<from||to>=all)to=all?all-1:0;
        fprintf(stderr,"from byte %zu %s\n",from,file==song?"picture":"sound");
        reply_len=(size_t)snprintf(reply,sizeof reply,"HTTP/1.1 206 Partial\r\nContent-Length: %zu\r\nContent-Range: bytes %zu-%zu/%zu\r\n\r\n",to+1-from,from,to,all); body=file+from; body_len=to+1-from;
    }else reply_len=(size_t)snprintf(reply,sizeof reply,"HTTP/1.1 404 No\r\nContent-Length: 0\r\n\r\n");
}
static int c_send(const void *p,size_t n){
    if(!open_)return PLAT_EIO;
    if(req_len+n>=sizeof req)return PLAT_EIO;
    memcpy(req+req_len,p,n); req_len+=n; req[req_len]=0;
    char *e=strstr(req,"\r\n\r\n"),*cl=strstr(req,"Content-Length: ");
    if(e&&(!cl||cl>e||req_len-(size_t)(e+4-req)>=strtoul(cl+16,NULL,10))){
        answer();
        for(size_t i=0;i<reply_len+body_len;i++)stream[put++%STREAM]=i<reply_len?(unsigned char)reply[i]:body[i-reply_len];
        if(rtt&&now<MS_MAX&&asked_by[now+1]<put)asked_by[now+1]=put;
    }
    return PLAT_OK;
}
static long c_recv(void *p,size_t n,int ms){
    if(!open_)return -1;
    unsigned long long have=rtt?arrived[now]:put;
    if(taken>=have){
        if(answered&&closes&&taken>=put)return -1;
        clock_to(now+(unsigned)(ms>0?ms:0)); return 0;
    }
    if(n>1400)n=1400;
    if(n>have-taken)n=(size_t)(have-taken);
    for(size_t i=0;i<n;i++)((unsigned char *)p)[i]=stream[taken++%STREAM];
    if(rtt)net_to(now); else clock_to(now+1);
    return (long)n;
}
static void c_close(void){open_=0;}
static long c_load(const char *path,char *p,size_t n){(void)path;(void)p;(void)n; return PLAT_EIO;}
static int c_save(const char *path,const void *p,size_t n){fprintf(stderr,"saved %s %.*s\n",path,(int)n,(const char *)p); return PLAT_OK;}

static unsigned char *slurp(const char *path,size_t *n){
    FILE *f=fopen(path,"rb"); if(!f){perror(path); exit(2);}
    unsigned char *d=malloc(1<<22); *n=fread(d,1,1<<22,f); fclose(f); return d;
}
extern const struct guest app_head;
int main(int argc,char **argv){
    if(argc<6)return 2;
    song=slurp(argv[1],&song_len);
    {char beside[600]; snprintf(beside,sizeof beside,"%s.m4a",argv[1]); FILE *f=fopen(beside,"rb"); if(f){fclose(f); sounds=slurp(beside,&sounds_len);}
     snprintf(beside,sizeof beside,"%s.he.m4a",argv[1]); if((f=fopen(beside,"rb"))){fclose(f); he=slurp(beside,&he_len);}} jpg=slurp(argv[2],&jpg_len); outdir=argv[3]; script=argv[5];
    if(strstr(argv[1],".m4a"))step=4;
    if(!strncmp(script,"none ",5)){no_phones=1; script+=5;}
    stream=malloc(STREAM); arrived=calloc(MS_MAX,sizeof *arrived); read_by=calloc(MS_MAX,sizeof *read_by); asked_by=calloc(MS_MAX,sizeof *asked_by);
    if(getenv("NET_RTT")){rtt=(unsigned)atoi(getenv("NET_RTT")); kbs=getenv("NET_KBS")?(unsigned)atoi(getenv("NET_KBS")):100;}
    struct core core={.calls=CORE_CALLS,.write=c_write,.read_key=c_read_key,.key_ready=c_key_ready,.millis=c_millis,.sleep=c_sleep,.wifi_state=c_wifi,
        .screen=c_screen,.blit=c_blit,.link_open=c_open,.link_send=c_send,.link_recv=c_recv,.link_close=c_close,
        .lend=c_lend,.core1_start=c_core1_start,.core1_stop=c_core1_stop,.read_byte=c_read_byte,.speed=c_speed,.window=c_window,.pixels=c_pixels,.load=c_load,.save=c_save,
        .sound_start=s_start,.sound_state=s_state,.sound_name=s_name,.sound_play=s_play,.sound_drop=s_drop,.sound_played=s_played,
        .sound_poll=s_poll,.sound_volume=s_volume,.sound_room=s_room,.sound_write=s_write,.sound_aac=s_aac};
    int r=app_head.run(&core,argv[4]);
    c_core1_stop(); count(); if(rtt)fprintf(stderr,"unread at most %llu\n",unread); fprintf(stderr,"end %d at %u\n",r,now); shot(); return 0;
}
