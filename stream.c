/* Pico only: join Wi-Fi and stream the video named at URL_AT over HTTPS into a small ring, while it plays.
 * Core 0 owns the network (stream_open, stream_poll); core 1 takes the bytes with stream_get. Nothing is stored. */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <malloc.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "bt_pico.h" /* picoos's */
#include "sound.h"
#include "tusb.h"
#include "gap.h"
#include "plat.h"
int pico_radio_on(void){static int on; if(!on&&!cyw43_arch_init()){cyw43_arch_enable_sta_mode(); on=1;} return on;}
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "lwip/dns.h"
#include "lwip/altcp_tls.h"
#include "altcp_tls_mbedtls_structs.h"
#include "mbedtls/ssl.h"
#include "wifi_fast.h"
#include "store.h"
#include "root_ca.h"
/* The keyboard of `bt`: the Pico connects it by itself. One radio: while it calls (2.56 s at most), Wi-Fi gets nothing through,
 * and what was lost takes long to come again. So it calls before Wi-Fi joins, and later only while nothing is loading. */
static void keyboard_call(void){
    static absolute_time_t again; int s=plat_bt_now();
    if(s==PLAT_BT_JOINING)again=make_timeout_time_ms(1500);
    else if((s==PLAT_BT_WAITING||s==PLAT_BT_FAILED)&&time_reached(again))plat_bt_start(0);
}
static void keyboard_on(void){
    uint32_t from=time_us_32(); int s;
    bt_boot(); if(!kb_asleep())return;
    status("CONNECTING KEYBOARD"); gap_set_page_timeout(0x1000); keyboard_call();
    while((s=plat_bt_now())==PLAT_BT_JOINING&&time_us_32()-from<5000000){cyw43_arch_poll(); sleep_ms(2);}
    printf("keyboard %s in %u ms\n",s==PLAT_BT_UP?"up":"silent",(unsigned)(time_us_32()-from)/1000);
}
static char url[2400],host[128]; static const char *path; /* the address: first the video's page, then where its bytes are */
#define YTP_BUF url
#include "ythttp.h"
#include "ytjson.h"
#include "ytplayer.h"
#include "ytsearch.h"
#include "tracks.h"
#include "pico/multicore.h"
#include "hardware/watchdog.h"
#include "lcd.h"

#define turns_on (film&&tk[0].ring) /* the two addresses are known: turns.h fetches */
#define HERE (song_on||film==1) /* the sound is played here, not by the computer */
#define RING 24576u /* more than TCP_WND: only consumed bytes are acknowledged, so it cannot overflow */
_Static_assert(RING>=TCP_WND,"ring smaller than the TCP window");
static unsigned char ring[RING]; static volatile unsigned rd,wr; static unsigned acked;
static volatile int over; /* no more bytes will come */
volatile int want; /* core 0 asks core 1 to stop reading: a jump is coming */
static struct altcp_pcb *pcb; static struct altcp_tls_config *cfg; static ip_addr_t ip; static int found;
_Static_assert(sizeof url==YTP_URL,"url buffer");
#define LIST_CAP (FLASH_SECTOR_SIZE-FLASH_PAGE_SIZE) /* what save_list can keep */
#define searchrows ((char*)ring) /* the list, LIST_CAP long; the ring is free until a video streams, so it holds this too */
static int resolving,yres; /* 1 asking /player for the address of video vid, 2 asking /search for query, 3 the same for the song to play instead of vid; yres: 1 got it, -1 failed */
static char vid[12],ask[12],query[100]; static int qpage;
static char head[3584]; static unsigned hlen; static int body,tries;
int is_music,song_on,film; char track_title[44],track_by[28],track_next[64];
static int queued_now; /* this song came from the queue, not from the list */
#define TURNS_MAIN
#include "turns.h"
static unsigned got,total; static absolute_time_t heard; unsigned stream_reconnects,spins,spun,memfull;

