/* Mac check of song mode (song_test.py runs it):  ./song_test SCENARIO IN.m4a [NEXT.m4a] > out.s16
 * One thread plays both cores and the world: a pretend server hands the file out, a pretend speaker takes 10 ms of
 * sound for every 10 ms of a pretend clock, and writes what it took. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sound.h"

static uint32_t now,played,waiting_n; static int16_t fifo[4096*2]; static int playing=1,state=SOUND_READY;
#define FIFO 4096
static unsigned owed; static long out_n; /* samples written to stdout */
static void speaker_tick(void){ /* 10 ms */
    now+=10;
    if(!playing||state!=SOUND_READY)return;
    owed+=441; unsigned n=owed/128*128; if(n>waiting_n)n=waiting_n; owed%=128;
    fwrite(fifo,4,n,stdout); memmove(fifo,fifo+2*n,(waiting_n-n)*4); waiting_n-=n; played+=n; out_n+=n;
}
void sound_start(void *m,int size){(void)m;(void)size; state=SOUND_READY;}
int sound_state(void){return state;}
const char *sound_name(void){return "Test";}
void sound_play(int on){playing=on;}
void sound_drop(void){waiting_n=played=owed=0;}
uint32_t sound_played(void){return played;}
void sound_poll(void){}
void sound_volume(int p){(void)p;}
void sound_stop(void){}
int sound_room(void){return (int)(FIFO-waiting_n)/128*128;}
void sound_write(const int16_t *lr,int n){
    if(n>sound_room()){fprintf(stderr,"wrote more than fits\n"); exit(1);}
    memcpy(fifo+2*waiting_n,lr,(size_t)n*4); waiting_n+=(unsigned)n;
}

static const unsigned char *in; static size_t in_len,fpos; static int want,all_in;
static unsigned dry,first; /* moments with nothing to play while it plays; what waited at the start */
static const char *scenario; static unsigned stall_left; static int did,seen[8],seeking;
static int paused;
static void tick(void){ /* core 0, once every 10 ms */
    static int last=-1; extern int look(void),flows(void); int s=look();
    sound_play(flows()&&!paused);
    if(playing&&!paused&&!all_in&&!waiting_n)dry++; if(playing&&!first)first=waiting_n;
    if(s!=last){fprintf(stderr,"state %d at %u\n",s,now); last=s;}
    seen[s]++;
    speaker_tick();
    if(now>60000){fprintf(stderr,"hang\n"); exit(1);}
}
static int get(void *d,unsigned n){
    if(want)return 0;
    if(!strcmp(scenario,"stall")&&!did&&fpos>in_len/2){did=1; stall_left=300;}
    while(stall_left){stall_left--; tick();}
    if(n>in_len-fpos)return 0;
    memcpy(d,in+fpos,n); fpos+=n; return 1;
}
static int put(const void *s,unsigned n); static void keep(void);
#include "demux.h"
#include "song.h"
static int put(const void *s,unsigned n){return song_put(s,n);}
static void keep(void){
    static int k; k++;
    if(!strcmp(scenario,"damage")&&((k>=50&&k<80)||(k>=90&&k<120)))memset(song->rec+2,0xff,song->have-2);
    if(!strcmp(scenario,"long")&&k==50){static const char junk[sizeof song->rec]; if(song_put(junk,sizeof junk)){fprintf(stderr,"wrote past the record\n"); exit(1);}}
    song_keep();
}
int flows(void){return song_flows(all_in);}
int look(void){return song_state(all_in,paused,now);}
static int song_wait(void){
    tick();
    if(!strcmp(scenario,"pause")&&!did&&played>44100){
        did=1; paused=1; uint32_t at=played; for(int i=0;i<200;i++)tick();
        if(played!=at){fprintf(stderr,"played while paused\n"); exit(1);}
        paused=0;
    }
    if(!strcmp(scenario,"gone")&&!did&&played>44100){did=1; state=SOUND_GONE; for(int i=0;i<100;i++)tick(); state=SOUND_READY;}
    if(!strcmp(scenario,"seek")&&!did&&played>22050){did=seeking=1; want=1; return 0;}
    return !want;
}
static unsigned char *load(const char *path){
    FILE *f=fopen(path,"rb"); if(!f){perror(path); exit(2);}
    static unsigned char d[2][1<<23]; static int k; size_t n=fread(d[k],1,sizeof d[0],f); fclose(f);
    in=d[k]; in_len=n; fpos=0; return d[k++];
}
static void play_one(void){
    all_in=0;
    demux();
    while(seeking){ /* the jump, as play.c does it */
        seeking=0; unsigned i=seg_at(5000); song_put("half",4); /* core 1 had begun a record */
        sound_drop(); song_jump(segms[i],now); fprintf(stderr,"jumped to %u ms, sound from here: %ld\n",segms[i],out_n);
        fpos=segoff[i]; want=0; demux();
    }
    all_in=1;
    for(;;){int s=look(); if(s==SONG_ENDED||s==SONG_BROKEN)break; tick();}
    fprintf(stderr,"waited at the start: %u, dry %u\n",first,dry); fprintf(stderr,"end state %d position %u ms at %u\n",look(),song_ms(),now);
}
int main(int argc,char **argv){
    if(argc<3)return 2;
    scenario=argv[1];
    static struct song memory;
    for(int i=2;i<argc;i++){ /* one song after the other in one run: nothing is started again */
        load(argv[i]); is_song=0; segs=0; totalms=0; sound_drop(); song_begin(&memory,now); play_one();
    }
    return 0;
}
