/* A JPEG reader for pictures bigger than the memory: progressive or baseline, any part of it, at 1/1 1/2 1/4 or 1/8.
 * The coefficients of a whole progressive picture do not fit (2.4 MB for 736x1104). pj_index reads the file once and
 * notes, for every scan, where each row of MCUs starts in it. Then pj_draw reads only the rows asked for, in bands that
 * fit: a zoom costs what is on the screen, not the whole picture. A later pass over the same frequencies needs to know
 * which coefficients were not zero: 8 bytes a block, of the whole picture for pj_index, of one band for pj_draw.
 * The compressed file stays in memory; all else is in the arena given. Plain C: the Mac tests it (pjpeg_test.c). */
#include <stdint.h>
#include <string.h>
#include <math.h>
#pragma GCC push_options
#pragma GCC optimize ("O3","no-ipa-cp-clone") /* the rest of its file is built small; one copy of each */
typedef struct {uint16_t fast[512]; int32_t maxcode[18]; int delta[17]; uint8_t sym[256],ok;} pj_huff;
typedef struct {int id,h,v,q,dc,ac,pred,bw,bh,off,sx;} pj_comp; /* bw,bh: blocks the picture needs; sx: blocks a row, with the padding */
typedef struct {uint32_t at,bits; int16_t pred[3]; uint16_t eobrun;} pj_mark; /* at: offset in the file, bits left over << 24 */
#define PJ_SCANS 24
typedef struct {int scans,rows; uint32_t next[PJ_SCANS]; pj_mark m[];} pj_idx; /* m[scan*rows+MCU row] */
typedef struct {
    pj_idx *idx; const uint8_t *base; int record,scan; unsigned idxcap;
    const uint8_t *p,*end; uint32_t bits; int nbits,marker;
    int w,h,nc,hmax,vmax,mcux,mcuy,progressive;
    pj_comp c[3]; uint16_t qt[4][64]; pj_huff hdc[4],hac[4];
    int k,den,eobrun; int8_t slot[64]; /* k x k coefficients kept of every block */
    int mx0,mx1,my0,my1; /* the MCUs of this pass */
    int16_t *coef[3]; uint64_t *nz;
    int zzpos[64]; float cs[64],f[64],t[64]; /* not on the stack: core 0 has 2 KB */
} pj_t;
static const uint8_t pj_zz[64]={0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63};