static void loading_keys(void);
static void idle(void){ cyw43_arch_poll(); if(HERE){watchdog_update(); sound_poll();} } /* while waiting for the network */
static int pics,gridded,pinning; /* fetching a picture; showing the grid; Pinterest (pins.h) */
static void end(const char *why){ /* leave the reason on screen for 3 s, then back to the list, or to picoos */
    load_end(); lcd_bar(0,1,0); lcd_bar(1,1,0xF800); notice(why);
    for(int i=0;i<3;i++){printf("video failed: %s\n",why); sleep_ms(1000); check_quit();}
    if(gridded||pinning)back_to_os(); /* the grid itself failed: going back to it would go round for ever */
    back_after_error();
}
static struct pbuf *pend; static unsigned poff; /* the part of a record that did not fit the ring yet */
static void drop(void){
    if(pend){pbuf_free(pend); pend=NULL;}
    if(!pcb)return;
    altcp_recv(pcb,NULL); altcp_err(pcb,NULL);
    altcp_mbedtls_state_t *tls=pcb->state; /* lwip forgets to free the bytes we refused: 1.5 KB or more lost each time, until no handshake fits */
    if(tls&&tls->rx_app){pbuf_free(tls->rx_app); tls->rx_app=NULL;}
    if(altcp_close(pcb))altcp_abort(pcb);
    pcb=NULL;
}
static unsigned header(const char *name){ /* a number from the answer's headers, 0 if not there */
    size_t n=strlen(name);
    for(const char *p=head;(p=strchr(p,'\n'));) if(!strncasecmp(++p,name,n))return strtoul(p+n,NULL,10);
    return 0;
}
static int refused; /* told by stream_poll: a picture may be on its way to the screen now */
static volatile int redir; /* the server sent us to another address: the callback cannot wait for a name lookup, stream_poll does it */
static int location(void){ /* copy the Location header into url; 0 if missing or too long */
    for(const char *p=head;(p=strchr(p,'\n'));) if(!strncasecmp(++p,"Location:",9)){
        p+=9; while(*p==' ')p++;
        size_t n=strcspn(p,"\r\n"); if(n<9||n>=sizeof url||memcmp(p,"https://",8))return 0;
        memcpy(url,p,n); url[n]=0; return 1;
    }
    return 0;
}
static void drain(void){
    if(!pend)return;
    unsigned room=RING-(wr-rd),n=pend->tot_len-poff,first;
    if(n>room)n=room;
    if(!n)return;
    first=RING-wr%RING; if(first>n)first=n;
    pbuf_copy_partial(pend,ring+wr%RING,first,poff);
    if(n>first)pbuf_copy_partial(pend,ring,n-first,poff+first);
    __dmb(); wr+=n; got+=n; poff+=n; heard=get_absolute_time();
    if(poff>=pend->tot_len){pbuf_free(pend); pend=NULL;}
    __sev();
}
static err_t received(void *a,struct altcp_pcb *c,struct pbuf *p,err_t e){
    if(!p){altcp_recv(c,NULL); altcp_err(c,NULL); pcb=NULL; if(altcp_close(c)){altcp_abort(c); return ERR_ABRT;} return ERR_OK;}
    if(turns_on){
        int r=0; for(struct pbuf *q=p;q&&!r&&!redir;q=q->next)r=turns_feed(q->payload,q->len);
        if(r&&!redir){
            printf("%s: %.*s\n",tn.turn?"sound":"picture",r>0?(int)strcspn(head,"\r"):6,r>0?head:"broken");
            if(tn.turn)tk[1].off=1; /* the picture goes on without it */
            else if(r<0||head[9]!='3'||!location())refused=1;
            redir=1;
        }
        heard=get_absolute_time(); altcp_recved(c,p->tot_len); pbuf_free(p); __sev(); return ERR_OK;
    }
    if(resolving){
        for(struct pbuf *q=p;q&&!yres;q=q->next) yres=resolving==1?ytp_feed(q->payload,q->len):yts_feed(q->payload,q->len);
        altcp_recved(c,p->tot_len); pbuf_free(p); heard=get_absolute_time(); return ERR_OK;
    }
    if(body&&(pend||p->tot_len>RING-(wr-rd))){ /* behind a kept one everything waits, or the bytes change order */ /* no room for a whole TLS record: keep it, and stream_poll moves it in as the decoder eats (never wait here: core 0 also draws, and the decoder waits for that) */
        if(pend)return ERR_MEM;
        pend=p; poff=0; heard=get_absolute_time(); drain(); return ERR_OK;
    }
    heard=get_absolute_time(); unsigned skipped=0;
    for(struct pbuf *q=p;q;q=q->next){
        const unsigned char *s=q->payload;
        for(unsigned i=0;i<q->len;i++){
            if(body){ring[wr%RING]=s[i]; __dmb(); wr++; got++; continue;}
            if(hlen>=sizeof head-1)end("answer too long");
            head[hlen++]=s[i]; skipped++;
            if(hlen<4||memcmp(head+hlen-4,"\r\n\r\n",4))continue;
            head[hlen]=0; printf("%.*s\n",(int)strcspn(head,"\r"),head);
            if(hlen>12&&head[9]=='3'&&location()){redir=1; altcp_recved(c,p->tot_len); pbuf_free(p); return ERR_OK;}
            if(hlen<12||memcmp(head+9,"20",2)||(got&&head[11]!='6')){
                if(!pics)end("server said no");
                over=1; altcp_recved(c,p->tot_len); pbuf_free(p); return ERR_OK;
            }
            unsigned len=header("Content-Length:"); if(!len)end("no length");
            total=got+len; body=1;
        }
    }
    if(skipped)altcp_recved(c,skipped);
    pbuf_free(p); __sev(); return ERR_OK;
}
static int up; /* turns.h may ask */
static err_t connected(void *a,struct altcp_pcb *c,err_t e){
    int bad;
    if(turns_on){up=1; heard=get_absolute_time(); return ERR_OK;}
    if(resolving){
        char *req=malloc(4096); if(!req)end("memory"); /* only the page and search asks: it ends the video, so no lwip callback error */
        int n=resolving==1?ytp_request(req,4096,ask):yts_request(req,4096,query);
        bad=n<=0||n>=4096||altcp_write(c,req,n,TCP_WRITE_FLAG_COPY)||altcp_output(c);
        free(req);
    }else{ /* the video: written in pieces from the address itself, so no big buffer and no malloc to fail (a failed malloc here made lwip free a pbuf twice) */
        char tail[128];
        snprintf(tail,sizeof tail," HTTP/1.1\r\nHost: %s\r\nUser-Agent: pico\r\nRange: bytes=%u-\r\nConnection: close\r\n\r\n",host,got);
        bad=altcp_write(c,"GET ",4,0)||altcp_write(c,path,strlen(path),TCP_WRITE_FLAG_COPY)||altcp_write(c,tail,strlen(tail),TCP_WRITE_FLAG_COPY)||altcp_output(c);
    }
    if(bad)end("send");
    return ERR_OK;
}
static void broken(void *a,err_t e){pcb=NULL; heard=get_absolute_time(); printf("connection error %d\n",e);}
static void resolved(const char *n,const ip_addr_t *i,void *a){if(i){ip=*i; found=1;}else found=-1;}
static void start(void){ /* ask for everything from byte `got` on */
    hlen=0; body=0; acked=wr; heard=get_absolute_time(); up=0; turns_again();
    if(!(pcb=altcp_tls_new(cfg,IPADDR_TYPE_V4)))end("TLS setup");
    mbedtls_ssl_set_hostname(altcp_tls_context(pcb),host);
    altcp_recv(pcb,received); altcp_err(pcb,broken);
    if(altcp_connect(pcb,&ip,443,connected))end("connect");
}
static void split(void),lookup(void);
static int join(const char *ssid,const char *pass,int ms,int started){ /* 0 = up. The first try after the start is the fast one */
    if(!started&&wifi_fast_join(ssid,pass))return 1;
    absolute_time_t until=make_timeout_time_ms(ms); int link;
    while((link=cyw43_tcpip_link_status(&cyw43_state,CYW43_ITF_STA))!=CYW43_LINK_UP){
        if(link==CYW43_LINK_BADAUTH||link==CYW43_LINK_FAIL||time_reached(until))return 1;
        if(link==CYW43_LINK_NONET&&wifi_fast_join(ssid,pass))return 1; /* not seen: a full search, until the time is up */
        cyw43_arch_poll(); loading_keys(); sleep_ms(1);
    }
    return 0;
}
static int rejoin(void){ /* 1 = the Wi-Fi was lost, and joining it again is on its way */
    int link=cyw43_tcpip_link_status(&cyw43_state,CYW43_ITF_STA);
    if(link==CYW43_LINK_UP)return 0;
    if(link<=CYW43_LINK_DOWN){ /* not joining yet, or that failed */
        char ssid[33]={0},pass[65]={0}; const unsigned char *net=IN_FLASH(NET_AT_OFF);
        memcpy(ssid,net+12,32); memcpy(pass,net+12+33,64);
        cyw43_arch_wifi_connect_async(ssid,pass[0]?pass:NULL,pass[0]?CYW43_AUTH_WPA2_MIXED_PSK:CYW43_AUTH_OPEN);
    }
    printf("joining the Wi-Fi again (link %d)\n",link); return 1;
}
static int turns_poll(void){ /* 1 = all is well */
    if(turns_over(0)&&!over){over=1; __sev();}
    if(pcb&&up&&!tn.asked){
        char tail[200]; int t=turns_next(tail,sizeof tail,host); heard=get_absolute_time();
        if(t<0)return 1; /* the rings are full: silence is ours */
        const char *p=t?tk[1].path:path;
        if(altcp_write(pcb,"GET ",4,0)||altcp_write(pcb,p,strlen(p),TCP_WRITE_FLAG_COPY)||altcp_write(pcb,tail,strlen(tail),TCP_WRITE_FLAG_COPY)||altcp_output(pcb)){printf("send failed\n"); drop();}
    }
    if(!pcb&&!turns_want(0)&&!turns_want(1)){heard=get_absolute_time(); return 1;} /* nothing to ask: no need of a connection yet */
    return 0;
}
void stream_poll(void){
    cyw43_arch_poll(); drain();
    if(refused)end("server said no");
    if(redir){redir=0; drop(); split(); lookup(); tries=0; start(); return;}
    if(turns_on){ if(turns_poll())return; goto alive; }
    int n=(int)(rd-acked); /* negative: still reading what an earlier connection brought */
    if(n>0){if(pcb)altcp_recved(pcb,n); acked+=n;}
    if(over)return;
    if(wr-rd>RING/2)heard=get_absolute_time(); /* a full ring stops the sender: silence then is not a dead link (a song takes it slowly) */
    if(body&&got>=total){over=1; drop(); __sev(); return;}
    /* Only used bytes are acknowledged, so while the ring holds more than the window minus one 16 KB TLS record the server may not finish the next record: that silence is ours, not a dead link */
    if(pcb&&body&&wr-rd>TCP_WND-MBEDTLS_SSL_IN_CONTENT_LEN-1024)heard=get_absolute_time();
alive:;
    /* then 5 s of silence: open it again. A connection that failed: wait 1 s longer after each try */
    int64_t quiet=absolute_time_diff_us(heard,get_absolute_time());
    if(pend||(pcb?quiet<5000000:quiet<1000000LL*tries))return;
    static unsigned from; /* eight tries in a row that bring nothing: give up */
    unsigned at=turns_on?tk[0].got+tk[1].got:got;
    if(at!=from)tries=0;
    from=at;
    if(++tries>8)end("connection lost");
    int32_t rssi=0; cyw43_wifi_get_rssi(&cyw43_state,&rssi);
    stream_reconnects++; printf("connecting again at %u KB (ring %u, ring waits %u for %u ms, refused %u, pcb %d, signal %d dBm, link %d)\n",at/1024,turns_on?turns_have(0):wr-rd,spins,spun,memfull,pcb!=NULL,(int)rssi,cyw43_tcpip_link_status(&cyw43_state,CYW43_ITF_STA));
    if(rejoin()){drop(); heard=get_absolute_time(); return;}
    printf("heap before %u",(unsigned)mallinfo().fordblks); drop(); printf(" after drop %u",(unsigned)mallinfo().fordblks); start(); printf(" after start %u\n",(unsigned)mallinfo().fordblks);
}
void stream_idle(void){heard=get_absolute_time(); tries=0;}
void stream_seek(unsigned byte){
    if(turns_on){turns_go(0,byte); over=0; tries=0; return;}
    drop(); rd=wr; got=byte; over=0; tries=0; start();
}
int stream_get(void *dst,unsigned n){ /* core 1; 0 = the video ended */
    unsigned char *d=dst; int two=turns_on; unsigned size=two?tk[0].size:RING; volatile unsigned *r=two?&tk[0].rd:&rd,*w=two?&tk[0].wr:&wr;
    while(n){
        if(want)return 0;
        unsigned have=*w-*r;
        if(!have){ if(over&&*w==*r)return 0; __wfe(); continue; }
        __dmb();
        unsigned k=have<n?have:n,at=*r%size; if(k>size-at)k=size-at;
        memcpy(d,ring+at,k);
        __dmb(); *r+=k; d+=k; n-=k;
    }
    return 1;
}
static void split(void){ /* host and path of url */
    const char *slash=memcmp(url,"https://",8)?NULL:strchr(url+8,'/');
    if(!slash||slash-url-8>=sizeof host)end("bad address");
    memcpy(host,url+8,slash-url-8); host[slash-url-8]=0; path=slash;
}
static void lookup(void){ /* the address of host */
    found=0;
    err_t e=dns_gethostbyname(host,&ip,resolved,NULL);
    if(e==ERR_OK)found=1; else if(e!=ERR_INPROGRESS)end("name lookup");
    absolute_time_t limit=make_timeout_time_ms(15000);
    while(found!=1){idle(); loading_keys(); if(found<0||time_reached(limit))end("name lookup");}
}
static void save_list(void){ /* what the grid shows again: "RET2", the page digit, the words, then the rows one page on */
    static unsigned char head[FLASH_PAGE_SIZE]; unsigned char *rows=ring+4096; const unsigned rowsize=LIST_CAP; /* the ring again: past the list */
    unsigned ll=strlen(ys.out); if(ll>=rowsize)end("list too long");
    memset(head,0,sizeof head); memcpy(head,"RET2",4); head[4]='0'+qpage; strcpy((char*)head+5,query);
    memset(rows,0xFF,rowsize); memcpy(rows,ys.out,ll+1);
    const unsigned char *old=(const unsigned char*)(XIP_BASE+RET_AT); const unsigned cap=FLASH_SECTOR_SIZE-FLASH_PAGE_SIZE-8;
    if(qpage&&ll<cap&&!memcmp(old,"RET2",4)&&!strcmp((const char*)old+5,query)){ /* the pages saved before stay, nearest first: paging back and forth needs no new search */
        struct {const char *t; unsigned len; int d;} r[10]; int n=0; const char *e=(const char*)old+FLASH_SECTOR_SIZE,*t=(const char*)old+FLASH_PAGE_SIZE; int d=old[4]-'0';
        while(n<10&&t<e){
            const char *z=memchr(t,0,e-t); if(!z)break;
            const char *m=memchr(t,1,z-t);
            r[n].t=t; r[n].len=(unsigned)((m?m:z)-t); r[n].d=d; n++;
            if(!m||m+2>z)break;
            d=m[1]-'0'; t=m+2;
        }
        for(int dist=1;dist<10;dist++)for(int i=0;i<n;i++){
            if(r[i].d<0||r[i].d>9||r[i].d==qpage||abs(r[i].d-qpage)!=dist||ll+r[i].len+3>cap)continue;
            rows[ll++]=1; rows[ll++]=(unsigned char)('0'+r[i].d); memcpy(rows+ll,r[i].t,r[i].len); ll+=r[i].len; rows[ll]=0;
        }
    }
    uint32_t irq=save_and_disable_interrupts();
    flash_range_erase(RET_AT,FLASH_SECTOR_SIZE);
    flash_range_program(RET_AT,head,sizeof head);
    flash_range_program(RET_AT+FLASH_PAGE_SIZE,rows,(ll/FLASH_PAGE_SIZE+1)*FLASH_PAGE_SIZE);
    restore_interrupts(irq);
}
/* repeat, shuffle and the volume live in a watchdog register: they outlive a restart and last until power off */
#define MODES (watchdog_hw->scratch[2]) /* bits 0..1: 0 off, 1 this song, 2 this page; bit 2: shuffle; 3..6: volume; from 8: the shuffled order */
int stream_volume(int step){ /* of the headphones: 0..100 by tens; the first song starts at 20: loud headphones hurt */
    int v=MODES>>3&15; v=(v?v-1:2)+step; v=v<0?0:v>10?10:v;
    MODES=(MODES&~0x78u)|(unsigned)(v+1)<<3; sound_volume(v*10); return v*10;
}
#define GO_ON_MAGIC 0x676f6f6eu /* in watchdog scratch 3: after this search, play its first song */
/* A restart would drop the headphones: in song mode, what only asks for another song jumps back into
 * stream_song_move instead. The queue, album and radio logic stays as it is. */
