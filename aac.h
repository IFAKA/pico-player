/* AAC-LC (ISO 14496-3) decoder for songs: one or two channels, one raw_data_block in, 1024 samples per channel out.
 * No heap, float only, no library calls while decoding; what can be calculated is calculated at aac_open.
 * The includer gives nothing: int aac_open(a, AudioSpecificConfig, bytes), int aac_frame(a, block, bytes, out).
 * Every index and length from the stream is checked: it comes from the network. */
#include <string.h>

enum { AAC_BAD=-1, AAC_UNSUPPORTED=-2 };
/* how often each tool was met, for the tests only */
#ifdef AAC_COUNT
static unsigned long aac_hit_book[16],aac_hit_seq[4],aac_hit_shape[2];
static unsigned long aac_hit_pulse,aac_hit_tns,aac_hit_ms,aac_hit_grouped,aac_hit_esc,aac_hit_pns_pair;
#define HIT(x) ((x)++)
#else
#define HIT(x) ((void)0)
#endif

enum { LONG_ONLY, LONG_START, EIGHT_SHORT, LONG_STOP };
struct aac_tns { unsigned char win,length,order,down; signed char coef[12]; };
struct aac_ch {
    unsigned char seq,shape,max_sfb,groups,glen[8],pulses,ntns,res4[8];
    unsigned short pulse_at[4]; unsigned char pulse_amp[4];
    unsigned char cb[128];   /* code book of band sfb of group g at g*16+sfb (long: sfb) */
    short sf[128];           /* its scale factor, noise level or intensity position */
    struct aac_tns tns[8];
};
struct aac {
    int channels,rate_index;
    unsigned seed;
    struct aac_ch ch[2];
    float spec[2][1024],over[2][1024],work[1024];
    unsigned char prev_shape[2];
    float longwin[2][1024],shortwin[2][128];          /* rising halves: sine, Kaiser-Bessel */
    float pre[512*2],post[512*2],fft[256*2];          /* twiddles of the long transform */
    float pre_s[64*2],post_s[64*2];                   /* and of the short one */
    float tns_sin[24];                                /* 3 bit values, then 4 bit values */
    float pow43[256];
    unsigned noise_seed[128];                         /* left channel's noise, for a correlated right one */
};

static const unsigned char hcount[12][19]={ /* book 0 = scale factors: how many codes of each length 1..19 */
    {1,0,1,3,2,4,3,5,4,6,6,6,5,8,4,7,3,7,46},
    {1,0,0,0,8,0,24,0,24,8,16,0,0,0,0,0,0,0,0},
    {0,0,1,1,7,24,15,19,14,0,0,0,0,0,0,0,0,0,0},
    {1,0,0,4,2,6,3,5,15,15,8,9,3,3,5,2,0,0,0},
    {0,0,0,10,6,0,9,21,8,14,11,2,0,0,0,0,0,0,0},
    {1,0,0,4,4,0,4,12,12,12,18,10,4,0,0,0,0,0,0},
    {0,0,0,9,0,16,13,8,23,8,4,0,0,0,0,0,0,0,0},
    {1,0,2,1,0,4,5,10,14,15,8,4,0,0,0,0,0,0,0},
    {0,0,1,5,7,10,14,15,8,4,0,0,0,0,0,0,0,0,0},
    {1,0,2,1,0,4,3,8,11,20,31,38,32,14,4,0,0,0,0},
    {0,0,0,3,8,14,17,25,31,41,22,8,0,0,0,0,0,0,0},
    {0,0,0,2,6,7,16,59,55,95,43,6,0,0,0,0,0,0,0}};