static void pj_fill(pj_t *j){
    while(j->nbits<=24){
        int c=0;
        if(!j->marker&&j->p<j->end){
            c=*j->p++;
            if(c==0xFF){
                int d=j->p<j->end?*j->p:0xD9;
                if(d==0)j->p++; else {j->marker=d; j->p--; c=0;}
            }
        }
        j->bits|=(uint32_t)c<<(24-j->nbits); j->nbits+=8;
    }
}
static int pj_bits(pj_t *j,int n){ /* n <= 16 */
    if(!n)return 0;
    if(j->nbits<n)pj_fill(j);
    int v=j->bits>>(32-n); j->bits<<=n; j->nbits-=n; return v;
}
static int pj_code(pj_t *j,const pj_huff *h){
    if(j->nbits<16)pj_fill(j);
    int f=h->fast[j->bits>>23];
    if(f){int l=f>>8; j->bits<<=l; j->nbits-=l; return f&255;}
    int32_t top=j->bits>>16; int l=10; while(l<=16&&top>=h->maxcode[l])l++;
    if(l>16)return 0;
    int i=(int)(j->bits>>(32-l))+h->delta[l]; j->bits<<=l; j->nbits-=l;
    return h->sym[i&255];
}
static int pj_extend(int v,int s){ return s&&v<1<<(s-1)?v-(1<<s)+1:v; }
static int pj_table(pj_huff *h,const uint8_t *count,const uint8_t *sym,int total){
    int code=0,n=0; memset(h->fast,0,sizeof h->fast); memcpy(h->sym,sym,total);
    for(int l=1;l<=16;l++){
        h->delta[l]=n-code;
        for(int i=0;i<count[l-1];i++,code++,n++){
            if(code>=1<<l)return 0;
            if(l<=9)for(int f=0;f<1<<(9-l);f++)h->fast[(code<<(9-l))+f]=(uint16_t)(l<<8|sym[n]);
        }
        h->maxcode[l]=code<<(16-l); code<<=1;
    }
    h->ok=1; return 1;
}
/* one block of one scan. b: its number, c: its coefficients or NULL if outside the pass */
static void pj_block(pj_t *j,pj_comp *m,int b,int16_t *c,int ss,int se,int ah,int al){
    if(!j->progressive){
        const pj_huff *hd=&j->hdc[m->dc],*ha=&j->hac[m->ac];
        int s=pj_code(j,hd)&15; m->pred+=pj_extend(pj_bits(j,s),s); if(c)c[0]=(int16_t)m->pred;
        for(int k=1;k<64;k++){
            int rs=pj_code(j,ha),r=rs>>4; s=rs&15;
            if(!s){if(r!=15)break; k+=15; continue;}
            k+=r; int v=pj_extend(pj_bits(j,s),s);
            if(c&&k<64&&j->slot[k]>=0)c[j->slot[k]]=(int16_t)v;
        }
        return;
    }
    if(!ss){
        if(!ah){ int s=pj_code(j,&j->hdc[m->dc])&15; m->pred+=pj_extend(pj_bits(j,s),s); if(c)c[0]=(int16_t)(m->pred*(1<<al)); }
        else if(pj_bits(j,1)&&c)c[0]|=(int16_t)(1<<al);
        return;
    }
    const pj_huff *ha=&j->hac[m->ac]; uint64_t nz=j->nz[m->off+b]; int k=ss,bit=1<<al;
    if(!ah){
        if(j->eobrun){j->eobrun--; return;}
        for(;k<=se;k++){
            int rs=pj_code(j,ha),r=rs>>4,s=rs&15;
            if(s){
                k+=r; int v=pj_extend(pj_bits(j,s),s); if(k>63)break;
                nz|=1ull<<k; if(c&&j->slot[k]>=0)c[j->slot[k]]=(int16_t)(v*bit);
            }else if(r==15)k+=15;
            else{j->eobrun=(1<<r)-1+pj_bits(j,r); break;}
        }
    }else{
        #define PJ_REFINE(k) do{ if(pj_bits(j,1)&&c&&j->slot[k]>=0){int16_t *x=c+j->slot[k]; if(!(*x&bit))*x+=(int16_t)(*x>0?bit:-bit);} }while(0)
        if(!j->eobrun){
            do{
                int rs=pj_code(j,ha),r=rs>>4,s=rs&15,v=0;
                if(!s){ if(r<15){j->eobrun=(1<<r)+pj_bits(j,r); break;} }
                else v=pj_bits(j,1)?bit:-bit;
                for(;k<=se;k++){
                    if(nz>>k&1)PJ_REFINE(k);
                    else{
                        if(!r){ if(v){nz|=1ull<<k; if(c&&j->slot[k]>=0)c[j->slot[k]]=(int16_t)v;} k++; break; }
                        r--;
                    }
                }
            }while(k<=se);
        }
        if(j->eobrun){
            for(;k<=se;k++)if(nz>>k&1)PJ_REFINE(k);
            j->eobrun--;
        }
        #undef PJ_REFINE
    }
    j->nz[m->off+b]=nz;
}
static int16_t *pj_at(pj_t *j,int i,int bx,int by){ /* where block (bx,by) of component i is kept, or NULL */
    pj_comp *m=&j->c[i]; int x=bx-j->mx0*m->h,y=by-j->my0*m->v,w=(j->mx1-j->mx0)*m->h;
    if(x<0||y<0||x>=w||by>=j->my1*m->v)return NULL;
    return j->coef[i]+(y*w+x)*j->k*j->k;
}
/* the scan at j->p, down to the last row of the pass: what is below is not needed now */
static void pj_note(const pj_t *j,pj_mark *s){
    s->at=(uint32_t)(j->p-j->base)|(uint32_t)j->nbits<<24; s->bits=j->bits; s->eobrun=(uint16_t)j->eobrun;
    for(int i=0;i<3;i++)s->pred[i]=(int16_t)j->c[i].pred;
}
static void pj_scan(pj_t *j,int n,const int *who,int ss,int se,int ah,int al){
    j->bits=0; j->nbits=0; j->marker=0; j->eobrun=0;
    for(int i=0;i<3;i++)j->c[i].pred=0;
    int inter=n>1,wide=inter?j->mcux:j->c[who[0]].bw,high=inter?j->mcuy:j->c[who[0]].bh;
    int stop=inter?j->my1:j->my1*j->c[who[0]].v; if(stop<high)high=stop;
    int per=inter?1:j->c[who[0]].v,first=j->my0*per,scan=j->scan++;
    pj_mark *mk=j->idx->m+scan*j->idx->rows;
    if(!j->record||j->my0){ /* go on from the note */
        if(first<high){
            const pj_mark *s=mk+j->my0; j->p=j->base+(s->at&0xFFFFFF); j->nbits=s->at>>24; j->bits=s->bits; j->eobrun=s->eobrun;
            for(int i=0;i<3;i++)j->c[i].pred=s->pred[i];
        }
    }
    for(int y=first;y<high;y++)for(int x=0;x<wide;x++){
        if(j->record&&!x&&!(y%per)){
            pj_note(j,mk+y/per);
        }
        if(inter)for(int s=0;s<n;s++){
            pj_comp *m=&j->c[who[s]];
            for(int v=0;v<m->v;v++)for(int h=0;h<m->h;h++){
                int bx=x*m->h+h,by=y*m->v+v;
                pj_block(j,m,by*m->sx+bx,pj_at(j,who[s],bx,by),ss,se,ah,al);
            }
        }else pj_block(j,&j->c[who[0]],y*j->c[who[0]].sx+x,pj_at(j,who[0],x,y),ss,se,ah,al);
    }
    if(j->record&&j->my1<j->mcuy)pj_note(j,mk+j->my1); /* where the next slice starts */
}
/* every marker of the file; with decode, the scans too. 1 = read */
static int pj_parse(pj_t *j,const uint8_t *d,unsigned n,int decode){
    const uint8_t *p=d+2,*end=d+n; int sized=0,scans=0;
    if(n<4||d[0]!=0xFF||d[1]!=0xD8)return 0;
    j->scan=0; j->base=d;
    while(p+4<=end){
        if(p[0]!=0xFF||p[1]==0xFF||p[1]==0x00||(p[1]>=0xD0&&p[1]<=0xD7)){p++; continue;} /* what a scan left unread */
        int m=p[1]; if(m==0xD9)break;
        int len=p[2]<<8|p[3]; const uint8_t *s=p+4,*e=p+2+len; if(len<2||e>end)break;
        if(m==0xDB)while(s<e){
            int wide=*s>>4,id=*s++&3; if(wide>1||s+64*(wide+1)>e)return 0;
            for(int i=0;i<64;i++,s+=wide+1)j->qt[id][i]=wide?s[0]<<8|s[1]:s[0];
        }
        else if(m==0xC4)while(s+17<=e){
            int cls=*s>>4&1,id=*s&3,total=0; const uint8_t *count=++s;
            for(int i=0;i<16;i++)total+=*s++;
            if(total>256||s+total>e||!pj_table(cls?&j->hac[id]:&j->hdc[id],count,s,total))return 0;
            s+=total;
        }
        else if(m==0xC0||m==0xC1||m==0xC2){
            if(len<11||s[0]!=8)return 0;
            j->progressive=m==0xC2; j->h=s[1]<<8|s[2]; j->w=s[3]<<8|s[4]; j->nc=s[5];
            if(!j->w||!j->h||(j->nc!=1&&j->nc!=3)||len<8+3*j->nc)return 0;
            j->hmax=j->vmax=1;
            for(int i=0;i<j->nc;i++){
                pj_comp *c=&j->c[i]; c->id=s[6+i*3]; c->h=s[7+i*3]>>4; c->v=s[7+i*3]&15; c->q=s[8+i*3]&3;
                if(j->nc==1)c->h=c->v=1;
                if(c->h<1||c->h>2||c->v<1||c->v>2)return 0;
                if(c->h>j->hmax)j->hmax=c->h;
                if(c->v>j->vmax)j->vmax=c->v;
            }
            j->mcux=(j->w+8*j->hmax-1)/(8*j->hmax); j->mcuy=(j->h+8*j->vmax-1)/(8*j->vmax);
            for(int i=0;i<j->nc;i++){
                pj_comp *c=&j->c[i]; c->sx=j->mcux*c->h;
                c->bw=(j->w*c->h+8*j->hmax-1)/(8*j->hmax); c->bh=(j->h*c->v+8*j->vmax-1)/(8*j->vmax);
            }
            sized=1;
            if(!decode)return 1;
        }
        else if(m==0xDD&&len>=4){ if(s[0]|s[1])return 0; }
        else if(m==0xDA){
            int ns=s[0],who[3]; if(!sized||ns<1||ns>j->nc||len<6+2*ns)return 0;
            for(int i=0;i<ns;i++){
                int c=0; while(c<j->nc&&j->c[c].id!=s[1+i*2])c++;
                if(c==j->nc)return 0;
                who[i]=c; j->c[c].dc=s[2+i*2]>>4&3; j->c[c].ac=s[2+i*2]&3;
            }
            const uint8_t *t=s+1+2*ns; int ss=t[0],se=t[1],ah=t[2]>>4,al=t[2]&15;
            if(se>63||ss>se)return 0;
            j->p=e; j->end=end;
            if(j->scan>=PJ_SCANS||(j->record&&sizeof(pj_idx)+(j->scan+1)*j->idx->rows*sizeof(pj_mark)>j->idxcap))return 0;
            if(!j->record&&ss&&j->k==1){p=d+j->idx->next[j->scan++]; scans++; continue;} /* 1/8: the averages are enough */
            int now=j->scan; pj_scan(j,ns,who,ss,se,ah,al); scans++;
            if(j->record){ /* the slice may stop inside the scan: look for the marker after it */
                const uint8_t *q=e; while(q+2<=end&&!(q[0]==0xFF&&q[1]&&q[1]!=0xFF&&(q[1]&0xF8)!=0xD0))q++;
                j->idx->next[now]=(uint32_t)(q-d);
            }
            p=d+j->idx->next[now]; /* then on to the next marker */
            continue;
        }
        else if((m&0xF0)==0xC0&&m!=0xC4&&m!=0xC8&&m!=0xCC)return 0; /* other kinds of JPEG */
        p=e;
    }
    return scans>0;
}
static int pj_size(const uint8_t *d,unsigned n,void *arena,unsigned cap,int *w,int *h){
    pj_t *j=arena; if(cap<sizeof *j)return 0;
    memset(j,0,sizeof *j); if(!pj_parse(j,d,n,0))return 0;
    *w=j->w; *h=j->h; return 1;
}
/* reads the whole file, in slices when it is tall. 1 = idx is filled, 0 = not a picture it reads, -1 = the arena is too
 * small for it */
