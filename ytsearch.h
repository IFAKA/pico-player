/* A YouTube search without a computer: POST /search, 60 KB of JSON, of which each result's id, title and length are kept
 * as the lines `LENGTH title \x1f channel TAB https://www.youtube.com/watch?v=ID` that the list on screen uses (picoos counts the newlines). Live streams (no
 * length) are left out: the player cannot play them yet. Needs ythttp.h and ytjson.h first. Reading stops when the page is full.
 * Words that start with \x02 are a YouTube Music search (songs only): the same rows, with music.youtube.com links. */
#define YTS_ROWS 8
static const char yts_path[]="/youtubei/v1/search?prettyPrint=false";
static struct {
    unsigned char music,col,part; unsigned sep;
    unsigned char pend,cap,arm,want,page,lines,done; /* pend: 1 id, 2 text comes next; cap: 1 id, 2 title, 3 length, 4 channel; want: 2 title, 3 length, 4 channel */
    unsigned rdepth,seen,idl,tl,ll,cl,outn,outcap; char id[12],title[44],length[12],channel[28]; char *out;
} ys;
/* `query` words; page 0..: the rows 8*page+1 .. 8*page+8 */
static void yts_start(char *out,unsigned cap,int page,int music){
    yth_reset(); ytj_reset(); memset(&ys,0,sizeof ys); ys.music=(unsigned char)music;
    ys.out=out; ys.outcap=cap; ys.page=(unsigned char)page; if(cap)out[0]=0;
}
static int yts_request(char *buf,unsigned n,const char *query){
    int music=*query==2; query+=music;
    char f[220]; unsigned k=(unsigned)snprintf(f,sizeof f,"\"query\":\"");
    for(;*query&&k+8<sizeof f-40;query++){
        unsigned char c=(unsigned char)*query;
        if(c=='"'||c=='\\'){f[k++]='\\'; f[k++]=(char)c;}
        else if(c>=32&&c<127)f[k++]=(char)c;
    }
    k+=(unsigned)snprintf(f+k,sizeof f-k,"\",\"params\":\"%s\",",music?"EgWKAQIIAWoKEAkQBRAKEAMQBA==":"EgIQAQ%3D%3D"); /* only songs, only videos */
    return yth_post(buf,n,yts_path,f,music?2:0);
}
static void yts_emit(void){ /* the result that just ended */
    int ok=ys.idl==11&&ys.ll>0;
    if(ok){
        unsigned i=ys.seen++;
        if(i>=(unsigned)ys.page*YTS_ROWS&&ys.lines<YTS_ROWS){
            while(ys.tl&&ys.title[ys.tl-1]==' ')ys.tl--;
            while(ys.cl&&ys.channel[ys.cl-1]==' ')ys.cl--;
            int w=snprintf(ys.out+ys.outn,ys.outcap-ys.outn,"%8s %.*s\x1f%.*s\thttps://%s.youtube.com/watch?v=%s\n",ys.length,(int)ys.tl,ys.title,(int)ys.cl,ys.channel,ys.music?"music":"www",ys.id);
            if(w>0&&ys.outn+(unsigned)w+2<ys.outcap){ys.outn+=(unsigned)w; ys.lines++;}
            if(ys.lines==YTS_ROWS)ys.done=1;
        }
    }
}
static void yts_key(const char *k,unsigned len){
    ys.pend=0;
    if(ys.music){ /* a row has columns of runs: the title, then "artist - album - length" */
        if(len==31&&!memcmp(k,"musicResponsiveL",16)){ys.arm=1; return;}
        if(!ys.rdepth)return;
        if(len==41&&!memcmp(k,"musicResponsiveL",16))ys.col++;
        else if((len==4&&!memcmp(k,"menu",4))||(len==6&&!memcmp(k,"badges",6)))ys.col=9;
        else if(len==7&&!memcmp(k,"videoId",7)&&ys.idl!=11)ys.pend=1;
        else if(len==4&&!memcmp(k,"text",4)&&(ys.col==1||ys.col==2)){ys.want=ys.col==1?2:4; ys.pend=2;}
        return;
    }
    if(len==20&&!memcmp(k,"compactVideoRenderer",16)&&yj.depth>0){ys.arm=1; return;}
    if(!ys.rdepth)return;
    if(yj.depth==ys.rdepth){
        if(len==7&&!memcmp(k,"videoId",7))ys.pend=1;
        else if(len==5&&!memcmp(k,"title",5)){ys.want=2; ys.tl=0;}
        else if(len==10&&!memcmp(k,"lengthText",10)){ys.want=3; ys.ll=0;}
        else if(len==15&&!memcmp(k,"shortBylineText",15)){ys.want=4; ys.cl=0;}
    }else if(len==4&&!memcmp(k,"text",4)&&ys.want)ys.pend=2;
}
static void yts_sbegin(void){ ys.cap=ys.pend==1?1:ys.pend==2?ys.want:0; if(ys.cap==1)ys.idl=0; ys.pend=0; }
static void yts_send(void){ ys.cap=0; }
static void yts_chr(unsigned c){
    static const char latin[]="AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"; /* U+00C0..FF without accents: the screen is ASCII */
    static unsigned char lead;
    if(ys.cap==2||ys.cap==4){
        if(c==0xC3){lead=1; return;}
        if(lead){lead=0; c=(unsigned char)latin[c&63];}
    }
    if(ys.music&&ys.col==2&&ys.cap){ /* a dot between runs: the artist is before the first, the length after the last */
        ys.sep=(ys.sep<<8|(c&255))&0xFFFFFF;
        if(c==0x2022||ys.sep==0xE280A2){ys.part++; ys.ll=0; ys.length[0]=0; return;}
        if(ys.part){ if(ys.ll<10&&((c>='0'&&c<='9')||c==':'))ys.length[ys.ll++]=(char)c; ys.length[ys.ll]=0; return; }
    }
    switch(ys.cap){
    case 1: if(ys.idl<11&&(((c|32)>='a'&&(c|32)<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'))ys.id[ys.idl++]=(char)c; ys.id[ys.idl]=0; break;
    case 2: if(c>=32&&c<127&&ys.tl<40&&!(c==' '&&(!ys.tl||ys.title[ys.tl-1]==' ')))ys.title[ys.tl++]=(char)c; break; /* the screen has no emoji */
    case 3: if(ys.ll<10&&((c>='0'&&c<='9')||c==':'))ys.length[ys.ll++]=(char)c; ys.length[ys.ll]=0; break;
    case 4: if(c>=32&&c<127&&ys.cl<24)ys.channel[ys.cl++]=(char)c; break;
    }
}
static void yts_num(unsigned char d,int first){ (void)d; (void)first; ys.pend=0; }
static void yts_numend(void){}
static int yts_punct(unsigned char c){
    ys.pend=0;
    if(c=='{'){ if(ys.arm){ys.arm=0; ys.rdepth=yj.depth+1; ys.idl=ys.tl=ys.ll=ys.cl=0; ys.col=ys.part=0; ys.sep=0; ys.want=0; ys.length[0]=0;} }
    else if(c=='}'&&ys.rdepth){
        if(yj.depth+1==ys.rdepth){ys.rdepth=0; yts_emit(); return ys.done;}
        if(yj.depth==ys.rdepth)ys.want=0; /* the title, length or channel object is over */
    }
    return 0;
}
static const struct ytj_hooks yts_hooks={yts_key,yts_sbegin,yts_chr,yts_send,yts_num,yts_numend,yts_punct};
static int yts_byte(unsigned char c){ return ytj_byte(c,&yts_hooks); }
/* 1 = the page is full, 0 = more bytes please, -1 = refused or broken. After the answer ends, ys.lines says how many rows there are. */
static int yts_feed(const unsigned char *p,unsigned n){ return yth_feed(p,n,yts_byte); }
/* the answer ended or the page filled: how many rows there are (each ends in a newline, nothing after the last) */
static int yts_finish(void){ return ys.lines; }