static const unsigned short hstart[11]={0,121,202,283,364,445,526,607,671,735,904};
static const unsigned char hsym[1073]={ /* books 0..10: the symbols in code order */
    60,59,61,58,62,57,63,56,64,55,65,66,54,67,53,68,52,69,51,70,50,49,71,72,48,73,47,74,46,76,
    75,77,78,45,43,44,79,42,41,80,40,81,39,82,38,83,37,35,85,33,36,34,84,32,87,89,30,31,86,29,
    26,27,28,24,88,25,22,23,90,21,19,3,1,2,0,98,99,100,101,102,117,97,91,92,93,94,95,96,104,111,
    112,113,114,115,116,110,105,106,107,108,109,118,6,8,9,10,5,103,120,119,4,7,15,16,18,20,17,11,12,14,
    13,40,67,13,39,49,41,37,43,31,58,22,38,46,34,42,76,36,4,28,64,48,16,44,70,32,52,50,10,68,
    12,66,14,30,73,19,61,51,47,35,33,55,65,45,25,15,7,29,59,57,21,1,27,53,69,77,23,79,5,9,
    75,63,11,3,17,71,60,20,24,56,80,8,72,6,0,74,62,26,18,2,54,78,40,67,13,41,37,39,31,43,
    49,34,22,46,42,48,38,12,58,64,4,36,70,68,32,16,50,28,14,30,10,76,52,44,66,47,65,19,33,61,
    75,71,25,29,79,15,1,11,55,73,59,21,7,17,5,3,27,69,63,45,53,23,9,51,57,35,77,60,20,56,
    0,24,26,80,6,62,18,8,72,54,2,74,78,0,27,1,9,3,36,4,12,10,30,13,28,39,40,31,37,54,
    2,5,63,48,7,16,45,14,66,6,21,15,18,11,57,49,22,42,43,46,33,34,19,67,41,64,32,8,17,75,
    51,29,55,25,72,52,38,58,44,76,24,23,35,73,69,78,26,79,70,50,53,20,60,47,61,68,65,80,77,71,
    59,56,74,62,40,13,37,39,31,27,36,0,4,30,28,12,1,10,3,9,67,43,49,41,66,64,48,58,16,14,
    42,22,32,46,38,34,63,57,45,55,11,21,5,15,19,29,7,33,54,2,18,6,52,76,70,44,50,68,51,75,
    69,25,17,73,23,61,35,79,47,59,65,53,71,77,24,72,8,60,20,56,80,26,78,74,62,40,31,49,41,39,
    48,32,30,50,22,42,58,38,21,59,29,51,23,57,33,47,13,67,37,43,12,52,68,28,14,66,46,34,24,60,
    20,56,11,65,25,55,69,61,15,19,36,4,77,76,3,44,75,27,53,35,5,45,64,10,16,26,2,78,54,62,
    70,6,18,74,63,1,7,71,17,79,73,9,72,8,80,0,40,49,39,41,31,50,32,48,30,57,59,23,21,22,
    33,58,47,51,38,29,42,56,24,20,60,14,68,66,34,12,52,46,28,67,13,37,43,69,11,25,61,65,55,19,
    15,70,64,10,16,45,27,77,5,3,53,75,35,36,6,2,62,18,4,78,74,26,76,54,44,9,17,63,73,71,
    79,7,1,80,8,0,72,0,8,1,9,17,10,16,2,25,11,18,24,3,19,26,12,33,13,41,27,20,4,32,
    34,21,42,5,49,40,14,35,29,28,43,22,50,15,30,6,48,36,57,37,58,44,51,23,59,52,45,38,31,56,
    7,53,46,60,39,47,61,62,54,55,63,9,17,8,10,1,18,0,16,2,25,11,26,19,27,33,12,34,20,24,
    3,35,28,42,41,21,13,43,29,36,44,4,37,32,22,50,49,14,30,51,45,40,52,5,38,57,58,23,53,59,
    15,46,31,54,60,48,39,6,61,62,55,47,56,7,63,0,13,1,14,27,15,26,2,40,28,16,39,3,29,41,
    17,53,30,18,54,42,4,52,66,31,19,43,67,79,55,5,32,65,20,44,21,105,56,68,80,92,6,106,34,45,
    33,57,118,22,93,78,69,81,107,7,119,47,58,46,8,131,82,35,70,104,91,94,132,120,108,23,95,83,71,60,
    59,48,144,73,117,109,133,36,9,145,121,84,157,61,110,24,122,134,72,96,37,25,158,146,49,74,85,111,147,10,
    97,159,130,135,62,86,38,123,124,63,143,87,50,75,112,99,161,51,148,98,160,149,136,64,100,76,11,162,88,156,
    137,77,101,125,12,150,113,126,138,102,163,89,115,151,103,90,114,139,116,127,128,129,141,165,140,152,164,153,166,167,
    142,154,155,168,14,15,27,28,13,1,16,41,40,29,42,26,2,30,54,17,53,0,55,43,39,3,56,31,67,18,
    66,68,44,69,57,80,32,81,52,79,4,19,45,70,82,58,83,93,46,33,71,106,94,65,92,5,105,20,107,95,
    59,34,84,96,21,47,108,60,72,109,73,97,85,119,78,86,120,48,118,35,6,110,121,61,132,22,98,111,122,99,
    133,74,134,36,131,49,123,87,104,62,91,145,100,146,136,23,144,124,7,112,135,50,75,113,148,8,147,37,101,88,
    137,63,24,158,125,159,149,76,160,150,161,51,89,117,138,130,157,9,64,126,162,38,114,127,25,151,163,102,77,90,
    139,115,164,10,103,143,140,152,153,11,154,128,141,156,116,165,142,129,155,167,12,166,168};
