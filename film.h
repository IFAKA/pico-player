/* The sound of a video on the headphones: core 0 takes track 1 of turns.h as it comes and never waits. film_step() does one
 * thing at a time. Making a frame of sound is the long part (9 ms at 150 MHz): film_work() does it on the core that is idle
 * first. What comes out runs from the moment given to film_seek(), to the frame (23 ms). Part of play.c; needs demux.h,
 * song.h, turns.h. */
#define FILM_SEGS 50
struct film { /* everything the sound needs: it stands where the decoder's arena was */
    struct aac aac;
    short pcm[2048];                            /* first the frame as it came, then its sound */
    unsigned segoff[FILM_SEGS],segat[FILM_SEGS]; /* the file's index: byte, and sample */
    unsigned char box[4096];                    /* a moov or moof box of the sound's file */
    unsigned char ring[8192] __attribute__((aligned(8))); /* turns.h: the sound's bytes not taken yet */
    unsigned char speaker[14336] __attribute__((aligned(8))); /* what waits for the headphones, about 0.3 s */
    char path[2048];                            /* the sound's address, after the server's name */
} __attribute__((aligned(8)));
enum { FILM_BOX, FILM_KEEP, FILM_INDEX, FILM_ENTRIES, FILM_SKIP, FILM_FRAMES };
/* Sent as it is, the decoder's 22 KB and more stand idle. So the block is laid out again: 16 KB for the picture's
 * download (it had 8, and pauses of a second ran it dry), 16 KB for the sound's, the rest for the headphones. What
 * box, pcm, the index and path held moves into the 8 KB the picture's download had. */
