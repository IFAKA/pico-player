/* MP4 (as YouTube sends it, pieces of moov/moof/mdat) -> plain H.264 with start codes, one pass, no seeking.
 * The includer gives: int get(void *,unsigned) (0 = stream ended) and int put(const void *,unsigned) (0 = full)
 * and void keep(void) (everything put so far is complete).
 * A song (mp4a instead of avcC, `is_song` is then set): each kept record is 2 bytes of length and that many bytes,
 * first the AudioSpecificConfig, then one AAC frame each (aac.h). */
static const unsigned char start4[4]={0,0,0,1};
static unsigned frame_us=33333,timescale,timed; /* how long each picture is shown */
static unsigned char paramsets[160]; static unsigned setlen; /* the parameter sets, to give the decoder again after a jump */
#define SEG_MAX 100 /* the index (sidx): where each piece of the video starts, in the file and in milliseconds */
static unsigned stride=1,segs,segoff[SEG_MAX],segms[SEG_MAX],totalms;
static unsigned be32(const unsigned char *p){return (unsigned)p[0]<<24|p[1]<<16|p[2]<<8|p[3];}
static int skip(unsigned n){unsigned char t[512]; while(n){unsigned k=n<sizeof t?n:sizeof t; if(!get(t,k))return 0; n-=k;} return 1;}
static int put_sets(const unsigned char *p,const unsigned char *end){ /* p: the avcC box body */
    p+=5;
    for(int pass=0;pass<2;pass++){
        if(p>=end)return 0;
        int n=*p++&(pass?255:31);
        while(n--){ if(p+2>end)return 0; unsigned len=p[0]<<8|p[1]; p+=2; if(p+len>end||!put(start4,4)||!put(p,len))return 0; if(setlen+2+len<=sizeof paramsets){paramsets[setlen]=len>>8; paramsets[setlen+1]=len; memcpy(paramsets+setlen+2,p,len); setlen+=2+len;} p+=len; }
    }
    keep(); return 1;
}
static const unsigned char *box(const unsigned char *m,unsigned size,const char *name){ /* the body of the first box of that name */
    for(unsigned i=4;i+28<size;i++) if(!memcmp(m+i,name,4))return m+i+4;
    return 0;
}
static void duration(unsigned units){ if(timescale&&units){unsigned long long us=units*1000000ull/timescale; if(us>=8000&&us<=200000)frame_us=us,timed=1;} }
static void timing(const unsigned char *m,unsigned size){ /* m: a moov or moof box body */
    const unsigned char *p;
    if((p=box(m,size,"mdhd")))timescale=be32(p+(p[0]?20:12));
    if((p=box(m,size,"trex")))duration(be32(p+12));
    if((p=box(m,size,"tfhd"))){unsigned f=be32(p)&0xFFFFFF; if(f&8)duration(be32(p+8+(f&1?8:0)+(f&2?4:0)));}
    if((p=box(m,size,"trun"))){unsigned f=be32(p)&0xFFFFFF; if(f&0x100)duration(be32(p+8+(f&1?4:0)+(f&4?4:0)));}
}
static void replay_sets(void){
    for(unsigned i=0;i+2<=setlen;){unsigned len=paramsets[i]<<8|paramsets[i+1]; i+=2; put(start4,4); put(paramsets+i,len); i+=len;}
    keep();
}
static int index_sidx(unsigned size){ /* the body of a sidx box; false = the stream is broken */
    unsigned char b[16]; unsigned n,v,scale; unsigned long long at=0;
    if(size<24||!get(b,12))return 0;
    v=b[0]; scale=be32(b+8);
    if(!get(b,v?16:8))return 0;
    unsigned first=be32(b+(v?12:4));
    if(!get(b,4))return 0;
    n=b[2]<<8|b[3]; size-=(v?32:24);
    if(!scale||size!=n*12u)return skip(size);
    unsigned long long base=(unsigned long long)fpos+n*12ull+first;
    for(unsigned i=0;i<n;i++){
        if(!get(b,12))return 0;
        if(!i)stride=(n+SEG_MAX-1)/SEG_MAX; /* a long video: keep every stride-th piece, so a jump is coarser */
        if(i%stride==0){segoff[i/stride]=(unsigned)base; segms[i/stride]=(unsigned)(at*1000/scale); segs=i/stride+1;}
        totalms=(unsigned)((at+be32(b+4))*1000/scale);
        base+=be32(b)&0x7FFFFFFF; at+=be32(b+4);
    }
    return 1;
}
/* ---- songs ---- */
static int is_song; static unsigned trex_size;
static const unsigned char *find_box(const unsigned char *m,unsigned size,const char *name,unsigned *len){ /* like box, with the box's length */
    for(unsigned i=4;i+4<=size;i++) if(!memcmp(m+i,name,4)){
        unsigned n=be32(m+i-4); if(n<8||n-8>size-i-4)return 0;
        *len=n-8; return m+i+4;
    }
    return 0;
}
static int record(const unsigned char *p,unsigned n){
    unsigned char l[2]={(unsigned char)(n>>8),(unsigned char)n};
    return put(l,2)&&put(p,n);
}
static const unsigned char *find_config(const unsigned char *p,unsigned n,unsigned *size){ /* p: the body of an esds box: descriptors, the config is number 5 */
    unsigned i=4;
    while(i<n){
        unsigned tag=p[i++],len=0,c=0x80;
        for(int k=0;k<4&&c&0x80&&i<n;k++){c=p[i++]; len=len<<7|(c&127);}
        if(tag==3){ if(i+3>n)return 0; unsigned f=p[i+2]; i+=3+(f&0x80?2:0)+(f&0x20?2:0); if(f&0x40&&i<n)i+=1+p[i]; }
        else if(tag==4)i+=13;
        else if(tag==5){ if(!len||len>64||len>n-i)return 0; *size=len; return p+i; }
        else i+=len;
    }
    return 0;
}
static int put_config(const unsigned char *p,unsigned n){ unsigned len; p=find_config(p,n,&len); if(!p||!record(p,len))return 0; keep(); return 1; }
struct aac_run {const unsigned char *size; unsigned step,fixed,count;}; /* the frames of a moof: where their sizes stand (0: all are `fixed`) */
static int find_run(const unsigned char *moof,unsigned msize,struct aac_run *run){ /* all sizes are inside the moof */
    unsigned len,hlen,def=trex_size;
    const unsigned char *h=find_box(moof,msize,"tfhd",&hlen),*r=find_box(moof,msize,"trun",&len);
    if(h&&hlen>=8){ unsigned f=be32(h)&0xFFFFFF,at=8+(f&1?8:0)+(f&2?4:0)+(f&8?4:0); if(f&0x10&&at+4<=hlen)def=be32(h+at); }
    if(!r||len<8)return 0;
    unsigned f=be32(r)&0xFFFFFF,count=be32(r+4),at=8+(f&1?4:0)+(f&4?4:0);
    unsigned step=(f&0x100?4:0)+(f&0x200?4:0)+(f&0x400?4:0)+(f&0x800?4:0),skipped=f&0x100?4:0;
    if(f&0x200&&(at>len||count>(len-at)/step))return 0;
    run->size=f&0x200?r+at+skipped:0; run->step=step; run->fixed=def; run->count=count; return 1;
}
/* the frames of one mdat, their sizes from the moof before it; false = the stream is broken or the reader stopped */
static int aac_mdat(const unsigned char *moof,unsigned msize,unsigned size,unsigned char t[512]){
    struct aac_run run; if(!find_run(moof,msize,&run))return 0;
    for(unsigned i=0;i<run.count;i++){
        unsigned n=run.size?be32(run.size+i*run.step):run.fixed;
        if(!n||n>8192||n>size)return 0;
        size-=n;
        unsigned char l[2]={(unsigned char)(n>>8),(unsigned char)n};
        if(!put(l,2))return 0;
        while(n){unsigned k=n<512?n:512; if(!get(t,k)||!put(t,k))return 0; n-=k;}
        keep();
    }
    return skip(size);
}
static void demux(void){
    unsigned char h[8],t[512];
    unsigned char *moof=0; unsigned moofsize=0;
    while(get(h,8)){
        unsigned size=be32(h); if(size<8)return; size-=8;
        if(!memcmp(h+4,"moov",4)){
            if(size>65536)return;
            unsigned char *m=malloc(size); if(!m||!get(m,size))return;
            for(unsigned i=4;i+4<size;i++) if(!memcmp(m+i,"avcC",4)){ if((m[i+8]&3)!=3||!put_sets(m+i+4,m+size))return; break; }
            unsigned len; const unsigned char *p=find_box(m,size,"esds",&len);
            if(p){ is_song=1; if(!put_config(p,len))return; p=find_box(m,size,"trex",&len); trex_size=p&&len>=20?be32(p+16):0; }
            timing(m,size); free(m);
        }else if(!memcmp(h+4,"moof",4)&&is_song){
            free(moof); moof=0; moofsize=size;
            if(size>8192||!(moof=malloc(size))||!get(moof,size))break;
        }else if(!memcmp(h+4,"mdat",4)&&is_song){
            if(!moof||!aac_mdat(moof,moofsize,size,t))break;
        }else if(!memcmp(h+4,"moof",4)&&!timed&&size<=8192){
            unsigned char *m=malloc(size); if(!m){if(!skip(size))return; continue;}
            if(!get(m,size))return;
            timing(m,size); free(m);
        }else if(!memcmp(h+4,"mdat",4)){
            while(size>=4){
                if(!get(t,4))return;
                unsigned n=be32(t); size-=4; if(n>size||!put(start4,4))return; size-=n;
                while(n){unsigned k=n<sizeof t?n:sizeof t; if(!get(t,k)||!put(t,k))return; n-=k;}
                keep();
            }
            if(!skip(size))return;
        }else if(!memcmp(h+4,"sidx",4)){
            if(!index_sidx(size))return;
        }else if(!skip(size))break;
    }
    free(moof);
}