static const unsigned short hsym11[289]={
    0,18,288,17,1,35,19,36,20,52,53,34,37,2,54,69,21,70,38,71,55,51,3,86,
    87,39,72,22,88,56,89,73,104,40,103,105,57,23,84,67,277,275,276,106,278,68,74,4,
    50,90,101,279,274,280,41,121,58,107,91,118,282,122,120,281,135,33,24,75,283,123,284,152,
    273,108,169,42,92,186,285,139,138,59,85,286,203,124,76,109,125,5,140,287,220,25,137,254,
    93,237,60,141,126,43,142,155,156,271,77,110,102,157,94,143,127,26,173,6,172,154,158,78,
    44,159,61,111,174,144,175,160,190,27,119,176,128,62,95,171,79,189,223,112,224,45,272,96,
    192,191,161,129,145,16,81,7,64,193,222,225,207,47,226,146,113,178,177,240,208,28,80,188,
    63,30,206,130,65,97,98,242,82,194,241,209,227,210,136,195,46,162,243,115,180,257,147,163,
    244,179,99,196,239,48,114,29,229,8,228,131,211,132,258,205,116,49,260,259,31,164,83,245,
    149,230,148,100,66,181,197,212,261,262,150,256,133,153,9,166,165,213,246,183,247,214,117,134,
    167,263,198,201,32,182,184,232,231,200,199,151,249,233,217,264,248,170,215,168,10,216,187,218,
    185,234,13,250,265,266,202,251,221,11,235,267,268,219,238,252,236,204,253,14,12,269,255,15,
    270};

static const unsigned short swb_48[50]={0,4,8,12,16,20,24,28,32,36,40,48,56,64,72,80,88,96,108,120,132,144,160,176,196,216,240,264,292,
    320,352,384,416,448,480,512,544,576,608,640,672,704,736,768,800,832,864,896,928,1024};
static const unsigned short swb_32[52]={0,4,8,12,16,20,24,28,32,36,40,48,56,64,72,80,88,96,108,120,132,144,160,176,196,216,240,264,292,
    320,352,384,416,448,480,512,544,576,608,640,672,704,736,768,800,832,864,896,928,960,992,1024};
static const unsigned short swb_24[48]={0,4,8,12,16,20,24,28,32,36,40,44,52,60,68,76,84,92,100,108,116,124,136,148,160,172,188,204,220,
    240,260,284,308,336,364,396,432,468,508,552,600,652,704,768,832,896,960,1024};
static const unsigned short swb_48s[15]={0,4,8,12,16,20,28,36,44,56,68,80,96,112,128};
static const unsigned short swb_24s[16]={0,4,8,12,16,20,24,28,36,44,52,64,76,92,108,128};
struct aac_bands { const unsigned short *lo,*sh; unsigned char nlo,nsh,tns_lo,tns_sh; };
static const struct aac_bands aac_bands[5]={ /* sample rate index 3..7: 48000 44100 32000 24000 22050 */
    {swb_48,swb_48s,49,14,40,14},{swb_48,swb_48s,49,14,42,14},{swb_32,swb_48s,51,14,51,14},
    {swb_24,swb_24s,47,15,46,14},{swb_24,swb_24s,47,15,46,14}};

/* ---- the bits ---- */
struct aac_bits { const unsigned char *p; unsigned len,pos; }; /* len in bytes, pos in bits; past the end reads zeros */
static unsigned peek(const struct aac_bits *b,unsigned n){ /* n = 1..25 */
    unsigned i=b->pos>>3,v=0;
    if(i+4<=b->len)v=(unsigned)b->p[i]<<24|(unsigned)b->p[i+1]<<16|(unsigned)b->p[i+2]<<8|b->p[i+3];
    else for(unsigned k=0;k<4;k++)v|=(i+k<b->len?(unsigned)b->p[i+k]:0u)<<(24-8*k);
    return v<<(b->pos&7)>>(32-n);
}
static unsigned get_bits(struct aac_bits *b,unsigned n){ if(!n)return 0; unsigned v=peek(b,n); b->pos+=n; return v; }
static int overrun(const struct aac_bits *b){return b->pos>b->len*8;}
static int huff(struct aac_bits *b,int book){ /* the next symbol of a code book: the codes are canonical */
    unsigned code=peek(b,19),first=0,index=0;
    for(unsigned n=1;n<=19;n++){
        unsigned count=hcount[book][n-1],c=code>>(19-n);
        if(c-first<count){ b->pos+=n; index+=c-first; return book==11?hsym11[index]:hsym[hstart[book]+index]; }
        index+=count; first=(first+count)<<1;
    }
    return -1; /* not reached: the books are complete */
}