#define RAW_PICTURE 16384u
#define RAW_SOUND 16384u
#define RAW_BOX 4096u
#define RAW_PCM 1600u /* the biggest AAC-LC frame of two channels is 1536 */
static int film_raw(void){ return os->sound_aac(0,0)!=0; }
static unsigned char *raw_part(struct film *m,unsigned at){ return (unsigned char *)m+at; }
static char *raw_path(void){ return (char *)vring+RAW_BOX+2*FILM_SEGS*4+RAW_PCM; }
_Static_assert(RAW_BOX+2*FILM_SEGS*4+RAW_PCM+2048<=VIDEO_RING,"the moved parts fit the picture's old 8 KB");
_Static_assert(RAW_PICTURE+RAW_SOUND+16384<=SOUNDS,"the headphones keep 16 KB at least");
static void film_call(struct film *m){
    os->sound_aac(0,1); /* a video: AAC as it is */
    if(film_raw())sound_start(raw_part(m,RAW_PICTURE+RAW_SOUND),SOUNDS-RAW_PICTURE-RAW_SOUND);
    else sound_start(m->speaker,sizeof m->speaker);
}
static struct {
    struct film *m; unsigned have,left; /* of a moov or moof box; bytes left of the box we are in */
    unsigned char *box; unsigned *segoff,*segat; short *pcm; unsigned pcm_size; /* in m, or moved (film_begin) */
    int state,moov,open,bad; volatile int broken; int ended,started;
    unsigned segs,stride,entry,entries,base; unsigned scale; unsigned long long time; /* reading the index */
    unsigned at,target;                         /* samples: the next frame; where to begin */
    int up; short hist[2][5];                   /* 2: the file is 22.05 kHz, doubled here; the last samples of the frame before */
    const unsigned char *size; unsigned step,fixed,frame,frames; /* the frames of this moof */
    volatile int job; unsigned bytes;           /* a frame stands in pcm: 1 waiting to be made, 2 being made */
    uint32_t first; int most;                   /* the sample heard first since the last jump; the speaker's room when empty */
} fm;
static int film_job(void){ return __atomic_load_n(&fm.job,__ATOMIC_ACQUIRE); }
static void film_begin(struct film *m){
    memset(&fm,0,sizeof fm); fm.m=m; fm.most=sound_room(); fm.up=1;
    fm.box=m->box; fm.segoff=m->segoff; fm.segat=m->segat; fm.pcm=m->pcm; fm.pcm_size=sizeof m->pcm;
    if(film_raw()){ fm.box=vring; fm.segoff=(unsigned *)(vring+RAW_BOX); fm.segat=fm.segoff+FILM_SEGS;
        fm.pcm=(short *)(fm.segat+FILM_SEGS); fm.pcm_size=RAW_PCM; }
}
static uint32_t film_ms(void){ return (uint32_t)(((unsigned long long)fm.first+sound_played())*10/441); }
static int film_ready(void){ return fm.ended||(fm.started&&sound_room()<fm.most*4/10); } /* enough waits to start */
static int film_dry(void){ return !fm.ended&&sound_room()==fm.most; }
static int film_low(void){ return !fm.ended&&fm.most-sound_room()<fm.most/4; }
static void film_seek(uint32_t ms){ /* the speaker was dropped, core 1 is stopped */
    unsigned i=0; uint32_t to=(uint32_t)(ms*441ull/10);
    while(i+1<fm.segs&&fm.segat[i+1]<=to)i++;
    fm.state=FILM_BOX; fm.ended=fm.started=fm.job=0; fm.target=fm.first=to;
    fm.at=fm.segs?fm.segat[i]:0; turns_go(1,fm.segs?fm.segoff[i]:0);
    if(!os->sound_aac(0,0))memset(fm.m->aac.over,0,sizeof fm.m->aac.over); /* else the ring stands there */
    memset(fm.hist,0,sizeof fm.hist);
}
static unsigned film_size(unsigned i){ return fm.size?be32(fm.size+i*fm.step):fm.fixed; }
static int film_moov(void){
    unsigned len; const unsigned char *p=find_box(fm.box,fm.have,"esds",&len),*c=p?find_config(p,len,&len):0;
    if(!c)return 0;
    if(os->sound_aac(0,0)){ /* sent as it is: AAC-LC 44.1 stereo only. aac_open() would wipe the rings standing in it */
        if(len<2||c[0]!=0x12||(c[1]&0xF8)!=0x10)return 0;
        p=find_box(fm.box,fm.have,"trex",&len); trex_size=p&&len>=20?be32(p+16):0;
        fm.open=1; return 1;
    }
    if(aac_open(&fm.m->aac,c,(int)len))return 0;
    if(fm.m->aac.rate_index==7)fm.up=2; else if(fm.m->aac.rate_index!=4)return 0; /* the headphones get 44.1 kHz */
    p=find_box(fm.box,fm.have,"trex",&len); trex_size=p&&len>=20?be32(p+16):0;
    fm.open=1; return 1;
}
static int film_moof(void){ /* the frames' sizes; they stay in box until the next moof */
    struct aac_run r; if(!find_run(fm.box,fm.have,&r))return 0;
    fm.size=r.size; fm.step=r.step; fm.fixed=r.fixed; fm.frames=r.count; fm.frame=0; return 1;
}
static int film_mdat(void){ /* what comes before the target is not even fetched */
    if(!fm.open)return 0;
    unsigned skip=0;
    while(fm.frame<fm.frames&&fm.at+1024*(unsigned)fm.up<=fm.target){ unsigned n=film_size(fm.frame++); if(n>fm.left-skip)return 0; skip+=n; fm.at+=1024*(unsigned)fm.up; }
    if(skip<=turns_have(1))turns_take(1,0,skip); else turns_go(1,turns_at(1)+skip);
    fm.left-=skip; fm.state=FILM_FRAMES; return 1;
}
static int film_do(void){ /* 1 something was done, 0 not now, -1 this is not a video's sound */
    unsigned have=turns_have(1); unsigned char h[16];
    switch(fm.state){
    case FILM_BOX:
        if(have<8){ if(!have&&turns_over(1)&&!film_job())fm.ended=1; return 0; }
        turns_take(1,h,8); fm.left=be32(h); if(fm.left<8)return -1;
        fm.left-=8; fm.moov=!memcmp(h+4,"moov",4);
        if(fm.moov||!memcmp(h+4,"moof",4)){
            fm.have=0; fm.frames=fm.frame=0; if(!fm.left||fm.left>RAW_BOX)return -1;
            fm.state=FILM_KEEP;
        }else if(!memcmp(h+4,"mdat",4))return film_mdat()?1:-1;
        else fm.state=!memcmp(h+4,"sidx",4)&&fm.left>=36?FILM_INDEX:FILM_SKIP;
        return 1;
    case FILM_KEEP:
        if(!have)return 0;
        if(have>fm.left)have=fm.left;
        turns_take(1,fm.box+fm.have,have); fm.have+=have; if(fm.left-=have)return 1;
        fm.state=FILM_BOX; return (fm.moov?film_moov():film_moof())?1:-1;
    case FILM_INDEX:{
        if(have<32)return 0;
        turns_take(1,h,12); fm.left-=12; unsigned wide=h[0]; fm.scale=be32(h+8);
        turns_take(1,h,wide?16:8); fm.left-=wide?16:8; fm.base=be32(h+(wide?12:4));
        turns_take(1,h,4); fm.left-=4; fm.entries=h[2]<<8|h[3]; fm.entry=fm.segs=0; fm.time=0;
        if(!fm.scale||fm.left!=fm.entries*12){fm.state=FILM_SKIP; return 1;}
        fm.stride=(fm.entries+FILM_SEGS-1)/FILM_SEGS; fm.base+=turns_at(1)+fm.left; fm.state=FILM_ENTRIES; return 1;}
    case FILM_ENTRIES:
        if(fm.entry==fm.entries){fm.state=FILM_BOX; return 1;}
        if(have<12)return 0;
        turns_take(1,h,12); fm.left-=12;
        if(fm.entry%fm.stride==0){fm.segoff[fm.segs]=fm.base; fm.segat[fm.segs++]=(unsigned)(fm.time*44100/fm.scale);}
        fm.base+=be32(h)&0x7FFFFFFF; fm.time+=be32(h+4); fm.entry++; return 1;
    case FILM_SKIP:
        if(have>=fm.left)turns_take(1,0,fm.left); else if(fm.left<PIECE)return 0; else turns_go(1,turns_at(1)+fm.left);
        fm.state=FILM_BOX; return 1;
    }
    if(fm.frame==fm.frames){fm.state=FILM_SKIP; return 1;}
    unsigned n=film_size(fm.frame);
    if(!n||n>fm.pcm_size||n>fm.left)return -1;
    if(have<n||film_job()||sound_room()<1024*fm.up)return 0;
    turns_take(1,fm.pcm,n); fm.left-=n;
    if(!fm.started){fm.started=1; fm.first=fm.at;}
    fm.bytes=n; fm.at+=1024*(unsigned)fm.up; fm.frame++; __atomic_store_n(&fm.job,1,__ATOMIC_RELEASE); wake(); return 1;
}
/* a frame at 22.05 kHz to 44.1: each sample as it is, and one between it and the next (6 taps). The decoder's scratch,
 * idle between frames, takes half a frame's worth at a time. */