static jmp_buf hop; static int hopping; static char hop_to[100];
void __aeabi_unwind_cpp_pr0(void){} /* the C library's setjmp asks for it; the real one brings the C++ unwinder, 4 KB of RAM */
static void restart(const char *what,const char *text,unsigned n){ /* `what` + text for the next start of the player */
    multicore_reset_core1(); /* flash is about to be written: nothing else may run from it */
    int song=!memcmp(what,"URL1",4),search=!memcmp(what,"SRC1",4)&&watchdog_hw->scratch[3]==GO_ON_MAGIC;
    if(hopping&&(song||search)){ if(n>=sizeof hop_to)n=sizeof hop_to-1; memcpy(hop_to,text,n); hop_to[n]=0; longjmp(hop,song?1:2); }
    if(song_on||film)sound_stop();
    bt_bye();
    static unsigned char page[FLASH_PAGE_SIZE]; memset(page,0,sizeof page); memcpy(page,what,4); memcpy(page+4,text,n<sizeof page-5?n:sizeof page-5);
    save_and_disable_interrupts();
    flash_range_erase(URL_AT,FLASH_SECTOR_SIZE); flash_range_program(URL_AT,page,sizeof page);
    watchdog_hw->scratch[0]=PLAY_MAGIC; watchdog_reboot(0,0,100); for(;;)tight_loop_contents();
}
void stream_search(void){ /* key / : the search box, with a list to go back to */
    int m=is_music||query[0]==2; restart("SRC1",m?"1\x02":"1",m?2:1);
}
static void loading_keys(void){ /* q stops; Esc drops what is loading: the words again, or back to the list */
    if(pinning)return; /* pins.h reads the keys; what is typed while loading waits */
    int c=getchar_timeout_us(0);
    if(c=='q')back_to_os();
    if(c!=27)return;
    if(getchar_timeout_us(20000)>=0){stream_sound(); return;} /* an arrow key, or the computer connecting (ESC[99~) */
    if(resolving!=2||(query[0]==2&&query[1]<32)){drop(); back_after_error();} /* what is inside an album has no words to correct */
    char note[sizeof query+1]; int n=snprintf(note,sizeof note,"?%s",query);
    watchdog_hw->scratch[3]=0; restart("SRC1",note,(unsigned)n);
}
void stream_sound(void){ /* `alt`: a computer that knows the song already does nothing */
    if(!HERE&&vid[0]&&resolving!=2)printf("\033]7777;alt;https://%s.youtube.com/watch?v=%.11s\007",is_music?"music":"www",ask);
}
static void tell_computer(const char *link){ /* its sound moves on too; not when the headphones play it */
    if(!HERE){printf("\033]7777;snd;%s\007",link); sleep_ms(50);}
}
static void play(const char *link){
    tell_computer(link);
    restart("URL1",link,strlen(link));
}
static const char *saved_rows(void){
    const char *at=(const char*)IN_FLASH(RET_AT);
    return !memcmp(at,"RET2",4)&&memchr(at+FLASH_PAGE_SIZE,0,FLASH_SECTOR_SIZE-FLASH_PAGE_SIZE)?at+FLASH_PAGE_SIZE:NULL;
}
static const char *queue(void){ const char *at=(const char*)IN_FLASH(QUE_AT); return !memcmp(at,"QUE1",4)?at:NULL; }
static void play_queued(void){ /* the first waiting row, if there is one */
    const char *q=queue(); if(!q)return;
    const char *rows=q+FLASH_PAGE_SIZE; if(!memchr(rows,0,FLASH_SECTOR_SIZE-FLASH_PAGE_SIZE))return;
    const char *end=strchr(rows,'\n'),*tab=end?memchr(rows,'\t',(size_t)(end-rows)):NULL; if(!tab||end-rows>=180||end-tab-1>=64)return;
    char link[64]; track_copy(link,sizeof link,tab+1,end);
    multicore_reset_core1(); /* the video is over: the ring is free to build the sector in */
    unsigned char *page=ring; _Static_assert(RING>=FLASH_SECTOR_SIZE,"ring"); memset(page,0,FLASH_SECTOR_SIZE); memcpy(page,"QUE1",4);
    unsigned n=(unsigned)(end+1-rows); memcpy(page+4,rows,n);
    /* a second queued song in a row keeps the way back to the list */
    const char *resume=track_next; const char *old=memchr(q+4,'\n',FLASH_PAGE_SIZE-4);
    if(old&&queued_now)resume=old+1;
    size_t rn=strnlen(resume,63); if(4+n+rn<FLASH_PAGE_SIZE)memcpy(page+4+n,resume,rn);
    strcpy((char*)page+FLASH_PAGE_SIZE,end+1);
    tell_computer(link);
    uint32_t irq=save_and_disable_interrupts();
    flash_range_erase(QUE_AT,FLASH_SECTOR_SIZE); flash_range_program(QUE_AT,page,FLASH_SECTOR_SIZE);
    restore_interrupts(irq);
    restart("URL1",link,strlen(link));
}
/* the whole album or playlist, if the saved page is one of its pages */
static const char *whole_rows(void){
    const char *all=(const char*)IN_FLASH(ALL_AT),*ret=(const char*)IN_FLASH(RET_AT);
    return saved_rows()&&!memcmp(all,"ALL1",4)&&!strncmp(all+4,ret+5,FLASH_PAGE_SIZE-5)&&memchr(all+FLASH_PAGE_SIZE,0,ALL_SIZE-FLASH_PAGE_SIZE)?all+FLASH_PAGE_SIZE:NULL;
}
static const char *list_rows(void){ /* what next and previous walk: the whole one when this song is on it */
    const char *all=whole_rows(); char link[64];
    return all&&track_step(all,vid,TRACK_NEXT,0,link,sizeof link)?all:saved_rows();
}
#define SEED (MODES&4?MODES>>8|1:0) /* 0: not shuffled */
/* the list is over: go on with the album's or playlist's radio, and when that ends with the last song's */
static void radio(void){
    const char *at=(const char*)IN_FLASH(RET_AT),*olak=(const char*)IN_FLASH(ALL_AT)+160;
    if(at[5]!=2||at[6]!=6)return;
    const char *id=at+7; int len=(int)strcspn(id,"\x1f\x1e");
    char seed[64],note[96];
    if(!strncmp(id,"MPRE",4)&&!strncmp(olak,"OLAK5uy_",8))snprintf(seed,sizeof seed,"RDAMPL%.47s",olak);
    else if(!strncmp(id,"VL",2))snprintf(seed,sizeof seed,"RDAMPL%.*s",len-2,id+2);
    else snprintf(seed,sizeof seed,"RDAMVM%.11s",ask);
    int n=snprintf(note,sizeof note,"0\x02\x06%s%s",seed,id+len);
    if(n>=(int)sizeof note)n=sizeof note-1; /* cut the way back, not the name */
    watchdog_hw->scratch[3]=GO_ON_MAGIC; restart("SRC1",note,(unsigned)n);
}
static void step(int how){
    const char *rows=list_rows(); if(!rows)return;
    char link[64]; track_step(rows,vid,how,SEED,link,sizeof link);
    if(link[0])play(link);
}
void stream_next(void){
    if(!is_music){ if(track_next[0])play(track_next); return; }
    play_queued();
    if(MODES&4){step(TRACK_NEXT); step(TRACK_FIRST);} /* shuffled: round again until told to stop */
    if(track_next[0])play(track_next);
    if((MODES&3)==2)step(TRACK_FIRST);
    if(list_rows()!=saved_rows()){radio(); return;} /* that was the whole of it */
    /* the page is over: the next one, if the list goes on */
    const char *rows=saved_rows(),*at=(const char*)IN_FLASH(RET_AT);
    char any[64]; if(!rows||at[4]>='9'||!track_step(rows,vid,TRACK_NEXT,0,any,sizeof any))return; /* not the list this song is on */
    char note[100]; int n=snprintf(note,sizeof note,"%c%s",at[4]+1,at+5);
    if(n<=0||n>=(int)sizeof note)return;
    watchdog_hw->scratch[3]=GO_ON_MAGIC; restart("SRC1",note,(unsigned)n);
}
void stream_prev(void){
    if(!is_music)return;
    step(TRACK_PREV);
    if(MODES&4||(MODES&3)==2)step(TRACK_LAST);
}
void stream_ended(void){
    if(!is_music)return;
    if((MODES&3)==1){ char link[64]; snprintf(link,sizeof link,"https://music.youtube.com/watch?v=%s",vid); play(link); }
    stream_next();
}
const char *stream_mode(int key){
    unsigned m=MODES;
    if(key=='r')m=(m&~3u)|((m&3)+1)%3; else m=((m^4)&0x7f)|time_us_32()<<8; /* a new order each time it is turned on */
    MODES=m;
    if(key=='s')return m&4?"SHUFFLE ON":"SHUFFLE OFF";
    return (m&3)==1?"REPEAT SONG":(m&3)==2?"REPEAT ALL":"REPEAT OFF";
}
void stream_about(int key){
    if(!is_music)return;
    const char *at=(const char*)IN_FLASH(RET_AT),*back=saved_rows()?at+6:""; /* past the page digit and \x02 */
    const char *name=key=='a'?track_title:track_by;
    char note[100]; int n=snprintf(note,sizeof note,"0\x02%c%s\x1f%.24s",key=='a'?7:14,vid,name);
    if(n+strlen(back)+2<sizeof note)n+=snprintf(note+n,sizeof note-n,"\x1e%s",back);
    printf("\033]7777;p\007"); sleep_ms(50);
    restart("SRC1",note,(unsigned)n);
}
static void keep_all(void){ /* inside an album or playlist: all its songs, in the part of the ring the list does not use */
    _Static_assert(8192+ALL_SIZE-FLASH_PAGE_SIZE<=RING,"ring");
    if(ys.mode==YM_INSIDE){ ys.all=(char*)ring+8192; ys.allcap=ALL_SIZE-2*FLASH_PAGE_SIZE; ys.all[0]=0; }
}
static int again(void){ /* the song's album or artist was found: now ask what is inside, with the same name and way back */
    if(resolving!=2||!ys.found)return 0;
    ys.id[ys.idl]=0; char rest[sizeof query]; const char *r=query+2+strcspn(query+2,"\x1f\x1e"); strcpy(rest,r);
    if(snprintf(query,sizeof query,"\x02\x06%s%s",ys.id,rest)>=96)query[2+ys.idl]=0;
    path=yts_path_for(query); yres=0; yts_start(searchrows,LIST_CAP,0,query); keep_all(); return 1;
}
static void save_all(void){
    static unsigned char head[FLASH_PAGE_SIZE]; memset(head,0,sizeof head); memcpy(head,"ALL1",4); strncpy((char*)head+4,query,159); if(ys.olen)memcpy(head+160,ys.olak,ys.olen);
    unsigned n=(ys.alln/FLASH_PAGE_SIZE+1)*FLASH_PAGE_SIZE; memset(ys.all+ys.alln,0,n-ys.alln);
    uint32_t irq=save_and_disable_interrupts();
    flash_range_erase(ALL_AT,ALL_SIZE);
    flash_range_program(ALL_AT,head,sizeof head);
    flash_range_program(ALL_AT+FLASH_PAGE_SIZE,(const unsigned char*)ys.all,n);
    restore_interrupts(irq);
}
static void film_split(void){ /* the answer to a video with headphones: ytp_kept and url hold its picture and its sound, in any order */
    char *other=ytp_kept; ytp_kept=0; unsigned first=ytp_kept_itag; ytp_itag2=ytp_kept_itag=0;
    if(other&&yres!=1&&first==ytp_itag){strcpy(url,other); free(other); other=0; yres=1;} /* a video with no sound of this kind */
    else if(other&&yres==1&&first==ytp_itag){ /* the picture's address goes into url, the sound's into a piece of its own size */
        char *s=malloc(strlen(url)+1); if(s)strcpy(s,url);
        strcpy(url,other); free(other); other=s;
    }
    if(yres==1&&other){
        const char *a=strchr(url+8,'/'),*b=strchr(other+8,'/');
        if(a&&b&&a-url==b-other&&!memcmp(url,other,(size_t)(a-url))){
            memset(tk,0,sizeof tk); tk[0].size=tk[1].size=RING/2; tk[1].ring=ring+RING/2; tk[1].path=b; tk[0].ring=ring; return;
        }
        printf("picture and sound are on two servers\n");
    }
    free(other); sound_stop(); film=0; film_free(); printf("no sound for the headphones\n"); stream_sound();
}
int film_silent(void){return tk[1].off;}
static void film_check(void){ /* headphones paired? then the video's sound is asked for too, and decoded here (film.h) */
    int size; void *speaker,*mem=film_memory(&speaker,&size); if(!mem)return;
    sound_start(speaker,size);
    if(sound_state()==SOUND_NONE){sound_stop(); film_free(); return;} /* none paired; sound_stop() lets go of the memory */
    film=1; ytp_itag2=140; stream_volume(0);
    /* The call gets through while Wi-Fi is quiet, hardly once the video is coming in: wait for the answer (15 s at most) */
    if(sound_state()==SOUND_LOOKING)status("CALLING HEADPHONES");
    while(sound_state()==SOUND_LOOKING){watchdog_update(); check_quit(); sound_poll(); sleep_ms(2);}
}
static void resolve(void){ /* ask /player for the url of the video (it replaces url, then host and path point into it), or /search for a page of the list */
    status(resolving==1?"ASKING YOUTUBE":"SEARCHING"); if(resolving==1)ytp_reset(); start();
    absolute_time_t limit;
    do{
        limit=make_timeout_time_ms(30000);
        while(!yres){
            idle(); loading_keys();
            if(!pcb||time_reached(limit))break;
        }
        drop();
    }while(again()&&(start(),1));
    if(resolving==3)return; /* no answer is fine: the list's own video is played */
    if(resolving==2){ /* the page full, or the answer over: whatever rows came are the page. A later page may be empty: "nothing more" */
        if(!ys.lines&&!qpage)end("nothing found");
        yts_finish(); save_list(); if(ys.all)save_all();
        if(watchdog_hw->scratch[3]==GO_ON_MAGIC){
            watchdog_hw->scratch[3]=0;
            char link[64]; track_step(ys.out,"",TRACK_FIRST,0,link,sizeof link);
            if(link[0])play(link);
            stream_grid();
        }
        resolving=0; return; /* the grid, here */
    }
    if(film)film_split();
    if(yres!=1)end(yres<0?"YouTube said no":"no answer from YouTube");
    resolving=0; split(); printf("address found\n");
}
static void remember(void){ /* this video's words and the next one's link, from the saved list */
    const char *at=(const char*)IN_FLASH(RET_AT),*rows=at+FLASH_PAGE_SIZE; char len[12];
    if(!memcmp(at,"RET2",4)&&memchr(rows,0,FLASH_SECTOR_SIZE-FLASH_PAGE_SIZE))
        track_find(rows,vid,track_title,sizeof track_title,track_by,sizeof track_by,len,sizeof len,track_next,sizeof track_next);
    const char *all=whole_rows(); char any[64];
    if(all&&track_step(all,vid,TRACK_NEXT,0,any,sizeof any))
        track_find(all,vid,track_title,sizeof track_title,track_by,sizeof track_by,len,sizeof len,track_next,sizeof track_next);
    const char *q=(const char*)IN_FLASH(QUE_AT),*end=!memcmp(q,"QUE1",4)?memchr(q+4,'\n',FLASH_PAGE_SIZE-4):NULL;
    if(!track_title[0]&&end&&end-q>15&&!memcmp(end-11,vid,11)){
        static char row[200]; unsigned n=(unsigned)(end+1-(q+4)); if(n>=sizeof row)return;
        memcpy(row,q+4,n); row[n]=0;
        track_find(row,vid,track_title,sizeof track_title,track_by,sizeof track_by,len,sizeof len,track_next,sizeof track_next);
        track_copy(track_next,sizeof track_next,end+1,end+1+strnlen(end+1,63)); queued_now=1;
    }
}
static int from_inside(void){ /* the song is on an album's or a playlist's list: those point at video uploads */
    const char *all=whole_rows(); char any[64];
    return all&&track_step(all,vid,TRACK_NEXT,0,any,sizeof any);
}
static void song_version(void){ /* ask for the song itself by name. `vid` stays: next and previous find the list's by it */
    if(!track_title[0])return;
    snprintf(query,sizeof query,"\x02%s %.*s",track_title,(int)strcspn(track_by,",&"),track_by);
    resolving=3; strcpy(host,"music.youtube.com"); path=yts_path_for(query); yres=0; lookup();
    yts_start(searchrows,1200,0,query); resolve(); yts_finish();
    track_song(searchrows,vid,track_title,track_by,ask); printf("song %s for %s\n",ask,vid);
    if(!song_on&&memcmp(ask,vid,11))printf("\033]7777;alt;https://music.youtube.com/watch?v=%s\007",ask); /* the computer was told the upload: the sound too */
    resolving=1; strcpy(host,yth_host); path=ytp_path; yres=0;
}
int stream_asks(void){ /* the note has no words, or words to correct: the search box */
    const char *at=(const char*)IN_FLASH(URL_AT);
    return !memcmp(at,"SRC1",4)&&(at[4]=='?'||!at[5]||((at[5]==2||at[5]==3)&&!at[6]));
}
static void ask_words(int from_list){ /* typed while the Wi-Fi joins */
    unsigned music=query[0]==2,mark=query[0]==2||query[0]==3; char *words=query+mark; int link=-99,changed=1;
    lcd_bar(0,1,0);
    for(;;){
        cyw43_arch_poll();
        int now=cyw43_tcpip_link_status(&cyw43_state,CYW43_ITF_STA);
        if(changed||now!=link){link=now; box_draw(query[0]==3?2:music,words,link==CYW43_LINK_UP);}
        int k=box_key(words,95-mark,&changed);
        if(k<0){if(from_list)stream_grid(); back_to_os();}
        if(k>0&&*words)break;
        sleep_ms(1);
    }
    lcd_bar(0,1,0);
}
#pragma GCC push_options
#pragma GCC optimize ("Os")
/* The grid of videos or music. Pictures come over one connection, kept open (nearly all are on i.ytimg.com), one by one into the empty ring. */
static int up;
static err_t pic_up(void *a,struct altcp_pcb *c,err_t e){up=1; return ERR_OK;}
static unsigned picture(const char *from,const char *at){ /* into ring[0..]; its size, 0 = not this time */
    pics=1; if(pcb&&strcmp(host,from))drop();
    for(int i=0;i<2;i++){ /* the server may have closed the kept connection: once more on a new one */
        absolute_time_t limit=make_timeout_time_ms(4000);
        if(!pcb){
            strcpy(host,from); lookup(); up=0;
            if(!(pcb=altcp_tls_new(cfg,IPADDR_TYPE_V4)))break;
            mbedtls_ssl_set_hostname(altcp_tls_context(pcb),host);
            altcp_recv(pcb,received); altcp_err(pcb,broken);
            if(altcp_connect(pcb,&ip,443,pic_up)){drop(); break;}
            while(!up&&pcb&&!time_reached(limit))idle();
            if(!up){drop(); continue;}
        }
        rd=wr=acked=got=total=hlen=0; body=over=0;
        char req[256]; int n=snprintf(req,sizeof req,"GET %s HTTP/1.1\r\nHost: %s\r\n\r\n",at,host);
        if(!altcp_write(pcb,req,n,TCP_WRITE_FLAG_COPY)&&!altcp_output(pcb))
            while(pcb&&!over&&!(body&&got>=total)&&total<=RING&&!time_reached(limit))idle();
        if(body&&got>=total&&total<=RING){if(pcb)altcp_recved(pcb,got); pics=0; return got;}
        drop(); if(over)break;
    }
    pics=0; return 0;
}
static void search_page(void){ /* one page of the list, saved in flash */
    drop(); strcpy(host,query[0]==2?"music.youtube.com":yth_host); path=yts_path_for(query); resolving=2; yres=0; lookup();
    yts_start(searchrows,LIST_CAP,qpage,query); keep_all(); resolve();
}
static int page_kept(void){ /* this page was saved beside the last one: no new search */
    const char *t=saved_rows();
    while(t&&(t=strchr(t,1))&&t[1]!='0'+qpage)t++;
    if(!t)return 0;
    unsigned n=(unsigned)strcspn(t+2,"\1"); memcpy(searchrows,t+2,n); searchrows[n]=0;
    ys.out=searchrows; save_list(); return 1;
}
/* Music. Its query is \x02 and more (ytsearch.h); the way back is all the queries before it, each after a \x1e. */
static void music_go(void){ /* the list of the query, or if that fails the one on screen again */
    qpage=0; gridded=0; grid_wait(0); status("SEARCHING"); search_page();
}
static void music_into(int kind,const char *id,int idn,const char *name){ /* \x06 inside an album, artist or playlist; \x07 / \x0e the album / artist of a song */
    char next[96]; const char *back=query+1;
    int n=snprintf(next,sizeof next,"\x02%c%.*s\x1f%.24s\x1e",kind,idn,id,name);
    if(n+strlen(back)>=sizeof next){const char *root=strrchr(back,30); if(root)back=root+1;} /* too long a way back: straight to the words */
    snprintf(next+n,sizeof next-n,"%s",back); strcpy(query,next); music_go();
}
static void music_kind(int kind){ /* the same words as songs (0), albums, artists or playlists */
    char next[sizeof query],mark[2]={kind,0}; const char *s=strrchr(query,30); s=s?s+1:query+1; s+=*s>=3&&*s<=5;
    snprintf(next,sizeof next,"\x02%s%s",mark,s); strcpy(query,next); music_go();
}
static int enqueue(const char *row,int front){ /* a row of the list, at the end or the front of the queue; how many wait, -1: full */
    char *page=(char*)ring,*to=page+FLASH_PAGE_SIZE; const char *q=queue(); unsigned len=(unsigned)strcspn(row,"\n\1");
    memset(page,0,FLASH_SECTOR_SIZE); memcpy(page,"QUE1",4);
    if(q&&memchr(q+FLASH_PAGE_SIZE,0,LIST_CAP))memcpy(page,q,FLASH_SECTOR_SIZE);
    unsigned old=(unsigned)strlen(to); if(old+len+2>LIST_CAP)return -1;
    if(front)memmove(to+len+1,to,old);
    char *at=front?to:to+old; memcpy(at,row,len); at[len]='\n';
    uint32_t irq=save_and_disable_interrupts();
    flash_range_erase(QUE_AT,FLASH_SECTOR_SIZE); flash_range_program(QUE_AT,ring,FLASH_SECTOR_SIZE);
    restore_interrupts(irq);
    int n=0; for(const char *s=to;(s=strchr(s,'\n'));s++)n++;
    return n;
}
static int music_key(int c,const char *rows,int sel){ /* 1: another list is saved now */
    char link[200],words[108],by[30],note[40]; const char *back=strchr(query,30);
    if(back&&(c=='b'||c==27||c==8||c==127)){memmove(query+1,back+1,strlen(back)); music_go(); return 1;}
    if(c=='q'||c==27||c==3){printf("\033]7777;stop\007"); sleep_ms(50); return 0;} /* it may play on under the list */
    if(c=='s'||c=='a'||c=='r'||c=='t'){music_kind(c=='a'?3:c=='r'?4:c=='t'?5:0); return 1;}
    if((c!='o'&&c!='i'&&c!='e'&&c!='w'&&c!='\r')||!grid_link(rows,sel,link,sizeof link))return 0;
    grid_words(rows,sel,words,by);
    if(link[0]=='b'){ if(c!='\r')return 0; music_into(6,link+2,(int)strcspn(link+2," "),words); return 1; }
    if(c=='o'||c=='i'){const char *id=strstr(link,"v="); if(!id)return 0; music_into(c=='o'?7:14,id+2,11,c=='o'?words:by); return 1;}
    if(c=='\r')return 0;
    while(sel--)rows=strchr(rows,'\n')+1;
    int n=enqueue(rows,c=='w'); snprintf(note,sizeof note,n<0?"queue is full":"queued: %d waiting",n); grid_say(note); return 0;
}
static int key(void){ /* one key; arrows come back as 'h' 'j' 'k' 'l', Esc as 27 */
    int c=getchar_timeout_us(0); if(c!=27)return c;
    int d=getchar_timeout_us(20000); if(d<0)return 27;
    if(d!='['&&d!='O')return -1;
    do d=getchar_timeout_us(2000); while(d>=0&&(d<0x40||d>0x7E));
    return d=='A'?'k':d=='B'?'j':d=='C'?'l':d=='D'?'h':-1;
}
static int kb_skip; /* a key came over USB while the Bluetooth keyboard slept: it is not needed */
static absolute_time_t hush;
static int woke(int *c){ /* a grid that waits for the keyboard: 1 = use it now. A key that woke the keyboard chooses nothing */
    if(!kb_asleep()){hush=make_timeout_time_ms(300); *c=-1; return 1;}
    return *c>=0?(kb_skip=1):0;
}
static void browse(void){ /* until a video or a song is chosen: then url, host and path are ready to ask for it */
    for(;;){
        gridded=1;
        const char *rows=saved_rows();
        int n=rows?grid_draw(rows,qpage):0,sel=0,next=0,pick=-1,step=0,other=0,asleep=kb_asleep()&&!kb_skip;
        if(!n){ if(!qpage)end("nothing found"); qpage--; status("NOTHING MORE"); search_page(); continue; }
        stream_reconnects=0;
        if(asleep)wait_say("KEYBOARD IS OFF","OR ASLEEP"); else grid_wake(rows,qpage);
        while(pick<0&&!step&&!other){
            cyw43_arch_poll();
            int c=key(),to=sel;
            if(asleep){if(woke(&c)){asleep=0; grid_wake(rows,qpage);}}
            else if(!time_reached(hush))c=-1;
            if(c=='\n')c='\r';
            if(query[0]==2&&c>=0&&(other=music_key(c,rows,sel)))break;
            if(c=='q'||c==27||c==3)back_to_os();
            else if(c=='/')stream_search();
            else if(c=='n'&&n==9&&qpage<9)step=1;
            else if(c=='p'&&qpage)step=-1;
            else if(c>='1'&&c<'1'+n)pick=to=c-'1';
            else if(c=='\r')pick=sel;
            else if(c=='h'&&sel)to=sel-1;
            else if(c=='l'&&sel+1<n)to=sel+1;
            else if(c=='k'&&sel>=3)to=sel-3;
            else if(c=='j'&&sel+3<n)to=sel+3;
            if(to!=sel){grid_mark(rows,sel,to,qpage); sel=to;}
            if(c<0&&pick<0){ /* no key waiting: the next picture */
                if(next<n){
                    char link[200],at[180]=""; const char *id,*from="i.ytimg.com"; unsigned len;
                    if(!grid_link(rows,next,link,sizeof link))link[0]=0;
                    id=link[0]=='b'?strchr(link,' '):strstr(link,"v="); /* " iVIDEO" of a playlist: like "v=VIDEO" */
                    if(id&&link[0]=='b'&&id[1]!='i'){ /* a cover: as wide as the others, cut to the cell's shape, never progressive */
                        from=id[1]=='l'?"lh3.googleusercontent.com":"yt3.googleusercontent.com"; snprintf(at,sizeof at,"/%s=w120-h68-p-l80-rj",id+2);
                    }else if(id)snprintf(at,sizeof at,"/vi/%.11s/default.jpg",id+2);
                    if(at[0]&&(len=picture(from,at)))grid_pic(next,ring,len);
                    next++;
                }else if(cyw43_tcpip_link_status(&cyw43_state,CYW43_ITF_STA)!=CYW43_LINK_UP){rejoin(); sleep_ms(1000);}
                else{if(asleep)keyboard_call(); sleep_ms(2);}
            }
        }
        if(other)continue;
        if(step){qpage+=step; if(!page_kept()){grid_wait(0); status("SEARCHING"); search_page();} continue;}
        static char link[64];
        if(query[0]==2&&music_key('\r',rows,pick))continue; /* an album, artist or playlist opens */
        if(!grid_link(rows,pick,link,sizeof link)||!strstr(link,"v="))continue;
        const char *id=strstr(link,"v=")+2;
        if(!song_on)printf("\033]7777;snd;%s\007",link); /* the computer's sound */
        memcpy(vid,id,11); memcpy(ask,id,11); strcpy(url,link); remember();
        if((is_music=query[0]==2)){low_power(); cyw43_wifi_pm(&cyw43_state,CYW43_PERFORMANCE_PM);}
        load_start(track_title,pick); load_step(LCD_W/8);
        load_step(LCD_W*3/8); drop();
        rd=wr=acked=got=total=0; over=0;
        strcpy(host,yth_host); path=ytp_path; resolving=1; yres=0; gridded=0; return;
    }
}
void stream_grid(void){
    const char *at=(const char*)IN_FLASH(RET_AT);
    if(!saved_rows())return;
    char note[sizeof query+1]; int n=snprintf(note,sizeof note,"%c%.95s",at[4],at+5);
    restart("GRD1",note,(unsigned)n);
}
#pragma GCC pop_options
#include "pins.h"
static void song_check(void){ /* headphones paired? then the sound alone is asked for, and decoded here */
    int size; void *mem=song_speaker(&size); sound_start(mem,size);
    song_on=sound_state()!=SOUND_NONE; if(song_on){ytp_itag=140; stream_volume(0);}
}
static void cover_fetch(void){
    int was=resolving; resolving=0; drop();
    char at[40]; snprintf(at,sizeof at,"/vi/%.11s/default.jpg",ask);
    unsigned n=picture("i.ytimg.com",at); song_cover(ring,n);
    drop(); rd=wr=acked=got=total=0; over=0;
    resolving=was; strcpy(host,yth_host); path=ytp_path;
}
static void open_address(void){ /* from what is wanted to its first byte */
    if(resolving==1&&is_music&&!song_on)song_check();
    if(resolving==1&&!is_music)film_check();
    if(resolving==1&&is_music&&from_inside())song_version();
    if(resolving==1&&song_on)cover_fetch();
    if(resolving==1){lookup(); resolve(); if(loading_screen())load_step(LCD_W*3/4); status("FINDING VIDEO"); lookup();}
    start();
    status(song_on?"LOADING":"LOADING VIDEO");
    while(!(turns_on?tk[0].total:body)){watchdog_update(); stream_poll(); loading_keys(); if(HERE)sound_poll();} /* the handshake needs the most memory: do it before the decoder */
    if(loading_screen())load_step(LCD_W);
}
int stream_song_move(int how){
    int kind=setjmp(hop);
    if(!kind){
        hopping=1; if(how>0)stream_next(); else if(how<0)stream_prev(); else stream_ended();
        hopping=0; return 0;
    }
    if(kind==2){ /* the next page or the radio: its search, then resolve() plays the first song and comes back here */
        drop(); rd=wr=acked=got=total=0; over=0; gridded=0; qpage=hop_to[0]-'0'; snprintf(query,sizeof query,"%s",hop_to+1);
        search_page(); hopping=0; return 0;
    }
    hopping=0;
    const char *id=strstr(hop_to,"v="); if(!id||strlen(id+2)<11)end("bad address");
    drop(); rd=wr=acked=got=total=0; over=0; tries=0;
    memcpy(vid,id+2,11); memcpy(ask,id+2,11); snprintf(url,sizeof url,"%s",hop_to);
    track_title[0]=track_by[0]=track_next[0]=0; queued_now=0; remember();
    resolving=1; yres=0; strcpy(host,yth_host); path=ytp_path;
    status("LOADING"); open_address(); return 1;
}
void stream_open(void){
    const char *saved=(const char*)IN_FLASH(URL_AT)+4;
    const unsigned char *net=IN_FLASH(NET_AT_OFF);
    char ssid[33]={0},pass[65]={0};
    uint32_t magic; memcpy(&magic,net,4);
    if(magic!=0x3154454e)end("no Wi-Fi saved by picoos");
    memcpy(ssid,net+12,32); memcpy(pass,net+12+33,64);
    int searching=!memcmp(IN_FLASH(URL_AT),"SRC1",4),asks=stream_asks(),from_list=0;
    int grid_only=!memcmp(IN_FLASH(URL_AT),"GRD1",4); /* back from a video: the list that is saved, no new search */
    if(grid_only){qpage=saved[0]-'0'; snprintf(query,sizeof query,"%s",saved+1); url[0]=0; gridded=1;}
    else if(searching){ /* "SRC1", the page digit, the words */
        if(strnlen(saved+1,sizeof query)>=sizeof query)end("no words");
        qpage=asks?0:saved[0]-'0'; from_list=saved[0]=='1'; strcpy(query,saved+1); url[0]=0;
    }else if(memcmp(IN_FLASH(URL_AT),"URL1",4)||strnlen(saved,sizeof url)>=sizeof url)end("no address");
    else strcpy(url,saved);
    uint32_t irq=save_and_disable_interrupts(); flash_range_erase(URL_AT,FLASH_SECTOR_SIZE); restore_interrupts(irq); /* one try per `yt` */
    if(searching&&query[0]==3){ pins_run(ssid,pass); }
    static const char watch[]="https://www.youtube.com/watch?v=",song[]="https://music.youtube.com/watch?v="; /* no address yet: ask YouTube for it, here */
    if(grid_only){}
    else if(searching){resolving=2; strcpy(host,query[0]==2?"music.youtube.com":yth_host); path=yts_path_for(query);}
    else if(!strncmp(url,watch,sizeof watch-1)||(is_music=!strncmp(url,song,sizeof song-1))){
        const char *id=url+(is_music?sizeof song:sizeof watch)-1;
        if(strnlen(id,12)<11)end("bad address");
        memcpy(vid,id,11); memcpy(ask,id,11); resolving=1; remember();
        strcpy(host,yth_host); path=ytp_path;
    }else split();
    if(is_music)low_power();
    /* the screen of what is coming shows at once, before anything is waited for */
    int go_on=watchdog_hw->scratch[3]==GO_ON_MAGIC;
    if(!asks){
        if(grid_only)grid_wait(saved_rows()); else if(!searching||go_on)load_start(track_title,-1); else grid_wait(0);
        status("JOINING WI-FI");
    }
    if(!searching&&!grid_only){ /* a video: let the Mac open USB first (its sound), no longer than it takes */
        for(int i=0;i<250&&!stdio_usb_connected();i++){ if(i==80&&!tud_mounted())break; sleep_ms(10); } /* no computer there after 0.8 s: nobody to wait for */
        sleep_ms(100);
    }
    if(!pico_radio_on())end("radio");
    if(asks)grid_wait(0);
    keyboard_on(); if(!asks)status("JOINING WI-FI");
    int started=asks&&!wifi_fast_join(ssid,pass);
    if(asks){ask_words(from_list); grid_wait(0); status("JOINING WI-FI");}
    printf("joining %s\n",ssid);
    uint32_t join_from=to_ms_since_boot(get_absolute_time());
    int bad=1; /* right after the reboot the router may still hold the old link: a failed join is tried again */
    for(int i=0;i<4&&bad;i++){
        bad=join(ssid,pass,15000,started&&!i);
        if(bad)sleep_ms(1000);
    }
    if(bad)end("Wi-Fi");
    printf("wifi up in %u ms\n",(unsigned)(to_ms_since_boot(get_absolute_time())-join_from));
    cyw43_wifi_pm(&cyw43_state,is_music?CYW43_PERFORMANCE_PM:CYW43_NONE_PM); /* the radio sleeps between a song's few bytes */ status("FINDING VIDEO");

    cfg=altcp_tls_create_config_client((const u8_t*)root_ca,sizeof root_ca);
    if(!cfg)end("TLS setup");
    int show=grid_only||(resolving==2&&watchdog_hw->scratch[3]!=GO_ON_MAGIC);
    if(!grid_only){
        lookup();
        if(resolving==2){gridded=show; yts_start(searchrows,LIST_CAP,qpage,query); keep_all(); resolve();}
    }
    if(show)browse();
    open_address();
}

#include "mbedtls/platform_time.h"
#include "pico/rand.h"
/* where the library gets every random number from */
psa_status_t mbedtls_psa_external_get_random(mbedtls_psa_external_random_context_t *ctx,uint8_t *out,size_t size,size_t *n){
    (void)ctx;
    for(size_t i=0;i<size;i+=8){uint64_t r=get_rand_64(); memcpy(out+i,&r,size-i<8?size-i:8);}
    *n=size;
    return PSA_SUCCESS;
}
mbedtls_ms_time_t mbedtls_ms_time(void){return to_ms_since_boot(get_absolute_time());} /* only used to age sessions */
