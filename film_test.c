/* Mac check of a video with its sound here (song_test.py runs it):  ./film_test SCENARIO PICTURE.bin SOUND.m4a [SEEK_MS] > out.s16
 * A pretend server answers the requests of turns.h, cut in pieces of any size; the picture is taken as a video would. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sound.h"
#include <pthread.h>
#include <sched.h>
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER; static volatile int helping; static unsigned helped;
static uint32_t now,played,waiting_n; static short fifo[4096*2]; static int playing; static unsigned owed; static long out_n;
#define FIFO 4096
static void speaker_tick(void){ now+=10; if(!playing)return; pthread_mutex_lock(&lock); owed+=441; unsigned n=owed/128*128; if(n>waiting_n)n=waiting_n; owed%=128;
    fwrite(fifo,4,n,stdout); memmove(fifo,fifo+2*n,(waiting_n-n)*4); waiting_n-=n; played+=n; out_n+=n; pthread_mutex_unlock(&lock); }
void sound_drop(void){waiting_n=played=owed=0;}
uint32_t sound_played(void){return played;}
int sound_state(void){return SOUND_READY;}
int sound_room(void){ pthread_mutex_lock(&lock); int r=(int)(FIFO-waiting_n)/128*128; pthread_mutex_unlock(&lock); return r; }
void sound_write(const int16_t *lr,int n){ if(n>sound_room()){fprintf(stderr,"wrote more than fits\n"); exit(1);} pthread_mutex_lock(&lock); memcpy(fifo+2*waiting_n,lr,(size_t)n*4); waiting_n+=(unsigned)n; pthread_mutex_unlock(&lock); }

static int get(void *p,unsigned n){(void)p;(void)n;return 0;} static int put(const void *p,unsigned n){(void)p;(void)n;return 0;} static void keep(void){}
static int song_wait(void){return 0;} static unsigned fpos;
#include "demux.h"
#include "song.h"
static char head[700];
#include "turns.h"
#include "film.h"
static unsigned char *file[2]; static unsigned flen[2],asks[2],most[2];
static unsigned char load(int i,const char *path){ FILE *f=fopen(path,"rb"); if(!f){perror(path); exit(2);} file[i]=malloc(1<<24); flen[i]=(unsigned)fread(file[i],1,1<<24,f); fclose(f); return 0; }
static unsigned char wire[40000]; static unsigned wn,wat; static const char *scenario;
static void server(void){ /* one request, one answer */
    char tail[200],h[400]; int t=turns_next(tail,sizeof tail,"h.example"); if(t<0)return;
    unsigned a,b; const char *r=strstr(tail,"bytes="); if(!r||sscanf(r,"bytes=%u-%u",&a,&b)!=2||a>b||a>=flen[t]){fprintf(stderr,"bad request %s\n",tail); exit(1);}
    if(b>=flen[t])b=flen[t]-1;
    asks[t]++; if(b-a+1>most[t])most[t]=b-a+1;
    if(!strcmp(scenario,"refuse")&&t==1){ wn=(unsigned)snprintf((char*)wire,sizeof wire,"HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n"); wat=0; return; }
    int n=snprintf(h,sizeof h,"HTTP/1.1 206 Partial Content\r\nContent-Type: x\r\nContent-Range: bytes %u-%u/%u\r\nContent-Length: %u\r\nConnection: keep-alive\r\n\r\n",a,b,flen[t],b-a+1);
    if(n+b-a+1>sizeof wire){fprintf(stderr,"too much asked\n"); exit(1);}
    memcpy(wire,h,(size_t)n); memcpy(wire+n,file[t]+a,b-a+1); wn=(unsigned)n+b-a+1; wat=0;
}
static void *helper(void *x){ (void)x; while(__atomic_load_n(&helping,__ATOMIC_RELAXED))if(film_work())helped++; return 0; } /* core 1 */
int main(int argc,char **argv){
    if(argc<4)return 2;
    scenario=argv[1]; load(0,argv[2]); load(1,argv[3]); int to=argc>4?atoi(argv[4]):-1; srand(1);
    static unsigned char ring[24576]; static struct film f;
    tk[0]=(struct track){.ring=ring,.size=12288}; tk[1]=(struct track){.ring=ring+12288,.size=12288};
    film_begin(&f); pthread_t core1; if(!strcmp(scenario,"two")){helping=1; pthread_create(&core1,0,helper,0);}
    unsigned vpos=0,dry=0,holds=0; int cut=0; uint64_t vowed=0;
    for(;;){
        if(now>90000){fprintf(stderr,"hang state %d have %u\n",fm.state,turns_have(1)); return 1;}
        if(wat==wn)server();
        else{ unsigned n=1+(unsigned)rand()%3000; if(n>wn-wat)n=wn-wat;
            if(!strcmp(scenario,"cut")&&++cut%40==0){ wn=wat=0; turns_again(); } /* the connection broke: the rest is asked again */
            else{ int r=turns_feed(wire+wat,n); wat+=n; if(r==1&&!strcmp(scenario,"refuse")){tk[1].off=1; turns_again(); wn=wat=0; fprintf(stderr,"sound off\n");} else if(r){fprintf(stderr,"feed %d\n",r); return 1;} } }
        while(film_step()){ if(helping)for(int i=0;i<20000&&film_job()==1;i++)sched_yield(); }
        if(helping)while(film_job()==2)sched_yield();
        if(__atomic_load_n(&fm.broken,__ATOMIC_RELAXED)){fprintf(stderr,"broken\n"); return 1;}
        if(!playing&&film_ready())playing=1;
        if(playing&&film_dry()){playing=0; holds++;}
        if(playing&&!waiting_n&&!fm.ended)dry++;
        vowed+=140; unsigned have=turns_have(0),n=vowed<have?(unsigned)vowed:have; if(n>1500)n=1500; /* 14 KB a second, in order */
        static unsigned char b[1500]; turns_take(0,b,n); vowed-=n; if(memcmp(b,file[0]+vpos,n)){fprintf(stderr,"picture bytes differ at %u\n",vpos); return 1;} vpos+=n;
        speaker_tick();
        if(to>=0&&played>22050){ fprintf(stderr,"jump after %ld\n",out_n); sound_drop(); playing=0; film_seek((uint32_t)to); vpos=turns_at(0)/2; turns_go(0,vpos); vowed=0; to=-1; }
        if(vpos==flen[0]&&((fm.ended&&!waiting_n)||tk[1].off))break;
    }
    if(helping){__atomic_store_n(&helping,0,__ATOMIC_RELAXED); pthread_join(core1,0); fprintf(stderr,"helped %u\n",helped);}
    fprintf(stderr,"first %u at %u ms holds %u dry %u asks %u %u most %u %u segs %u\n",fm.first,film_ms(),holds,dry,asks[0],asks[1],most[0],most[1],fm.segs);
    return 0;
}
