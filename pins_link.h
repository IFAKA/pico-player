/* Pinterest over picoos's link (core.h), for video.c: the two questions pins.h asks, as pins.h's own do over lwIP. */
static unsigned file_cap; /* what `file` holds: the memory picoos lends, less than the player had */
static int pin_fetch(int i,const char *size){
    for(int t=0;t<2;t++){ /* the server may have closed the kept connection: once more on a new one */
        if(!online())return 0;
        if(strcmp(peer,"i.pinimg.com")&&!dial("i.pinimg.com"))continue;
        char req[160]; int n=snprintf(req,sizeof req,"GET /%s/%s HTTP/1.1\r\nHost: i.pinimg.com\r\n\r\n",size,pin[i]);
        if(os->link_send(req,(size_t)n)!=PLAT_OK){shut(); continue;}
        int code=read_head(); const char *cl=code?header("Content-Length:"):NULL; unsigned len=cl?strtoul(cl,NULL,10):0;
        if(!code){shut(); continue;}
        if(code!=200||!len||len>file_cap||hlen-hend>len){shut(); return 0;}
        unsigned have=hlen-hend,heard=os->millis(); memcpy(file,head+hend,have);
        while(have<len){
            long got=os->link_recv(file+have,len-have,20);
            if(got<0||os->millis()-heard>8000u)break;
            if(got){have+=(unsigned)got; heard=os->millis();}
        }
        if(have==len){file_len=len; return 1;}
        shut();
    }
    return 0;
}
static void pin_search(const char *words){
    unsigned n=pin_query(words);
    npins=0; memset(&scan,0,sizeof scan); yth_reset();
    if(online()&&dial("www.pinterest.com")&&os->link_send(pictures,n)==PLAT_OK){
        unsigned heard=os->millis();
        for(;;){
            static unsigned char chunk[1024];
            long got=os->link_recv(chunk,sizeof chunk,20);
            if(got<0||os->millis()-heard>8000u)break;
            if(!got)continue;
            heard=os->millis(); if(yth_feed(chunk,(unsigned)got,pin_byte))break;
        }
    }
    shut();
}
