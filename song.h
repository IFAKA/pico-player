/* A song from the network to the headphones (sound.h). Core 1 gives it demux.h's records (song_put, song_keep),
 * core 0 asks how it goes (song_state). The Mac builds it too (song_test.c). Needs demux.h first; the includer gives
 * int song_wait(void): the speaker is full, wait a moment; 0 = stop, a jump is coming. */
#include "aac.h"
#include "sound.h"

enum { SONG_PLAYING, SONG_PAUSED, SONG_CONNECTING, SONG_GONE, SONG_LOADING, SONG_BUFFERING, SONG_ENDED, SONG_BROKEN };
#define SONG_BAD_MAX 40 /* frames in a row the decoder refuses (about 1 s): not a song */
struct song {
    struct aac aac;
    short pcm[2048];
    unsigned char rec[2048]; /* one record; YouTube's frames are under 1.6 KB */
    unsigned have; int open,bad;
    volatile int broken;
    volatile uint32_t written; /* samples given to the speaker since the last jump */
    uint32_t base_ms;          /* where in the song that jump went */
    int most,hold;             /* the speaker's room when empty; not enough waits in it yet */
    uint32_t heard,moved;      /* sound_played() as last seen, and when it last moved (ms) */
};
static struct song *song;
static int song_wait(void);

/* one AAC frame to 1024 samples left and right; a bad one is silence. 0 = too many of those */
static int sound_frame(struct aac *a,const unsigned char *in,unsigned n,short *pcm,int *bad){
    int r=aac_frame(a,in,(int)n,pcm);
    if(r<0){ memset(pcm,0,4096); return ++*bad<=SONG_BAD_MAX; }
    *bad=0; if(r==1)for(int i=1023;i>=0;i--)pcm[2*i]=pcm[2*i+1]=pcm[i];
    return 1;
}
static void song_jump(uint32_t ms,uint32_t now){ /* a start or a seek: core 1 is not inside song_keep, the speaker was dropped */
    song->have=0; song->written=0; song->base_ms=ms; song->heard=0; song->moved=now;
}
static void song_begin(void *mem,uint32_t now){
    song=mem; song->open=song->bad=song->broken=0; song->most=sound_room(); song->hold=1; song_jump(0,now); /* the speaker is empty */
}
static int song_put(const void *p,unsigned n){
    if(song->broken)return 0;
    if(n>sizeof song->rec-song->have){song->broken=1; return 0;}
    memcpy(song->rec+song->have,p,n); song->have+=n; return 1;
}
static void song_keep(void){ /* a record is complete: first the config, then one frame each */
    unsigned n=song->have; song->have=0;
    if(n<2||song->broken)return;
    if(!song->open){ /* only 44.1 kHz: what the headphones get */
        if(aac_open(&song->aac,song->rec+2,(int)n-2)||song->aac.rate_index!=4)song->broken=1; else song->open=1;
        return;
    }
    if(!sound_frame(&song->aac,song->rec+2,n-2,song->pcm,&song->bad))song->broken=1;
    while(sound_room()<1024) if(!song_wait())return;
    sound_write(song->pcm,1024); song->written+=1024;
}
static uint32_t song_ms(void){ return song->base_ms+(uint32_t)(sound_played()*10ull/441); }
/* 0 = hold the speaker: a start (or a new start, when nothing waits any more) with no reserve stutters. For core 0 */
static int song_flows(int all_in){
    int room=sound_room();
    if(all_in||room<song->most*3/10)song->hold=0; else if(room==song->most)song->hold=1;
    return !song->hold;
}
/* all_in: core 1 has read the whole file. now: a clock in ms */
static int song_state(int all_in,int paused,uint32_t now){
    uint32_t p=sound_played(); if(p!=song->heard){song->heard=p; song->moved=now;}
    if(song->broken||(all_in&&!song->written&&!song->base_ms))return SONG_BROKEN;
    int s=sound_state();
    if(s==SOUND_LOOKING||s!=SOUND_READY){song->moved=now; return s==SOUND_LOOKING?SONG_CONNECTING:SONG_GONE;}
    if(paused){song->moved=now; return SONG_PAUSED;}
    if(all_in&&(p>=song->written||now-song->moved>1000))return SONG_ENDED;
    if(now-song->moved>700)return song->written?SONG_BUFFERING:SONG_LOADING;
    return p?SONG_PLAYING:SONG_LOADING;
}
static unsigned seg_at(int ms){ /* the piece of the file (demux.h's index) that holds this moment */
    unsigned i=0; while(i+1<segs&&(int)segms[i+1]<=ms)i++;
    return i;
}