static int pj_index(const uint8_t *d,unsigned n,void *arena,unsigned cap,pj_idx *idx,unsigned idxcap){
    pj_t *j=arena; if(cap<sizeof *j||idxcap<sizeof *idx)return -1;
    memset(j,0,sizeof *j); if(!pj_parse(j,d,n,0))return 0;
    unsigned head=(sizeof *j+7)&~7u,nzrow=0; /* what a refining scan needs to know about one row of MCUs */
    for(int i=0;i<j->nc&&j->progressive;i++)nzrow+=j->c[i].sx*j->c[i].v;
    if(head+nzrow*8>cap)return -1;
    int rows=j->mcuy,band=nzrow?(int)((cap-head)/(nzrow*8)):rows;
    j->nz=(uint64_t*)((uint8_t*)arena+head);
    j->k=8; memset(j->slot,-1,64); j->record=1; j->idx=idx; j->idxcap=idxcap; idx->rows=rows;
    for(int my=0;my<rows;my+=band){
        unsigned used=0; j->my0=my; j->my1=my+band<rows?my+band:rows;
        for(int i=0;i<j->nc&&nzrow;i++){pj_comp *c=&j->c[i]; c->off=(int)used-my*c->v*c->sx; used+=c->sx*(j->my1-my)*c->v;}
        memset(j->nz,0,used*8);
        if(!pj_parse(j,d,n,1))return 0;
    }
    idx->scans=j->scan; return 1;
}
/* a k x k inverse transform of a k x k corner: the picture at 1/(8/k) */
static void pj_idct(pj_t *j,const int16_t *c,const uint16_t *q,uint8_t *out,int stride){
    float *f=j->f,*t=j->t; const float *cs=j->cs; const int *zzpos=j->zzpos; int k=j->k,ac=0;
    for(int i=0;i<k*k;i++){f[i]=(float)c[i]*q[zzpos[i]]; if(i&&c[i])ac=1;}
    if(!ac){
        int v=(int)(f[0]/8+128.5f); v=v<0?0:v>255?255:v;
        for(int y=0;y<k;y++)memset(out+y*stride,v,k);
        return;
    }
    for(int y=0;y<k;y++){
        int any=0; for(int u=0;u<k;u++)any|=c[y*k+u];
        for(int x=0;x<k;x++){float s=0; if(any)for(int u=0;u<k;u++)s+=f[y*k+u]*cs[x*8+u]; t[y*k+x]=s;}
    }
    for(int y=0;y<k;y++)for(int x=0;x<k;x++){
        float s=128.5f; for(int v=0;v<k;v++)s+=t[v*k+x]*cs[y*8+v];
        out[y*stride+x]=s<0?0:s>255?255:(uint8_t)s;
    }
}
typedef void pj_rowfn(void *user,int y,const uint16_t *p);
/* a row as the file has it: y[x], cb[(off+x)>>hb], cr[(off+x)>>hr]; cb and cr are 0 for a grey picture */
typedef void pj_yccfn(void *user,int y,const uint8_t *yy,const uint8_t *cb,int hb,const uint8_t *cr,int hr,int off);
/* Columns x0..x0+w-1 of rows y0..y0+h-1 of the picture at 1/den (den 1 2 4 8), one row at a time, top to bottom: to
 * `row` as RGB565, or to `ycc` if there is one. 1 = done, 0 = not a picture it reads, -1 = the arena is too small. */
