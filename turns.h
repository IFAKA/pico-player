/* A video whose sound goes to the headphones: its picture and its sound are two files on one server. One connection asks
 * for a piece of each in turn, and never for more than the file's ring has room for, so nothing waits in the network's memory.
 * No network here (the Mac tests it: film_test.c). The includer gives head[] for an answer's headers. */
#define PIECE 4096u /* smaller ones are not worth an answer's headers */
struct track{const char *path; unsigned char *ring; unsigned size; volatile unsigned rd,wr; /* bytes ever taken and put */
    unsigned got,total; /* where in the file the next byte is; its length, 0 until the first answer */ int off;};
#ifndef TURNS_MAIN /* stream.c has the bytes, play.c only the sound: it calls these */
#define TURNS_MAIN static
#endif
TURNS_MAIN struct track tk[2]; /* 0 picture (core 1 takes it), 1 sound */
TURNS_MAIN struct turns {int asked,turn,stale; unsigned left,hlen;} tn; /* stale: this answer is from before a jump */

static void turns_again(void){tn.asked=tn.stale=0; tn.left=tn.hlen=0;} /* a new connection */
TURNS_MAIN int turns_over(int t){return tk[t].off||(tk[t].total&&tk[t].got>=tk[t].total);}
static unsigned turns_want(int t){ /* bytes to ask for now, 0 = none */
    struct track *k=&tk[t]; if(turns_over(t))return 0;
    unsigned room=k->size-(k->wr-k->rd),more=k->total?k->total-k->got:~0u;
    return room<(more<PIECE?more:PIECE)?0:room<more?room:more;
}
static int turns_next(char *tail,unsigned cap,const char *host){ /* the file to ask next (-1 none), and the request after its path */
    unsigned n[2]={turns_want(0),turns_want(1)}; if(tn.asked||(!n[0]&&!n[1]))return -1;
    int t=!n[0]||(n[1]&&(unsigned long long)(tk[1].wr-tk[1].rd)*tk[0].size<(unsigned long long)(tk[0].wr-tk[0].rd)*tk[1].size); /* the emptier one */
    snprintf(tail,cap," HTTP/1.1\r\nHost: %s\r\nUser-Agent: pico\r\nRange: bytes=%u-%u\r\n\r\n",host,tk[t].got,tk[t].got+n[t]-1);
    tn.asked=1; tn.stale=0; tn.turn=t; tn.left=tn.hlen=0; return t;
}
static const char *head_find(const char *name){ /* what stands behind this name in the headers, or 0 */
    size_t n=strlen(name);
    for(const char *p=head;(p=strchr(p,'\n'));)if(!strncasecmp(++p,name,n))return p+n;
    return 0;
}
/* what came. 0 fine, 1 a whole answer's headers are in head[] and are not a piece of a file (tn.turn says which one), -1 nonsense */
static int turns_feed(const unsigned char *p,unsigned n){
    while(n){
        if(tn.left){
            struct track *k=&tk[tn.turn]; unsigned c=n<tn.left?n:tn.left;
            if(!tn.stale){
                if(c>k->size-(k->wr-k->rd))return -1; /* more than was asked for */
                unsigned at=k->wr%k->size,first=k->size-at<c?k->size-at:c;
                memcpy(k->ring+at,p,first); memcpy(k->ring,p+first,c-first);
                __sync_synchronize(); k->wr+=c; k->got+=c;
            }
            p+=c; n-=c; if(!(tn.left-=c))tn.asked=0;
            continue;
        }
        if(!tn.asked||tn.hlen>=sizeof head-1)return -1;
        head[tn.hlen++]=(char)*p++; n--;
        if(tn.hlen<4||memcmp(head+tn.hlen-4,"\r\n\r\n",4))continue;
        head[tn.hlen]=0;
        if(tn.hlen<13||memcmp(head+9,"206",3))return 1;
        const char *len=head_find("Content-Length:"),*range=head_find("Content-Range:"),*all=range?strchr(range,'/'):0;
        tn.left=len?strtoul(len,NULL,10):0; if(!tn.left||!all)return -1;
        tk[tn.turn].total=strtoul(all+1,NULL,10);
        if(!tk[tn.turn].total)return -1;
    }
    return 0;
}
TURNS_MAIN void turns_go(int t,unsigned byte){ /* on from this byte of the file; nobody is taking bytes now */
    if(tn.asked&&tn.turn==t)tn.stale=1;
    tk[t].rd=tk[t].wr; tk[t].got=byte;
}
TURNS_MAIN unsigned turns_have(int t){return tk[t].wr-tk[t].rd;}
TURNS_MAIN unsigned turns_at(int t){return tk[t].got-turns_have(t);} /* where in the file the next byte taken is */
TURNS_MAIN void turns_take(int t,void *to,unsigned n){ /* n <= turns_have(); to 0: thrown away */
    struct track *k=&tk[t]; unsigned at=k->rd%k->size,first=k->size-at<n?k->size-at:n;
    __sync_synchronize();
    if(to){memcpy(to,k->ring+at,first); memcpy((char*)to+first,k->ring,n-first);}
    __sync_synchronize(); k->rd+=n;
}