/* ---- calculated tables ---- */
static void turn(float t,float *c,float *s){ /* cosine and sine of t whole turns, t >= 0 */
    int q=(int)(t*4+.5f);
    float r=(t-(float)q*.25f)*6.2831853f,r2=r*r;
    float sn=r*(1-r2/6*(1-r2/20*(1-r2/42*(1-r2/72))));
    float cs=1-r2/2*(1-r2/12*(1-r2/30*(1-r2/56*(1-r2/90))));
    switch(q&3){case 0:*c=cs;*s=sn;break; case 1:*c=-sn;*s=cs;break; case 2:*c=-cs;*s=-sn;break; default:*c=sn;*s=-cs;}
}
static float pow43(const struct aac *a,unsigned v){ /* v^(4/3) */
    if(v<256)return a->pow43[v];
    union{float f;unsigned u;}g={(float)v}; g.u=g.u/3+0x2a514067; /* about the cube root; Newton makes it exact */
    for(int i=0;i<3;i++)g.f=(2*g.f+(float)v/(g.f*g.f))*(1.f/3);
    return (float)v*g.f;
}
static float quarter_pow(int e){ /* 2^(e/4) */
    static const float frac[4]={1,1.1892071f,1.4142136f,1.6817928f};
    union{unsigned u;float f;}g={(unsigned)(127+(e>>2))<<23};
    return g.f*frac[e&3];
}
static void kbd_window(float *w,int half,float alpha){ /* Kaiser-Bessel derived, rising half */
    float sum=0;
    for(int pass=0;pass<2;pass++){
        float run=0;
        for(int p=0;p<=half;p++){
            float x=(float)(2*p-half)/(float)half,arg=3.14159265f*alpha*__builtin_sqrtf(1-x*x>0?1-x*x:0);
            float y=arg*arg*.25f,term=1,bessel=1;
            for(int k=1;k<40;k++){term*=y/(float)(k*k); bessel+=term;}
            run+=bessel;
            if(pass&&p<half)w[p]=__builtin_sqrtf(run/sum);
        }
        sum=run;
    }
}
static void transform_tables(float *pre,float *post,int m){
    for(int k=0;k<m/2;k++){
        float c,s;
        turn((float)(4*k+1)/(float)(8*m),&c,&s); pre[2*k]=c; pre[2*k+1]=-s;
        turn((float)k/(float)(2*m),&c,&s); post[2*k]=c/(float)m; post[2*k+1]=-s/(float)m;
    }
}

int aac_open(struct aac *a,const unsigned char *asc,int n){
    if(n<2||n>64)return AAC_BAD;
    struct aac_bits b={asc,(unsigned)n,0};
    unsigned type=get_bits(&b,5),rate=get_bits(&b,4),chans=get_bits(&b,4),short_frame=get_bits(&b,1);
    if(type!=2||rate<3||rate>7||chans<1||chans>2||short_frame)return AAC_UNSUPPORTED;
    if(get_bits(&b,1))get_bits(&b,14); /* core coder delay */
    get_bits(&b,1);
    if(overrun(&b))return AAC_BAD;
    memset(a,0,sizeof *a);
    a->channels=(int)chans; a->rate_index=(int)rate; a->seed=1;
    for(int i=0;i<1024;i++){ float c; turn((float)(2*i+1)/8192,&c,&a->longwin[0][i]); }
    for(int i=0;i<128;i++){ float c; turn((float)(2*i+1)/1024,&c,&a->shortwin[0][i]); }
    kbd_window(a->longwin[1],1024,4); kbd_window(a->shortwin[1],128,6);
    transform_tables(a->pre,a->post,1024); transform_tables(a->pre_s,a->post_s,128);
    for(int i=0;i<256;i++){ float c,s; turn((float)i/512,&c,&s); a->fft[2*i]=c; a->fft[2*i+1]=-s; }
    for(int i=0;i<24;i++){ /* TNS reflection coefficients: sin(value * pi / (steps -+ 1)) */
        int bits=i<8?3:4,v=i<8?i:i-8; if(v>=1<<(bits-1))v-=1<<bits;
        float steps=(float)((1<<bits)+(v>=0?-1:1)),c,s;
        turn((float)(v<0?-v:v)/(2*steps),&c,&s); a->tns_sin[i]=v<0?-s:s;
    }
    a->pow43[1]=1;
    for(unsigned v=2;v<256;v++){ union{float f;unsigned u;}g={(float)v}; g.u=g.u/3+0x2a514067;
        for(int i=0;i<4;i++)g.f=(2*g.f+(float)v/(g.f*g.f))*(1.f/3);
        a->pow43[v]=(float)v*g.f; }
    return 0;
}

