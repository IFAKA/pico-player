/* A YouTube search without a computer: POST /search, 60 KB of JSON, of which each result's id, title and length are kept
 * as the lines `LENGTH title \x1f channel TAB https://www.youtube.com/watch?v=ID` that the list on screen uses (picoos counts the newlines). Live streams (no
 * length) are left out: the player cannot play them yet. Needs ythttp.h and ytjson.h first. Reading stops when the page is full.
 * Words that start with \x02 are a YouTube Music search (songs only): the same rows, with music.youtube.com links. */
#define YTS_ROWS 9 /* a 3x3 grid */
/* After \x02 one byte may say what is wanted (none: songs): \x03 albums, \x04 artists, \x05 playlists; \x06 + id: what is inside
 * an album, artist or playlist (rows that are albums, artists or playlists link "b:ID yPATH", their picture on
 * yt3.googleusercontent.com, "b:ID lPATH" on lh3, or "b:ID iVIDEO" with that video's); \x07 / \x0e + video id: find that song's album / artist
 * (ys.found then says so, ys.id has its id). What follows \x1f or \x1e is for the grid (name, the way back). */
enum {YM_SONGS,YM_ALBUMS,YM_ARTISTS,YM_PLAYLISTS,YM_INSIDE,YM_ALBUM_OF,YM_ARTIST_OF};
static int yts_mode(const char *q){
    if(q[0]!=2)return YM_SONGS;
    return q[1]>=3&&q[1]<=7?q[1]-2:q[1]==14?YM_ARTIST_OF:YM_SONGS;
}
static const char *yts_path_for(const char *q){
    int m=yts_mode(q);
    if(m==YM_INSIDE&&q[2]=='R'&&q[3]=='D')m=YM_ALBUM_OF; /* a radio: the same path */
    return m==YM_INSIDE?"/youtubei/v1/browse?prettyPrint=false":m>YM_INSIDE?"/youtubei/v1/next?prettyPrint=false":"/youtubei/v1/search?prettyPrint=false";
}
static struct {
    unsigned char music,col,part; unsigned sep;
    unsigned char mode,artist,card,nav,browse,found,head; unsigned hdepth,hl; char by[28];
    unsigned char pend,cap,arm,want,page,lines,done,cut; /* pend: 1 id, 2 text, 3 browse id comes next; cap: 1 id, 2 title, 3 length, 4 channel, 5 the page's artist, 6 browse id, 8 the picture's address; want: 2 title, 3 length, 4 channel, 5 artist */
    unsigned rdepth,seen,idl,tl,ll,cl,outn,outcap; char id[48],title[44],length[12],channel[28]; char *out;
    unsigned char panel,olen,picl; char pic[136],olak[48],skip[12]; /* the album's own playlist id; the song a radio starts from, left out */
    char *all; unsigned alln,allcap; /* set after yts_start: every song of the answer too, not only the page's */
} ys;
/* `query` words; page 0..: the rows 9*page+1 .. 9*page+9 */
static void yts_start(char *out,unsigned cap,int page,const char *query){
    yth_reset(); ytj_reset(); memset(&ys,0,sizeof ys); ys.music=query[0]==2; ys.mode=(unsigned char)yts_mode(query);
    ys.artist=ys.mode==YM_INSIDE&&!memcmp(query+2,"UC",2);
    if(ys.mode==YM_INSIDE&&!strncmp(query+2,"RDAMVM",6))memcpy(ys.skip,query+8,strnlen(query+8,11));
    ys.out=out; ys.outcap=cap; ys.page=(unsigned char)page; if(cap)out[0]=0;
}
static int yts_request(char *buf,unsigned n,const char *query){
    int music=*query==2,mode=yts_mode(query); const char *path=yts_path_for(query); query+=music;
    char f[220];
    if(mode){ /* the kind byte, and for the last three an id */
        query++;
        if(mode>=YM_INSIDE){
            int radio=mode==YM_INSIDE&&query[0]=='R'&&query[1]=='D';
            snprintf(f,sizeof f,"\"%s\":\"%.*s\",%s",radio?"playlistId":mode==YM_INSIDE?"browseId":"videoId",(int)strcspn(query,"\x1e\x1f\"\\"),query,radio?"\"isAudioOnly\":true,":"");
            return yth_post(buf,n,path,f,2);
        }
    }
    static const char *const kinds[]={"EgWKAQIIAWoKEAkQBRAKEAMQBA==","EgWKAQIYAWoKEAkQChAFEAMQBA==","EgWKAQIgAWoKEAkQChAFEAMQBA==","EgeKAQQoAEABagoQAxAEEAoQCRAF"};
    unsigned k=(unsigned)snprintf(f,sizeof f,"\"query\":\"");
    for(;*query&&*query!=0x1e&&k+8<sizeof f-40;query++){
        unsigned char c=(unsigned char)*query;
        if(c=='"'||c=='\\'){f[k++]='\\'; f[k++]=(char)c;}
        else if(c>=32&&c!=127&&(c<0xC0||query[1]))f[k++]=(char)c; /* UTF-8, as the words are; no half letter at the end */
    }
    k+=(unsigned)snprintf(f+k,sizeof f-k,"\",\"params\":\"%s\",",music?kinds[mode]:"EgIQAQ%3D%3D"); /* only one kind of thing, or only videos */
    return yth_post(buf,n,path,f,music?2:0);
}
static void yts_emit(void){ /* the result that just ended */
    int song=ys.idl==11&&(ys.ll>0||(ys.mode==YM_INSIDE&&!ys.card))&&ys.tl&&!ys.browse;
    int box=ys.browse&&ys.tl&&(!memcmp(ys.id,"MPRE",4)||(!ys.card&&(!memcmp(ys.id,"UC",2)||!memcmp(ys.id,"VL",2))));
    if(!song&&!box)return;
    if(ys.skip[0]&&!strncmp(ys.id,ys.skip,11))return;
    unsigned i=ys.seen++;
    int shown=i>=(unsigned)ys.page*YTS_ROWS&&ys.lines<YTS_ROWS;
    if(!shown&&!(ys.all&&song))return;
    if(ys.cut){ /* more than fits: end after a word, and say there was more */
        unsigned k=ys.tl; while(k>28&&ys.title[k-1]!=' ')k--;
        if(k>28)ys.tl=k;
        while(ys.tl&&ys.title[ys.tl-1]==' ')ys.tl--;
        memcpy(ys.title+ys.tl,"..",2); ys.tl+=2; ys.cut=0;
    }
    while(ys.tl&&ys.title[ys.tl-1]==' ')ys.tl--;
    while(ys.cl&&ys.channel[ys.cl-1]==' ')ys.cl--;
    if(!ys.cl&&ys.hl){ memcpy(ys.channel,ys.by,ys.hl); ys.cl=ys.hl; } /* an album's rows do not name the artist: its top does */
    char row[340],pic[128]=""; const char *at=strstr(ys.pic,".com/");
    if(!box||!at||ys.picl>=sizeof ys.pic-1);
    else if(!memcmp(ys.pic+8,"i.ytimg.com/vi/",15))snprintf(pic,sizeof pic," i%.11s",ys.pic+23); /* some playlists */
    else if(!memcmp(ys.pic+8,"yt3.",4)||!memcmp(ys.pic+8,"lh3.",4))snprintf(pic,sizeof pic," %c%s",ys.pic[8],at+5); /* yt3.ggpht.com has the same pictures as yt3.googleusercontent.com */
    int w=snprintf(row,sizeof row,"%8s %.*s\x1f%.*s\t%s%s%s%s\n",box||!ys.ll?"-":ys.length, /* "-": no length */(int)ys.tl,ys.title,(int)ys.cl,ys.channel,
        box?"b:":ys.music?"https://music":"https://www",box?"":".youtube.com/watch?v=",ys.id,pic);
    if(w<=0||w>=(int)sizeof row)return;
    if(ys.all&&song&&ys.alln+(unsigned)w<ys.allcap){ memcpy(ys.all+ys.alln,row,(unsigned)w+1); ys.alln+=(unsigned)w; }
    if(shown&&ys.outn+(unsigned)w+2<ys.outcap){ memcpy(ys.out+ys.outn,row,(unsigned)w+1); ys.outn+=(unsigned)w; ys.lines++; }
    if(ys.lines==YTS_ROWS&&!ys.all)ys.done=1;
}
static void yts_key(const char *k,unsigned len){
    ys.pend=0;
    if(ys.music){ /* a row has columns of runs: the title, then "artist - album - length"; a card has a title and a subtitle */
        if(ys.mode>=YM_ALBUM_OF){ if(len==8&&!memcmp(k,"browseId",8))ys.pend=3; return; }
        if(len==31&&!memcmp(k,"musicResponsiveL",16)){ys.arm=1; return;}
        if(ys.mode==YM_INSIDE&&len==26&&!memcmp(k,"playlistPanelVid",16)){ys.arm=3; return;} /* a radio's song */
        if(ys.mode==YM_INSIDE&&!ys.olen&&len==10&&!memcmp(k,"playlistId",10)){ys.pend=4; return;}
        if(ys.artist&&len==23&&!memcmp(k,"musicTwoRowItemR",16)){ys.arm=2; return;}
        if(!ys.rdepth){
            if(len==16&&!memcmp(k,"straplineTextOne",16)){ys.want=5; ys.hl=0; ys.hdepth=yj.depth;}
            else if(ys.want==5&&len==4&&!memcmp(k,"text",4))ys.pend=2;
            return;
        }
        if(!ys.picl&&len==3&&!memcmp(k,"url",3)){ys.pend=5; return;} /* the first is the smallest picture */
        int top=yj.depth==ys.rdepth;
        if(ys.panel){
            if(top&&len==7&&!memcmp(k,"videoId",7))ys.pend=1;
            else if(top&&len==5&&!memcmp(k,"title",5))ys.want=2;
            else if(top&&len==10&&!memcmp(k,"lengthText",10))ys.want=3;
            else if(top&&len==14&&!memcmp(k,"longBylineText",14))ys.want=4; /* "artist - album - year": the artist */
            else if(len==4&&!memcmp(k,"text",4)&&ys.want)ys.pend=2;
            return;
        }
        if(top&&len==18&&!memcmp(k,"navigationEndpoint",16))ys.nav=1;
        else if(ys.nav&&len==8&&!memcmp(k,"browseId",8))ys.pend=3;
        else if(ys.card){
            if(top&&len==5&&!memcmp(k,"title",5))ys.want=2;
            else if(top&&len==8&&!memcmp(k,"subtitle",8))ys.want=4;
            else if(len==4&&!memcmp(k,"text",4)&&ys.want)ys.pend=2;
        }
        else if(len==41&&!memcmp(k,"musicResponsiveL",16))ys.col++;
        else if(len==42&&!memcmp(k,"musicResponsiveL",16))ys.col=7; /* the fixed column: the length */
        else if((len==4&&!memcmp(k,"menu",4))||(len==6&&!memcmp(k,"badges",6)))ys.col=9;
        else if(len==7&&!memcmp(k,"videoId",7)&&ys.idl!=11&&!ys.browse)ys.pend=1;
        else if(len==4&&!memcmp(k,"text",4)&&(ys.col==1||ys.col==2||ys.col==7)){ys.want=ys.col==1?2:ys.col==2?4:3; ys.pend=2;}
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
static void yts_sbegin(void){ ys.cap=ys.pend==1?1:ys.pend==2?ys.want:ys.pend==3?6:ys.pend==4?7:ys.pend==5?8:0; if(ys.cap==1||ys.cap==6)ys.idl=0; ys.pend=0; }
static void yts_send(void){
    if(ys.cap==6){
        if(ys.mode>=YM_ALBUM_OF){ if(!ys.found&&!memcmp(ys.id,ys.mode==YM_ALBUM_OF?"MPRE":"UC",ys.mode==YM_ALBUM_OF?4:2))ys.found=1; }
        else ys.browse=1;
    }
    if(ys.cap==7&&(ys.olen<8||strncmp(ys.olak,"OLAK5uy_",8)))ys.olen=0;
    ys.cap=0;
}
static void yts_chr(unsigned c){
    static const char latin[]="AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"; /* U+00C0..FF without accents: the screen is ASCII */
    static unsigned char lead;
    if(ys.cap==2||ys.cap==4||ys.cap==5){
        if(c==0xC3){lead=1; return;}
        if(lead){lead=0; c=(unsigned char)latin[c&63];}
    }
    int songs=ys.mode==YM_SONGS||(ys.mode==YM_INSIDE&&!ys.card);
    if(ys.music&&!songs&&ys.cap==4&&c==0x2022)c='-'; /* "Album - artist - year" stays whole */
    if(ys.music&&songs&&ys.col==2&&ys.cap==4){ /* a dot between runs: the artist is before the first, the length after the last */
        ys.sep=(ys.sep<<8|(c&255))&0xFFFFFF;
        if(c==0x2022||ys.sep==0xE280A2){ys.part++; ys.ll=0; ys.length[0]=0; return;}
        if(ys.part){ if(ys.ll<10&&((c>='0'&&c<='9')||c==':'))ys.length[ys.ll++]=(char)c; ys.length[ys.ll]=0; return; }
    }
    if(ys.panel&&ys.cap==4){
        ys.sep=(ys.sep<<8|(c&255))&0xFFFFFF;
        if(c==0x2022||ys.sep==0xE280A2)ys.part=1;
        if(ys.part)return;
    }
    switch(ys.cap){
    case 7: if(ys.olen<47){ys.olak[ys.olen++]=(char)c; ys.olak[ys.olen]=0;} break;
    case 1: case 6: if(ys.idl<47&&(((c|32)>='a'&&(c|32)<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'))ys.id[ys.idl++]=(char)c; ys.id[ys.idl]=0; break;
    case 2: /* the screen has no emoji */
        if(!ys.tl)ys.cut=0;
        if(c>=32&&c<127&&!(c==' '&&(!ys.tl||ys.title[ys.tl-1]==' '))){ if(ys.tl<40)ys.title[ys.tl++]=(char)c; else if(c!=' ')ys.cut=1; }
        break;
    case 3: if(ys.ll<10&&((c>='0'&&c<='9')||c==':'))ys.length[ys.ll++]=(char)c; ys.length[ys.ll]=0; break;
    case 4: if(c>=32&&c<127&&ys.cl<24)ys.channel[ys.cl++]=(char)c; break;
    case 8: if(c=='=')ys.cap=0; else if(c>32&&c<127&&ys.picl<sizeof ys.pic-1){ys.pic[ys.picl++]=(char)c; ys.pic[ys.picl]=0;} break; /* after the = comes its size */
    case 5: if(c>=32&&c<127&&ys.hl<24)ys.by[ys.hl++]=(char)c; break;
    }
}
static void yts_num(unsigned char d,int first){ (void)d; (void)first; ys.pend=0; }
static void yts_numend(void){}
static int yts_punct(unsigned char c){
    ys.pend=0;
    if(ys.found)return 1;
    if(c=='{'){ if(ys.arm){ys.card=ys.arm==2; ys.panel=ys.arm==3; ys.arm=0; ys.nav=ys.browse=0; ys.rdepth=yj.depth+1; ys.idl=ys.tl=ys.ll=ys.cl=ys.picl=0; ys.pic[0]=0; ys.col=ys.part=0; ys.sep=0; ys.want=0; ys.length[0]=0;} }
    else if(c=='}'&&ys.rdepth){
        if(yj.depth+1==ys.rdepth){ys.rdepth=0; yts_emit(); return ys.done;}
        if(yj.depth==ys.rdepth)ys.want=ys.nav=0; /* the title, length or channel object is over */
    }else if(c=='}'&&ys.want==5&&yj.depth==ys.hdepth)ys.want=0;
    return 0;
}
static const struct ytj_hooks yts_hooks={yts_key,yts_sbegin,yts_chr,yts_send,yts_num,yts_numend,yts_punct};
static int yts_byte(unsigned char c){ return ytj_byte(c,&yts_hooks); }
/* 1 = the page is full, 0 = more bytes please, -1 = refused or broken. After the answer ends, ys.lines says how many rows there are. */
static int yts_feed(const unsigned char *p,unsigned n){ return yth_feed(p,n,yts_byte); }
/* the answer ended or the page filled: how many rows there are (each ends in a newline, nothing after the last) */
static unsigned yts_fill(char *rows,unsigned n,unsigned cap){ /* put the artist where a row has none */
    for(char *p=rows;(p=strstr(p,"\x1f\t"))&&n+ys.hl<cap;p+=ys.hl+1){
        memmove(p+1+ys.hl,p+1,n-(unsigned)(p-rows)); memcpy(p+1,ys.by,ys.hl); n+=ys.hl;
    }
    return n;
}
static int yts_finish(void){ /* an album names its artist only after its songs */
    if(ys.mode==YM_INSIDE&&ys.hl){
        if(ys.lines)ys.outn=yts_fill(ys.out,ys.outn,ys.outcap);
        if(ys.all)ys.alln=yts_fill(ys.all,ys.alln,ys.allcap);
    }
    return ys.lines;
}
