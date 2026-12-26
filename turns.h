/* A video whose sound goes to the headphones: its picture and its sound are two files on one server, asked in pieces over
 * one connection. The next piece is asked while the one before still comes, so the round trip costs nothing, but never two
 * before an answer: YouTube drops a request that arrives beside another one. A sound piece is only what its ring has room
 * for. A picture piece may be more: the rest waits in the network (TCP holds the server) until the decoder takes some.
 * No network here. The includer gives head[] for an answer's headers. Part of play.c. */
#define PIECE 4096u /* the least a piece of sound is: every piece costs a round trip. film.h: nearer than this is read, not jumped */
#define PICTURE_LEAST 6144u
#define PICTURE_MOST 12288u /* more is more packets on the heap */
struct track{const char *path; unsigned char *ring; unsigned size; volatile unsigned *rd,*wr; /* bytes ever taken and put */
    unsigned got,total; /* where in the file the next byte is; its length, 0 until the first answer */ int off;};
static struct track tk[2]; /* 0 picture (core 1 takes it), 1 sound */
static unsigned sound_least=PIECE; /* MEASURING: more when the sound goes out as it is */
static struct {unsigned char asked,track[2],stale[2]; /* 0 to 2 answers to come, [0] first; stale: from before a jump */
    unsigned short size[2],at,end; /* at..end of the includer's buffer is not fed yet: its ring was full */
    unsigned left,hlen;} tn; /* left: of the first answer's body, 0 while its headers come */

static void turns_again(void){memset(&tn,0,sizeof tn);} /* a new connection */
static int turns_over(int t){return tk[t].off||(tk[t].total&&tk[t].got>=tk[t].total);}
static unsigned turns_have(int t){return *tk[t].wr-*tk[t].rd;}
static unsigned turns_at(int t){return tk[t].got-turns_have(t);} /* where in the file the next byte taken is */
static unsigned turns_out(int t){ /* asked and not here yet */
    unsigned n=0; for(int i=0;i<tn.asked;i++)if(tn.track[i]==t&&!tn.stale[i])n+=!i&&tn.left?tn.left:tn.size[i]; return n;
}
static unsigned turns_want(int t){ /* bytes to ask for now, 0 = none */
    struct track *k=&tk[t]; unsigned out=turns_out(t),held=turns_have(t)+out,from=k->got+out,n;
    if(k->off||(k->total?from>=k->total:out))return 0;
    unsigned more=k->total?k->total-from:~0u;
    if(t){ n=held<k->size?k->size-held:0; if(n<(more<sound_least?more:sound_least))return 0; }
    else{
        if(held>k->size+PICTURE_LEAST/2)return 0;
        /* as much picture as plays while 4 KB of sound do, so the sound behind it does not wait too long */
        n=k->total&&tk[1].total?(unsigned)((unsigned long long)k->total*4096u/tk[1].total):0;
        n=n<PICTURE_LEAST?PICTURE_LEAST:n>PICTURE_MOST?PICTURE_MOST:n;
    }
    return n<more?n:more;
}
static int turns_next(char *tail,unsigned cap,const char *host){ /* the file to ask next (-1 none), and the request after its path */
    if(tn.asked>1||(tn.asked&&!tn.left))return -1; /* the second only once the first one's headers are here */
    int t=1; unsigned n=turns_want(1); if(!n){t=0; n=turns_want(0);} if(!n)return -1;
    unsigned from=tk[t].got+turns_out(t);
    snprintf(tail,cap," HTTP/1.1\r\nHost: %s\r\nUser-Agent: pico\r\nRange: bytes=%u-%u\r\n\r\n",host,from,from+n-1);
    tn.track[tn.asked]=(unsigned char)t; tn.stale[tn.asked]=0; tn.size[tn.asked]=(unsigned short)n; tn.asked++; return t;
}
static const char *head_find(const char *name){ /* what stands behind this name in the headers, or 0 */
    size_t n=strlen(name);
    for(const char *p=head;(p=strchr(p,'\n'));)if(!strncasecmp(++p,name,n))return p+n;
    return 0;
}
/* what came. 0 fine, 1 a whole answer's headers are in head[] and are not a piece of a file (tn.track[0] says which one),
 * -1 nonsense. *used: less than n when the ring of the piece that comes is full */
static int turns_feed(const unsigned char *p,unsigned n,unsigned *used){
    unsigned all_n=n;
    while(n){
        if(tn.left){
            int t=tn.track[0]; struct track *k=&tk[t]; unsigned c=n<tn.left?n:tn.left;
            if(!tn.stale[0]){
                unsigned room=k->size-turns_have(t); if(c>room)c=room; if(!c)break;
                unsigned at=*k->wr%k->size,first=k->size-at<c?k->size-at:c;
                memcpy(k->ring+at,p,first); memcpy(k->ring,p+first,c-first);
                barrier(); *k->wr+=c; k->got+=c;
            }
            p+=c; n-=c;
            if(!(tn.left-=c)){tn.asked--; tn.track[0]=tn.track[1]; tn.stale[0]=tn.stale[1]; tn.size[0]=tn.size[1]; tn.hlen=0;}
            continue;
        }
        if(!tn.asked||tn.hlen>=sizeof head-1)return -1;
        head[tn.hlen++]=(char)*p++; n--;
        if(tn.hlen<4||memcmp(head+tn.hlen-4,"\r\n\r\n",4))continue;
        head[tn.hlen]=0;
        if(tn.hlen<13||memcmp(head+9,"206",3))return 1;
        const char *len=head_find("Content-Length:"),*range=head_find("Content-Range:"),*all=range?strchr(range,'/'):0;
        tn.left=len?strtoul(len,NULL,10):0; if(!tn.left||tn.left>tn.size[0]||!all)return -1;
        tk[tn.track[0]].total=strtoul(all+1,NULL,10);
        if(!tk[tn.track[0]].total)return -1;
    }
    *used=all_n-n; return 0;
}
/* The picture's piece cannot go on (its ring is full) while the sound behind it runs out (a stretch of few bytes a
 * second): the pieces of picture on their way are thrown away and asked again later. */
static void turns_unstick(void){
    if(!tn.left||tn.track[0]||tn.stale[0]||turns_have(0)<tk[0].size||turns_over(1)||turns_have(1)>=1024u)return;
    for(int i=0;i<tn.asked;i++)if(!tn.track[i])tn.stale[i]=1;
}
static void turns_go(int t,unsigned byte){ /* on from this byte of the file; nobody is taking bytes now */
    for(int i=0;i<tn.asked;i++)if(tn.track[i]==t)tn.stale[i]=1;
    *tk[t].rd=*tk[t].wr; tk[t].got=byte;
}
static void turns_take(int t,void *to,unsigned n){ /* n <= turns_have(); to 0: thrown away */
    struct track *k=&tk[t]; unsigned at=*k->rd%k->size,first=k->size-at<n?k->size-at:n;
    barrier();
    if(to){memcpy(to,k->ring+at,first); memcpy((char*)to+first,k->ring,n-first);}
    barrier(); *k->rd+=n;
}