/* ---- reading one channel ---- */
static int ics_info(struct aac_bits *b,const struct aac_bands *t,struct aac_ch *c){
    get_bits(b,1);
    c->seq=(unsigned char)get_bits(b,2); c->shape=(unsigned char)get_bits(b,1);
    c->groups=1; c->glen[0]=1;
    if(c->seq==EIGHT_SHORT){
        c->max_sfb=(unsigned char)get_bits(b,4);
        unsigned same=get_bits(b,7);
        for(int i=6;i>=0;i--){
            if(same>>i&1)c->glen[c->groups-1]++;
            else c->glen[c->groups++]=1;
        }
        if(c->groups<8){HIT(aac_hit_grouped);}
        if(c->max_sfb>t->nsh)return AAC_BAD;
    }else{
        c->max_sfb=(unsigned char)get_bits(b,6);
        if(get_bits(b,1))return AAC_UNSUPPORTED; /* prediction: not in LC */
        if(c->max_sfb>t->nlo)return AAC_BAD;
    }
    HIT(aac_hit_seq[c->seq]); HIT(aac_hit_shape[c->shape]);
    return 0;
}
static int sections(struct aac_bits *b,struct aac_ch *c){
    unsigned bits=c->seq==EIGHT_SHORT?3:5,esc=(1u<<bits)-1;
    for(int g=0;g<c->groups;g++){
        for(int k=0;k<c->max_sfb;){
            unsigned book=get_bits(b,4),len=0,more;
            if(book==12)return AAC_BAD;
            do{ more=get_bits(b,bits); len+=more; if(overrun(b)||len>64)return AAC_BAD; }while(more==esc);
            if(!len||(unsigned)k+len>c->max_sfb)return AAC_BAD;
            HIT(aac_hit_book[book]);
            while(len--)c->cb[g*16+k++]=(unsigned char)book;
        }
    }
    return 0;
}
static int clamp(int v,int lo,int hi){return v<lo?lo:v>hi?hi:v;}
static int scalefactors(struct aac_bits *b,struct aac_ch *c,int gain){
    int sf=gain,position=0,noise=gain-90,first_noise=1;
    for(int g=0;g<c->groups;g++)for(int k=0;k<c->max_sfb;k++){
        int i=g*16+k,book=c->cb[i];
        if(!book){c->sf[i]=0; continue;}
        if(book==13&&first_noise){first_noise=0; noise+=(int)get_bits(b,9)-256; c->sf[i]=(short)clamp(noise,-200,200); continue;}
        int d=huff(b,0)-60;
        if(book>=14){position=clamp(position+d,-200,200); c->sf[i]=(short)position;}
        else if(book==13){noise=clamp(noise+d,-1000,1000); c->sf[i]=(short)clamp(noise,-200,200);}
        else { sf+=d; if(sf<0||sf>255)return AAC_BAD; c->sf[i]=(short)sf; }
    }
    return overrun(b)?AAC_BAD:0;
}
static int pulse_data(struct aac_bits *b,const struct aac_bands *t,struct aac_ch *c){
    if(c->seq==EIGHT_SHORT)return AAC_BAD;
    c->pulses=(unsigned char)(get_bits(b,2)+1);
    unsigned start=get_bits(b,6);
    if(start>=t->nlo)return AAC_BAD;
    unsigned k=t->lo[start];
    for(int i=0;i<c->pulses;i++){
        k+=get_bits(b,5); if(k>1023)return AAC_BAD;
        c->pulse_at[i]=(unsigned short)k; c->pulse_amp[i]=(unsigned char)get_bits(b,4);
    }
    HIT(aac_hit_pulse);
    return 0;
}
static int tns_data(struct aac_bits *b,struct aac_ch *c){
    int is_short=c->seq==EIGHT_SHORT,windows=is_short?8:1;
    for(int w=0;w<windows;w++){
        unsigned n=get_bits(b,is_short?1:2);
        if(!n)continue;
        unsigned res=get_bits(b,1); c->res4[w]=(unsigned char)res;
        while(n--){
            if(c->ntns>=8)return AAC_BAD;
            struct aac_tns *f=&c->tns[c->ntns++];
            f->win=(unsigned char)w; f->length=(unsigned char)get_bits(b,is_short?4:6);
            f->order=(unsigned char)get_bits(b,is_short?3:5); f->down=0;
            if(f->order>12)return AAC_BAD;
            if(!f->order)continue;
            f->down=(unsigned char)get_bits(b,1);
            unsigned bits=3+res-get_bits(b,1);
            for(int i=0;i<f->order;i++){
                int v=(int)get_bits(b,bits); if(v>>(bits-1))v-=1<<bits;
                f->coef[i]=(signed char)v;
            }
            HIT(aac_hit_tns);
        }
    }
    return overrun(b)?AAC_BAD:0;
}
static int spectrum(struct aac_bits *b,const struct aac_bands *t,const struct aac_ch *c,float *spec){
    int is_short=c->seq==EIGHT_SHORT;
    const unsigned short *swb=is_short?t->sh:t->lo;
    memset(spec,0,1024*sizeof *spec);
    for(int g=0,win=0;g<c->groups;win+=c->glen[g],g++){
        for(int k=0;k<c->max_sfb;k++){
            int book=c->cb[g*16+k];
            if(!book||book>11)continue;
            for(int w=win;w<win+c->glen[g];w++){
                float *out=spec+w*128+swb[k],*end=spec+w*128+swb[k+1];
                while(out<end){
                    int s=huff(b,book),v[4],n=2;
                    if(s<0||overrun(b))return AAC_BAD;
                    if(book<3){v[0]=s/27-1; v[1]=s/9%3-1; v[2]=s/3%3-1; v[3]=s%3-1; n=4;}
                    else if(book<5){v[0]=s/27; v[1]=s/9%3; v[2]=s/3%3; v[3]=s%3; n=4;}
                    else if(book<7){v[0]=s/9-4; v[1]=s%9-4;}
                    else { int m=book<9?8:book<11?13:17; v[0]=s/m; v[1]=s%m; }
                    if(book==3||book==4||book>=7)for(int i=0;i<n;i++)if(v[i]&&get_bits(b,1))v[i]=-v[i];
                    if(book==11)for(int i=0;i<2;i++)if(v[i]==16||v[i]==-16){
                        unsigned ones=0;
                        while(get_bits(b,1))if(++ones>8)return AAC_BAD;
                        int e=(1<<(ones+4))+(int)get_bits(b,ones+4);
                        v[i]=v[i]<0?-e:e; HIT(aac_hit_esc);
                    }
                    for(int i=0;i<n;i++)*out++=(float)v[i];
                }
            }
        }
    }
    return overrun(b)?AAC_BAD:0;
}
static int channel(struct aac_bits *b,const struct aac_bands *t,struct aac_ch *c,float *spec,int common){
    int gain=(int)get_bits(b,8),r;
    if(!common&&(r=ics_info(b,t,c)))return r;
    c->pulses=0; c->ntns=0;
    if((r=sections(b,c))||(r=scalefactors(b,c,gain)))return r;
    if(get_bits(b,1)&&(r=pulse_data(b,t,c)))return r;
    if(get_bits(b,1)&&(r=tns_data(b,c)))return r;
    if(get_bits(b,1))return AAC_UNSUPPORTED; /* gain control: not in LC */
    return spectrum(b,t,c,spec);
}