static void film_double(const short *in){
    short *out=(short *)fm.m->aac.work; _Static_assert(sizeof fm.m->aac.work>=1024*2*sizeof(short),"no room to double");
    for(int half=0;half<2;half++){
        for(int c=0;c<2;c++){
            int h0=fm.hist[c][0],h1=fm.hist[c][1],h2=fm.hist[c][2],h3=fm.hist[c][3],h4=fm.hist[c][4];
            const short *p=in+half*1024+c; short *o=out+c;
            for(int n=0;n<512;n++,p+=2,o+=4){
                int x=*p,v=(3*(h0+x)-25*(h1+h4)+150*(h2+h3)+128)>>8;
                o[0]=(short)h2; o[2]=(short)(v<-32768?-32768:v>32767?32767:v);
                h0=h1; h1=h2; h2=h3; h3=h4; h4=x;
            }
            fm.hist[c][0]=h0; fm.hist[c][1]=h1; fm.hist[c][2]=h2; fm.hist[c][3]=h3; fm.hist[c][4]=h4;
        }
        sound_write(out,1024);
    }
}
static int film_work(void){ /* either core: make the frame that waits, if there is one */
    int ready=1; if(film_job()!=1||!__atomic_compare_exchange_n(&fm.job,&ready,2,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return 0;
    unsigned from=os->millis(); st.aac_n++;
    if(os->sound_aac(0,0))os->sound_aac((unsigned char*)fm.pcm,(int)fm.bytes); /* MEASURING: nothing to unpack */
    else if(sound_frame(&fm.m->aac,(unsigned char*)fm.pcm,fm.bytes,fm.pcm,&fm.bad)){ if(fm.up==2)film_double(fm.pcm); else sound_write(fm.pcm,1024); }
    else __atomic_store_n(&fm.broken,1,__ATOMIC_RELAXED);
    st.aac_ms+=os->millis()-from;
    __atomic_store_n(&fm.job,0,__ATOMIC_RELEASE); return 1;
}
static int film_step(void){ /* core 0 */
    if(__atomic_load_n(&fm.broken,__ATOMIC_RELAXED)||fm.ended)return 0;
    if(film_work())return 1;
    int r=film_do(); if(r<0)fm.broken=1; return r>0;
}
