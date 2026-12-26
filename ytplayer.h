/* The video's address without a computer: one POST to YouTube's /player answers 60 KB of JSON with the address of every
 * format. Only the url of one itag is kept. Needs ythttp.h and ytjson.h first. ytp_feed returns 1 once ytp_url has it. */
#define YTP_URL 2400
static unsigned ytp_itag=160; /* 144p H.264, what the player decodes; 140 for a song's sound alone (AAC 128 kbit/s) */
#ifndef YTP_BUF
static char ytp_url_store[YTP_URL];
#define YTP_BUF ytp_url_store /* the includer may give its own, to not keep two */
#endif
#define ytp_url YTP_BUF
/* A second format wanted too (ytp_itag2): the one that comes first is kept in ytp_keep (YTP_URL bytes), ytp_url gets the other */
static unsigned ytp_itag2,ytp_kept; static char *ytp_keep;
static unsigned char ytp_saw; /* MEASURING: 1 itag 139 listed, 2 itag 140, 4 the 139 address too long */
static const char ytp_path[]="/youtubei/v1/player?prettyPrint=false";
static struct {unsigned char pend,cap,num_tgt,have_itag,over,hit; unsigned odepth,itag,len;} yp; /* pend: 1 itag, 2 url comes next */
static int ytp_request(char *buf,unsigned n,const char *id){ /* the POST, or 0 if it does not fit; id: 11 characters */
    char f[48]; snprintf(f,sizeof f,"\"videoId\":\"%.11s\",",id);
    return yth_post(buf,n,ytp_path,f,1);
}
static void ytp_put(unsigned c){ if(yp.len+1<YTP_URL)ytp_url[yp.len++]=(char)c; else yp.over=1; }
static void ytp_key(const char *k,unsigned len){
    yp.pend=yj.depth!=yp.odepth?0:len==4&&!memcmp(k,"itag",4)?1:len==3&&!memcmp(k,"url",3)?2:0;
}
static void ytp_sbegin(void){ yp.cap=yp.pend==2; if(yp.cap){yp.len=0; yp.over=0;} yp.pend=0; }
static void ytp_send(void){ yp.cap=0; }
static void ytp_num(unsigned char d,int first){
    if(first){yp.num_tgt=yp.pend==1; yp.pend=0; if(yp.num_tgt)yp.itag=0;}
    if(yp.num_tgt)yp.itag=yp.itag*10+(d-'0');
}
static void ytp_numend(void){ if(yp.num_tgt){yp.have_itag=1; yp.num_tgt=0;} }
static void ytp_chr(unsigned c){ if(yp.cap)ytp_put(c); }
static int ytp_punct(unsigned char c){
    yp.pend=0;
    if(c=='{'){ if(yj.prev=='['||yj.prev==','){yp.have_itag=0; yp.itag=0; yp.len=0; yp.over=0; yp.odepth=yj.depth+1;} }
    else if(c=='}'&&yj.depth+1==yp.odepth&&yp.have_itag&&((ytp_saw|=yp.itag==139?(yp.over?5:1):yp.itag==140?2:0),1)&&(yp.itag==ytp_itag||(ytp_itag2&&(yp.itag==ytp_itag2||(ytp_itag2==139&&yp.itag==140))))&&yp.len&&!yp.over){
        ytp_url[yp.len]=0; if(!ytp_itag2)return 1;
        if(yp.itag!=ytp_itag&&strstr(ytp_url,"dubbed"))return 0; /* another voice */
        if(!ytp_kept){memcpy(ytp_keep,ytp_url,yp.len+1); ytp_kept=yp.itag; return 0;}
        return (yp.itag==ytp_itag)!=(ytp_kept==ytp_itag); /* one picture and one sound */
    }
    return 0;
}
static const struct ytj_hooks ytp_hooks={ytp_key,ytp_sbegin,ytp_chr,ytp_send,ytp_num,ytp_numend,ytp_punct};
static int ytp_byte(unsigned char c){ return ytj_byte(c,&ytp_hooks); }
static void ytp_reset(void){ yth_reset(); ytj_reset(); memset(&yp,0,sizeof yp); ytp_url[0]=0; ytp_kept=0; ytp_saw=0; }
static int ytp_feed(const unsigned char *p,unsigned n){ return yth_feed(p,n,ytp_byte); }