/* ---- from the read values to the spectrum ---- */
/* runs body for every window w of band k of group g, with lo..hi the lines of the band */
#define FOR_BANDS(c,swb) for(int g=0,win=0;g<(c)->groups;win+=(c)->glen[g],g++) for(int k=0,i=g*16;k<(c)->max_sfb;k++,i++)
#define FOR_LINES(c,swb) for(int w=win;w<win+(c)->glen[g];w++) for(int j=w*128+(swb)[k];j<w*128+(swb)[k+1];j++)
static void dequantize(struct aac *a,const struct aac_bands *t,struct aac_ch *c,float *spec){
    const unsigned short *swb=c->seq==EIGHT_SHORT?t->sh:t->lo;
    for(int p=0;p<c->pulses;p++){
        float *x=&spec[c->pulse_at[p]],amp=(float)c->pulse_amp[p];
        *x+=*x>0?amp:-amp;
    }
    FOR_BANDS(c,swb){
        int book=c->cb[i];
        if(!book||book>11){ if(c->pulses){FOR_LINES(c,swb)spec[j]=0;} continue; }
        float gain=quarter_pow(c->sf[i]-100);
        FOR_LINES(c,swb){
            float x=spec[j];
            if(x!=0){ float y=pow43(a,(unsigned)(x<0?-x:x))*gain; spec[j]=x<0?-y:y; }
        }
    }
    if(c->pulses){ /* a pulse above the last coded band is nothing */
        int top=swb[c->max_sfb];
        if(c->seq!=EIGHT_SHORT)for(int j=top;j<1024;j++)spec[j]=0;
    }
}
/* bands coded as noise: random lines with the asked energy; a right channel with M/S set repeats the left's */
static void noise(struct aac *a,const struct aac_bands *t,int ch,const unsigned char *ms){
    struct aac_ch *c=&a->ch[ch];
    const unsigned short *swb=c->seq==EIGHT_SHORT?t->sh:t->lo;
    float *spec=a->spec[ch];
    FOR_BANDS(c,swb){
        if(c->cb[i]!=13)continue;
        unsigned seed=a->seed; int same=0;
        if(!ch)a->noise_seed[i]=seed;
        else if(ms&&ms[i]&&a->ch[0].cb[i]==13){seed=a->noise_seed[i]; same=1; HIT(aac_hit_pns_pair);}
        float level=quarter_pow(c->sf[i]);
        for(int w=win;w<win+c->glen[g];w++){
            int lo=w*128+swb[k],hi=w*128+swb[k+1]; float energy=0;
            for(int j=lo;j<hi;j++){seed=seed*1664525u+1013904223u; float r=(float)(int)seed; spec[j]=r; energy+=r*r;}
            float scale=level/__builtin_sqrtf(energy);
            for(int j=lo;j<hi;j++)spec[j]*=scale;
        }
        if(!same)a->seed=seed;
    }
}
/* the two channels of a pair with a common window: M/S back to left and right, then the intensity bands */
static void stereo(struct aac *a,const struct aac_bands *t,int mask,const unsigned char *ms){
    struct aac_ch *l=&a->ch[0],*r=&a->ch[1];
    const unsigned short *swb=r->seq==EIGHT_SHORT?t->sh:t->lo;
    FOR_BANDS(r,swb){
        int book=r->cb[i];
        if(book>=14){
            float scale=quarter_pow(-r->sf[i]);
            if(book==14)scale=-scale;
            if(mask&&ms[i])scale=-scale; /* as ffmpeg: also with the mask "all bands" */
            FOR_LINES(r,swb)a->spec[1][j]=a->spec[0][j]*scale;
        }else if(mask&&ms[i]&&book!=13&&l->cb[i]<13){
            HIT(aac_hit_ms);
            FOR_LINES(r,swb){float m=a->spec[0][j],s=a->spec[1][j]; a->spec[0][j]=m+s; a->spec[1][j]=m-s;}
        }
    }
}
/* temporal noise shaping: an all-pole filter along the frequency lines */
static void tns(struct aac *a,const struct aac_bands *t,const struct aac_ch *c,float *spec){
    int is_short=c->seq==EIGHT_SHORT,bands=is_short?t->nsh:t->nlo,limit=is_short?t->tns_sh:t->tns_lo;
    const unsigned short *swb=is_short?t->sh:t->lo;
    if(limit>c->max_sfb)limit=c->max_sfb;
    for(int n=0,win=-1,bottom=0;n<c->ntns;n++){
        const struct aac_tns *f=&c->tns[n];
        if(f->win!=win){win=f->win; bottom=bands;}
        int top=bottom; bottom=top>f->length?top-f->length:0;
        int order=is_short&&f->order>7?7:f->order;
        if(!order)continue;
        int lo=swb[bottom<limit?bottom:limit],hi=swb[top<limit?top:limit];
        if(hi<=lo)continue;
        float lpc[13],tmp[13];
        for(int m=1;m<=order;m++){ /* reflection coefficients to filter taps */
            int v=f->coef[m-1];
            float k=c->res4[win]?a->tns_sin[8+(v&15)]:a->tns_sin[v&7];
            for(int i=1;i<m;i++)tmp[i]=lpc[i]+k*lpc[m-i];
            for(int i=1;i<m;i++)lpc[i]=tmp[i];
            lpc[m]=k;
        }
        int step=f->down?-1:1;
        float *x=spec+win*128+(f->down?hi-1:lo);
        for(int m=0;m<hi-lo;m++,x+=step){
            float y=*x;
            for(int i=1;i<=order&&i<=m;i++)y-=lpc[i]*x[-i*step];
            *x=y;
        }
    }
}

