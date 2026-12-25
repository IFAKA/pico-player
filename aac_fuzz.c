/* Broken input for aac.h and demux.h, to be built with the sanitizers: fuzz COUNT file.m4a file.aac...
 * The frames of the given streams with bits flipped, cut or made up; fixed seed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aac.h"
static unsigned long long state=12345;
static unsigned rnd(unsigned n){state=state*6364136223846793005ull+1442695040888963407ull; return (unsigned)(state>>33)%n;}
static unsigned char file[1<<21],bent[1<<21];
static size_t in_len,fpos;
static unsigned long records;
static int get(void *d,unsigned n){ if(n>in_len-fpos)return 0; memcpy(d,bent+fpos,n); fpos+=n; return 1; }
static int put(const void *s,unsigned n){ (void)s; (void)n; return records<100000; }
static void keep(void){records++;}
#include "demux.h"
static void bend(unsigned char *p,int *n){
    unsigned how=rnd(8);
    if(how==0){*n=1+(int)rnd(600); for(int i=0;i<*n;i++)p[i]=(unsigned char)rnd(256); return;}
    if(how==1&&*n>1)*n=1+(int)rnd((unsigned)*n-1);
    for(unsigned k=1+rnd(how<5?3:40);k;k--)p[rnd((unsigned)*n)]^=(unsigned char)(1u<<rnd(8));
}
static unsigned char *frame[20000]; static int size[20000],config[20000][2],nframes;
int main(int argc,char **argv){
    if(argc<4)return 2;
    long count=atol(argv[1]);
    for(int a=3;a<argc;a++){
        FILE *f=fopen(argv[a],"rb"); if(!f)return 2;
        size_t n=fread(file,1,sizeof file,f),i=0; fclose(f);
        while(i+7<=n&&nframes<20000){
            size_t len=(size_t)(file[i+3]&3)<<11|file[i+4]<<3|file[i+5]>>5;
            if(len<8||i+len>n)break;
            size[nframes]=(int)len-7; frame[nframes]=malloc(len-7); memcpy(frame[nframes],file+i+7,len-7);
            config[nframes][0]=file[i+2]>>2&15; config[nframes][1]=(file[i+2]&1)<<2|file[i+3]>>6;
            nframes++; i+=len;
        }
    }
    static struct aac a;
    static unsigned char buf[8192];
    long good=0; int rate=0,ch=0;
    for(long i=0;i<count;i++){
        int k=(int)rnd((unsigned)nframes),n=size[k];
        if(config[k][0]!=rate||config[k][1]!=ch||!rnd(500)){
            rate=config[k][0]; ch=config[k][1];
            unsigned char asc[2]={(unsigned char)(2<<3|rate>>1),(unsigned char)(rate<<7|ch<<3)},junk[8];
            int jn=1+(int)rnd(8); for(int j=0;j<jn;j++)junk[j]=(unsigned char)rnd(256);
            aac_open(&a,junk,jn);
            if(aac_open(&a,asc,2))return 1;
        }
        memcpy(buf,frame[k],(size_t)n);
        bend(buf,&n);
        unsigned char *exact=malloc((size_t)n); memcpy(exact,buf,(size_t)n); /* so a read past the end is seen */
        short *room=malloc(sizeof(short)*1024u*(unsigned)ch);
        if(aac_frame(&a,exact,n,room)>0)good++;
        free(exact); free(room);
    }
    /* the file reader, fewer times: it only moves bytes */
    FILE *f=fopen(argv[2],"rb"); if(!f)return 2;
    size_t n=fread(file,1,sizeof file,f); fclose(f);
    for(size_t j=4,seen=0;j+4<=n;j++)if(!memcmp(file+j,"moof",4)&&seen++){ /* a second moof too big to take */
        memcpy(bent,file,n); memcpy(bent+j-4,"\0\1\0\0",4); in_len=n; fpos=0; records=0; segs=setlen=0; is_song=0; demux(); break;
    }
    long files=count/20;
    for(long i=0;i<files;i++){
        memcpy(bent,file,n); in_len=n; fpos=0; records=0; segs=setlen=0;
        for(unsigned k=1+rnd(12);k;k--){
            size_t at=rnd((unsigned)n);
            if(rnd(2)){ /* at a box or a descriptor, where it hurts */
                size_t j=at; while(j+4<n&&memcmp(file+j,"moof",4)&&memcmp(file+j,"trun",4)&&memcmp(file+j,"moov",4))j++;
                at=(j+rnd(64))%n;
            }
            bent[at]=rnd(3)?(unsigned char)rnd(256):0xff;
        }
        if(!rnd(4))in_len=rnd((unsigned)n);
        is_song=rnd(2); demux();
    }
    printf("%ld broken frames (%ld still decoded), %ld broken files\n",count,good,files);
    return 0;
}
