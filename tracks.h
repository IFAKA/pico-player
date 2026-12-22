/* The saved list (rows `LENGTH title \x1f artist TAB link\n`, then \x01 and other pages): the playing video's words and the link after it. */
#include <string.h>
static void track_copy(char *d,unsigned cap,const char *s,const char *e){
    unsigned n=(unsigned)(e-s); if(n>=cap)n=cap-1; memcpy(d,s,n); d[n]=0;
}
/* The song to play after (or before) video `id` on the saved page: rows of albums ("b:") are passed over. */
enum {TRACK_NEXT,TRACK_PREV,TRACK_FIRST,TRACK_SHUFFLE};
static void track_step(const char *rows,const char *id,int how,unsigned seed,char *out,unsigned on){
    const char *link[8],*end_of[8]; int n=0,at=-1; out[0]=0;
    for(const char *p=rows,*end;*p&&*p!=1&&(end=strchr(p,'\n'))&&n<8;p=end+1){
        const char *tab=memchr(p,'\t',(size_t)(end-p));
        if(!tab||end-tab<12||memcmp(tab+1,"https://",8))continue;
        if(!memcmp(end-11,id,11))at=n;
        link[n]=tab+1; end_of[n]=end; n++;
    }
    int to=-1;
    if(how==TRACK_FIRST)to=n?0:-1;
    else if(at<0)return;
    else if(how==TRACK_NEXT)to=at+1<n?at+1:-1;
    else if(how==TRACK_PREV)to=at-1;
    else if(n>1)to=(at+1+(int)(seed%(unsigned)(n-1)))%n; /* any but this one */
    if(to>=0)track_copy(out,on,link[to],end_of[to]);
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