/* ---- the filter bank ---- */
/* DCT-IV of m lines in x, in place, by a complex FFT of m/2 points; work holds m floats */
static void dct4(const struct aac *a,float *x,float *work,int m){
    const float *pre=m==1024?a->pre:a->pre_s,*post=m==1024?a->post:a->post_s;
    int half=m/2;
    for(int k=0,r=0;k<half;k++){
        float re=x[2*k],im=x[m-1-2*k],c=pre[2*k],s=pre[2*k+1];
        work[2*r]=re*c-im*s; work[2*r+1]=re*s+im*c;
        int bit=half>>1; while(r&bit){r^=bit; bit>>=1;} r|=bit; /* r counts with its bits reversed */
    }
    for(int len=2;len<=half;len*=2){
        int stride=512/len;
        for(int j=0;j<len/2;j++){
            float c=a->fft[2*j*stride],s=a->fft[2*j*stride+1];
            for(int p=j;p<half;p+=len){
                float *u=work+2*p,*v=u+len,re=v[0]*c-v[1]*s,im=v[0]*s+v[1]*c;
                v[0]=u[0]-re; v[1]=u[1]-im; u[0]+=re; u[1]+=im;
            }
        }
    }
    for(int n=0;n<half;n++){
        float re=work[2*n],im=work[2*n+1],c=post[2*n],s=post[2*n+1];
        x[2*n]=re*c-im*s; x[m-1-2*n]=-(re*s+im*c);
    }
}
/* sample n of the 2m the inverse MDCT gives, from the DCT-IV u */
static inline float unfold(const float *u,int m,int n){
    return n<m/2?u[n+m/2]:n<m+m/2?-u[m+m/2-1-n]:-u[n-m-m/2];
}
static void put_sample(short *out,float v){
    if(!(v>-32768.f))v=-32768.f;
    if(v>32767.f)v=32767.f;
    *out=(short)(int)(v+(v<0?-.5f:.5f));
}
static void synthesis(struct aac *a,int ch,short *out,int stride){
    const struct aac_ch *c=&a->ch[ch];
    float *spec=a->spec[ch],*over=a->over[ch];
    int prev=a->prev_shape[ch],cur=c->shape;
    a->prev_shape[ch]=c->shape;
    if(c->seq!=EIGHT_SHORT){
        dct4(a,spec,a->work,1024);
        for(int n=0;n<1024;n++){
            float w=c->seq!=LONG_STOP?a->longwin[prev][n]:n<448?0:n<576?a->shortwin[prev][n-448]:1;
            put_sample(out+n*stride,over[n]+unfold(spec,1024,n)*w);
        }
        for(int n=0;n<1024;n++){
            float w=c->seq!=LONG_START?a->longwin[cur][1023-n]:n<448?1:n<576?a->shortwin[cur][575-n]:0;
            over[n]=unfold(spec,1024,1024+n)*w;
        }
        return;
    }
    for(int i=0;i<8;i++)dct4(a,spec+128*i,a->work,128);
    for(int half=0;half<2;half++){ /* the eight windows reach from 448 to 1599: what is due now, then what is due next */
        for(int i=0;i<8;i++){
            const float *rise=a->shortwin[i?cur:prev],*fall=a->shortwin[cur];
            for(int n=0;n<256;n++){
                int at=448+128*i+n-1024*half;
                if(at>=0&&at<1024)over[at]+=unfold(spec+128*i,128,n)*(n<128?rise[n]:fall[255-n]);
            }
        }
        if(!half){ for(int n=0;n<1024;n++)put_sample(out+n*stride,over[n]); memset(over,0,sizeof a->over[0]); }
    }
}

