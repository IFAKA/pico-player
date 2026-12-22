/* The saved list (rows `LENGTH title \x1f artist TAB link\n`, then \x01 and other pages): the playing video's words and the link after it. */
#include <string.h>
#include <ctype.h>
#include <string.h>
static void track_copy(char *d,unsigned cap,const char *s,const char *e){
    unsigned n=(unsigned)(e-s); if(n>=cap)n=cap-1; memcpy(d,s,n); d[n]=0;
}
/* The song to play after (or before) video `id` in a list of rows (the page, or a whole album): rows of albums ("b:")
 * are passed over. A seed other than 0 shuffles: every song once, in an order of its own, then round again. */
enum {TRACK_NEXT,TRACK_PREV,TRACK_FIRST,TRACK_LAST};
static const char *track_row(const char **p,const char **end_of){ /* the next song row: its link */
    for(const char *end;**p&&**p!=1&&(end=strchr(*p,'\n'));){
        const char *row=*p,*tab=memchr(row,'\t',(size_t)(end-row)); *p=end+1;
        if(tab&&end-tab>=12&&!memcmp(tab+1,"https://",8)){ *end_of=end; return tab+1; }
    }
    return NULL;
}
static unsigned track_order(unsigned i,unsigned seed){ /* where song i comes: its own number when not shuffled */
    if(!seed)return i;
    unsigned x=i^seed; x=(x^(x>>16))*0x45d9f3bu; x=(x^(x>>16))*0x45d9f3bu; return x^(x>>16); /* no two alike */
}
static int track_step(const char *rows,const char *id,int how,unsigned seed,char *out,unsigned on){ /* 0: `id` is not in the list */
    const char *p=rows,*end,*link; unsigned i=0,here=0; int found=0; out[0]=0;
    for(;(link=track_row(&p,&end));i++) if(!memcmp(end-11,id,11)){here=track_order(i,seed); found=1; break;}
    if(!found&&(how==TRACK_NEXT||how==TRACK_PREV))return 0;
    int back=how==TRACK_PREV||how==TRACK_LAST,any=how==TRACK_FIRST||how==TRACK_LAST;
    const char *best=NULL,*best_end=NULL; unsigned at=0;
    for(p=rows,i=0;(link=track_row(&p,&end));i++){
        unsigned o=track_order(i,seed);
        if((any||(back?o<here:o>here))&&(!best||(back?o>at:o<at))){best=link; best_end=end; at=o;}
    }
    if(best)track_copy(out,on,best,best_end);
    return 1;
}
static void track_find(const char *rows,const char *id,char *title,unsigned tn,char *by,unsigned bn,char *len,unsigned ln,char *next,unsigned nn){
    int found=0; title[0]=by[0]=len[0]=next[0]=0;
    for(const char *p=rows,*end;*p&&*p!=1&&(end=strchr(p,'\n'));p=end+1){
        const char *tab=memchr(p,'\t',(size_t)(end-p));
        if(!tab)continue;
        if(found)break;
        if(end-tab<12||memcmp(end-11,id,11))continue;
        const char *l=p; while(l<tab&&*l==' ')l++;
        const char *t=l; while(t<tab&&*t!=' ')t++;
        track_copy(len,ln,l,t); if(!strcmp(len,"-"))len[0]=0; if(t<tab)t++;
        const char *a=memchr(t,0x1f,(size_t)(tab-t));
        track_copy(title,tn,t,a?a:tab);
        if(a)track_copy(by,bn,a+1,tab);
        found=1;
    }
    if(found)track_step(rows,id,TRACK_NEXT,0,next,nn);
}

/* Without an account, albums and playlists list video uploads. These find the song itself in a songs search. */
static void track_bare(char *d,unsigned cap,const char *s){ /* lower case letters and digits, without "(feat. ...)", "(Official Video)" */
    unsigned n=0;
    while(*s&&n+1<cap){
        if(*s=='('||*s=='['){
            const char *e=strpbrk(s,")]"); unsigned len=e?(unsigned)(e-s):(unsigned)strlen(s); /* a long title is cut short */
            char in[64]; unsigned k=0; for(;k<len&&k<sizeof in-1;k++)in[k]=(char)tolower((unsigned char)s[k]); in[k]=0;
            if(strstr(in,"feat")||strstr(in,"official")||strstr(in,"video")||strstr(in,"audio")||strstr(in,"lyric")){ s+=len+(e!=NULL); continue; }
        }
        if(isalnum((unsigned char)*s))d[n++]=(char)tolower((unsigned char)*s);
        s++;
    }
    d[n]=0;
}
/* `out` gets the id to play for the list's video `id`: itself if the search has it (it is a song), else the first song
 * with the same title and artist, else itself. `rows`: the search's, "length title \x1f artist \t link". */
static void track_song(const char *rows,const char *id,const char *title,const char *by,char out[12]){
    memcpy(out,id,11); out[11]=0;
    for(const char *p=rows,*end,*link;(link=track_row(&p,&end));) if(!memcmp(end-11,id,11))return;
    char want[48],who[32],have[48],them[32],first[32];
    track_copy(first,sizeof first,by,by+strcspn(by,",&"));
    track_bare(want,sizeof want,title); track_bare(who,sizeof who,first);
    for(const char *p=rows,*end,*link;(link=track_row(&p,&end));){
        const char *t=link-1; while(t>rows&&t[-1]!='\n')t--;
        t+=strspn(t," "); t+=strcspn(t," "); t+=*t==' ';
        const char *sep=memchr(t,'\x1f',(size_t)(link-t)); if(!sep)continue;
        char raw[48]; track_copy(raw,sizeof raw,t,sep); track_bare(have,sizeof have,raw);
        track_copy(raw,sizeof raw,sep+1,link-1); track_bare(them,sizeof them,raw);
        if(want[0]&&who[0]&&!strcmp(want,have)&&strstr(them,who)){ memcpy(out,end-11,11); return; }
    }
}