__attribute__((noinline)) static int pj_run(const uint8_t *d,unsigned n,pj_idx *idx,int den,int x0,int y0,int w,int h,void *arena,unsigned cap,pj_rowfn *row,pj_yccfn *ycc,void *user){
    pj_t *j=arena; if(cap<sizeof *j)return -1;
    memset(j,0,sizeof *j); if(!pj_parse(j,d,n,0))return 0;
    int k=8/den; j->k=k; j->den=den; j->idx=idx;
    int ow=(j->w+den-1)/den,oh=(j->h+den-1)/den;
    if(x0<0||y0<0||w<=0||h<=0||x0+w>ow||y0+h>oh)return 0;
    int *zzpos=j->zzpos; /* for the slot i: where its quantiser is in zigzag order */
    for(int i=0;i<64;i++){
        int r=pj_zz[i]/8,col=pj_zz[i]%8;
        if(r<k&&col<k){j->slot[i]=(int8_t)(r*k+col); zzpos[r*k+col]=i;}else j->slot[i]=-1;
    }
    float *cs=j->cs;
    for(int x=0;x<k;x++)for(int u=0;u<k;u++)cs[x*8+u]=(u?0.5f:0.35355339f)*cosf((2*x+1)*u*3.14159265f/(2*k));
    int mw=j->hmax*k,mh=j->vmax*k; /* an MCU in output pixels */
    int mx0=x0/mw,mx1=(x0+w+mw-1)/mw,cols=mx1-mx0;
    unsigned head=(sizeof *j+7)&~7u,fixed=head+w*2+16;
    unsigned per=0; for(int i=0;i<j->nc;i++)per+=cols*j->c[i].h*j->c[i].v*k*k*3; /* coefficients and pixels of one MCU row */
    unsigned nzrow=0; if(j->progressive&&k>1)for(int i=0;i<j->nc;i++)nzrow+=j->c[i].sx*j->c[i].v; /* blocks in one MCU row, all across */
    per+=nzrow*8;
    if(fixed+per>cap)return -1;
    int band=(cap-fixed)/per;
    uint8_t *a=arena; uint64_t *nz=(uint64_t*)(a+head); uint16_t *line=(uint16_t*)(a+head+nzrow*8*band);
    int first=y0/mh,last=(y0+h+mh-1)/mh;
    for(int my=first;my<last;my+=band){
        int my1=my+band<last?my+band:last,rows=my1-my;
        uint8_t *at=(uint8_t*)line+((w*2+15)&~15),*plane[3]; int16_t *coef[3]; int pw[3];
        for(int i=0;i<j->nc;i++){
            coef[i]=(int16_t*)at; at+=cols*j->c[i].h*rows*j->c[i].v*k*k*2;
            pw[i]=cols*j->c[i].h*k;
        }
        for(int i=0;i<j->nc;i++){plane[i]=at; at+=pw[i]*rows*j->c[i].v*k;}
        memset(coef[0],0,plane[0]-(uint8_t*)coef[0]); unsigned used=0;
        for(int i=0;i<j->nc&&nzrow;i++){pj_comp *c=&j->c[i]; c->off=(int)used-my*c->v*c->sx; used+=c->sx*rows*c->v;}
        memset(nz,0,used*8);
        j->mx0=mx0; j->mx1=mx1; j->my0=my; j->my1=my1; j->nz=nz;
        for(int i=0;i<j->nc;i++)j->coef[i]=coef[i];
        if(!pj_parse(j,d,n,1))return 0;
        for(int i=0;i<j->nc;i++){
            pj_comp *c=&j->c[i]; int bw=cols*c->h;
            for(int by=0;by<rows*c->v;by++)for(int bx=0;bx<bw;bx++)
                pj_idct(j,coef[i]+(by*bw+bx)*k*k,j->qt[c->q],plane[i]+by*k*pw[i]+bx*k,pw[i]);
        }
        for(int y=my*mh<y0?y0:my*mh;y<my1*mh&&y<y0+h;y++){
            int ry=y-my*mh,rx=x0-mx0*mw;
            const uint8_t *src[3]; int half[3]={0,0,0};
            for(int i=0;i<j->nc;i++){src[i]=plane[i]+ry*j->c[i].v/j->vmax*pw[i]; half[i]=j->c[i].h<j->hmax;}
            if(ycc){
                int grey=j->nc!=3;
                ycc(user,y,src[0]+rx,grey?0:src[1],half[1],grey?0:src[2],half[2],rx); continue;
            }
            for(int x=0;x<w;x++){
                int Y=src[0][(rx+x)>>half[0]],r=Y,g=Y,b=Y;
                if(j->nc==3){
                    int cb=src[1][(rx+x)>>half[1]]-128,cr=src[2][(rx+x)>>half[2]]-128;
                    r=Y+((91881*cr)>>16); g=Y-((22554*cb+46802*cr)>>16); b=Y+((116130*cb)>>16);
                    r=r<0?0:r>255?255:r; g=g<0?0:g>255?255:g; b=b<0?0:b>255?255:b;
                }
                line[x]=(uint16_t)((r&0xF8)<<8|(g&0xFC)<<3|b>>3);
            }
            row(user,y,line);
        }
    }
    return 1;
}
static int pj_draw(const uint8_t *d,unsigned n,pj_idx *idx,int den,int x0,int y0,int w,int h,void *arena,unsigned cap,pj_rowfn *row,void *user){
    return pj_run(d,n,idx,den,x0,y0,w,h,arena,cap,row,0,user);
}
static int pj_draw_ycc(const uint8_t *d,unsigned n,pj_idx *idx,int den,int x0,int y0,int w,int h,void *arena,unsigned cap,pj_yccfn *ycc,void *user){
    return pj_run(d,n,idx,den,x0,y0,w,h,arena,cap,0,ycc,user);
}
#pragma GCC pop_options