/* ---- one raw_data_block ---- */
int aac_frame(struct aac *a,const unsigned char *in,int n,short *out){
    if(n<1||n>8192||a->channels<1)return AAC_BAD;
    struct aac_bits b={in,(unsigned)n,0};
    const struct aac_bands *t=&aac_bands[a->rate_index-3];
    unsigned char ms[128];
    int got=0,mask=0,common=0,r;
    for(;;){
        unsigned id=get_bits(&b,3);
        if(overrun(&b))return AAC_BAD;
        if(id==7)break;
        if(id==0||id==1){ /* single channel, channel pair */
            get_bits(&b,4);
            if(got+(int)id+1>a->channels)return AAC_BAD;
            common=id?(int)get_bits(&b,1):0; mask=0;
            if(common){
                if((r=ics_info(&b,t,&a->ch[0])))return r;
                mask=(int)get_bits(&b,2);
                if(mask==3)return AAC_BAD;
                memset(ms,mask==2,sizeof ms);
                if(mask==1)for(int g=0;g<a->ch[0].groups;g++)for(int k=0;k<a->ch[0].max_sfb;k++)ms[g*16+k]=(unsigned char)get_bits(&b,1);
                struct aac_ch *l=&a->ch[0],*rt=&a->ch[1];
                rt->seq=l->seq; rt->shape=l->shape; rt->max_sfb=l->max_sfb; rt->groups=l->groups; memcpy(rt->glen,l->glen,sizeof l->glen);
            }
            for(int i=0;i<=(int)id;i++,got++)
                if((r=channel(&b,t,&a->ch[got],a->spec[got],common)))return r;
        }else if(id==4){ /* data stream: skipped */
            get_bits(&b,4);
            unsigned align=get_bits(&b,1),count=get_bits(&b,8);
            if(count==255)count+=get_bits(&b,8);
            if(align)b.pos=(b.pos+7)&~7u;
            b.pos+=8*count;
        }else if(id==6){ /* fill: skipped */
            unsigned count=get_bits(&b,4);
            if(count==15)count+=get_bits(&b,8)-1;
            b.pos+=8*count;
        }else return AAC_UNSUPPORTED;
        if(overrun(&b))return AAC_BAD;
    }
    if(got!=a->channels)return AAC_BAD;
    for(int ch=0;ch<got;ch++){
        dequantize(a,t,&a->ch[ch],a->spec[ch]);
        noise(a,t,ch,common&&got==2?ms:0);
    }
    if(common)stereo(a,t,mask,ms);
    for(int ch=0;ch<got;ch++){
        tns(a,t,&a->ch[ch],a->spec[ch]);
        synthesis(a,ch,out+ch,got);
    }
    return got;
}
