/* The saved list (rows `LENGTH title \x1f artist TAB link\n`, then \x01 and other pages): the playing video's words and the link after it. */
#include <string.h>
static void track_copy(char *d,unsigned cap,const char *s,const char *e){
    unsigned n=(unsigned)(e-s); if(n>=cap)n=cap-1; memcpy(d,s,n); d[n]=0;
}
static void track_find(const char *rows,const char *id,char *title,unsigned tn,char *by,unsigned bn,char *len,unsigned ln,char *next,unsigned nn){
    int found=0; title[0]=by[0]=len[0]=next[0]=0;
    for(const char *p=rows,*end;*p&&*p!=1&&(end=strchr(p,'\n'));p=end+1){
        const char *tab=memchr(p,'\t',(size_t)(end-p));
        if(!tab)continue;
        if(found){track_copy(next,nn,tab+1,end); return;}
        if(end-tab<12||memcmp(end-11,id,11))continue;
        const char *l=p; while(l<tab&&*l==' ')l++;
        const char *t=l; while(t<tab&&*t!=' ')t++;
        track_copy(len,ln,l,t); if(!strcmp(len,"-"))len[0]=0; if(t<tab)t++;
        const char *a=memchr(t,0x1f,(size_t)(tab-t));
        track_copy(title,tn,t,a?a:tab);
        if(a)track_copy(by,bn,a+1,tab);
        found=1;
    }
}
