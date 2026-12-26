/* A video: core 0 fetches it, turns pictures into colour pixels and feeds the screen; core 1 decodes H.264. It borrows the
 * memory of picoos's words, scripts, find and ssh for the decoder. Its sound goes to the headphones `bt sound` saved
 * (film.h, turns.h), else a computer on the USB cable plays it. Part of play.c. */
/* Decoded pictures wait here for the screen, in the order shown, inside the decoder's own picture buffers (no copies). */
typedef struct{const uint8_t *y,*uv; int ys,uvs,w,h; unsigned due;} pic_t;
static pic_t q[4]; static volatile unsigned qr,qw; /* core 0 reads, core 1 writes */
static volatile int srow; /* rows of q[qr] the screen has taken */
/* A video's sound on the headphones (film.h). The sound is the clock: a picture is due when its moment is heard. */
static int phones; /* headphones are saved */
static int small_sound=1; /* ask for the HE-AAC file (itag 139); off once it has failed here */
static volatile int film; static int film_run; /* its sound is made here; both play, else both wait for a picture and some sound */
static void idle1(void){ if(!film||!film_work())doze(); } /* core 1 with nothing to do: it helps with the sound */
static void push(const pic_t *p){
    while(qw-qr==4)idle1();
    q[qw&3]=*p; barrier(); qw++; wake();
}
/* The decoder is about to write macroblock row `row` of the picture at `base`. If that memory still has a picture to
   show, it stays behind the screen: this saves a fifth picture buffer (55 KB) and nothing tears. */
void app_row(const UWORD8 *base,int row){
    for(unsigned i=qr;i!=qw;){
        if((unsigned)(q[i&3].y-base)>=16||(i==qr&&srow>=(row+1)*16)){i++; continue;}
        idle1(); if((int)(qr-i)>0)i=qr;
    }
}
static unsigned seen; /* pictures so far, in the order shown */ static volatile int lag; /* ms the last picture was shown after its time */
static int isb; static pic_t held; /* a B picture (nothing is built from it) shows at once; the others after the B's that follow them */
int app_frame(const UWORD8 *y,const UWORD8 *uv,int ys,int uvs,int w,int h){
    pic_t p={y,uv,ys,uvs,w,h,0};
    if(isb){p.due=seen++; push(&p);} else held=p;
    return 1;
}
static void show_held(void){if(held.y){held.due=seen++; push(&held); held.y=0;}}

/* The decoder's memory: its pictures are ours, the rest is the borrowed piece of picoos, given back at once with core 1. */
static unsigned char *pool; static size_t pool_left;
static volatile int broke; /* core 1: 1 out of memory, 2 no decoder */
static void stop_here(int why){broke=why; wake(); for(;;)doze();}
static void *al(void *c,WORD32 a,WORD32 n){
    (void)c;
    if(a==256&&n<=PICTURES)return pictures; /* the decoder's pictures, whatever their number (2 for 1 reference frame, up to 4) */
    size_t need=((size_t)n+15)&~(size_t)15;
    if(pool_left>=need){ void *p=pool; pool+=need; pool_left-=need; return p; }
#ifdef HOSTLOG
    fprintf(stderr,"al %d align %d, left %zu\n",(int)n,(int)a,pool_left);
#endif
    stop_here(1); return NULL;
}
static void fr(void *c,void *p){(void)c;(void)p;}

static unsigned len,skipped,errs; static int fresh,left_out; static iv_obj_t *dec;
static void emit(void){
    if(!len)return;
    int type=nal[4]&31; isb=type==1&&!(nal[4]&0x60);
    if((type==1||type==5)&&!isb)show_held();
    ivd_video_decode_ip_t di={0}; ivd_video_decode_op_t dp={0};
    di.u4_size=sizeof di; dp.u4_size=sizeof dp; di.e_cmd=IVD_CMD_VIDEO_DECODE; di.pv_stream_buffer=nal; di.u4_num_Bytes=len;
    static unsigned char dummy[4];
    di.s_out_buffer.u4_num_bufs=3;
    for(int i=0;i<3;i++){di.s_out_buffer.pu1_bufs[i]=dummy; di.s_out_buffer.u4_min_out_buf_size[i]=i?18432:73728;}
    if(ih264d_api_function(dec,&di,&dp))errs++;
    len=0;
}
static int nal_put(const void *src,unsigned n){
    const unsigned char *s=src;
    if(s==start4){fresh=1; return 1;}
    if(fresh){
        fresh=0;
        left_out=(s[0]&31)==1&&!(s[0]&0x60)&&lag>(int)(frame_us/1000); /* too late: leave out one B picture, then see again */
        if(left_out){emit(); seen++; skipped++; lag=0;} else{emit(); memcpy(nal,start4,4); len=4;}
    }
    if(left_out)return 1;
    if(len+n>NAL_MAX){len=0; left_out=1; seen++; return 1;} /* a picture too big: a glitch until the next whole one */
    memcpy(nal+len,s,n); len+=n; return 1;
}
static volatile int ended; static int jumped; /* core 1 starts in the middle of the file: give it the parameter sets first */
static void decode(void){
    ih264d_create_ip_t ci={0}; ih264d_create_op_t co={0};
    ci.s_ivd_create_ip_t.u4_size=sizeof ci; ci.s_ivd_create_ip_t.e_cmd=IVD_CMD_CREATE;
    ci.s_ivd_create_ip_t.e_output_format=IV_YUV_420P; ci.s_ivd_create_ip_t.pf_aligned_alloc=al; ci.s_ivd_create_ip_t.pf_aligned_free=fr;
    co.s_ivd_create_op_t.u4_size=sizeof co;
    if(ih264d_api_function(0,&ci,&co))stop_here(2);
    iv_obj_t *h=co.s_ivd_create_op_t.pv_handle; h->pv_fxns=(void*)ih264d_api_function; h->u4_size=sizeof(iv_obj_t); dec=h;
    ih264d_ctl_set_num_cores_ip_t ni={sizeof ni,IVD_CMD_VIDEO_CTL,(IVD_CONTROL_API_COMMAND_TYPE_T)IH264D_CMD_CTL_SET_NUM_CORES,1}; ih264d_ctl_set_num_cores_op_t no={sizeof no}; ih264d_api_function(h,&ni,&no);
    /* out in the order decoded, which needs 2 buffers less; app_frame puts them in the order shown */
    ivd_ctl_set_config_ip_t si={0}; ivd_ctl_set_config_op_t so={0}; si.u4_size=sizeof si; so.u4_size=sizeof so;
    si.e_cmd=IVD_CMD_VIDEO_CTL; si.e_sub_cmd=IVD_CMD_CTL_SETPARAMS; si.e_vid_dec_mode=IVD_DECODE_FRAME; si.e_frm_skip_mode=IVD_SKIP_NONE; si.e_frm_out_mode=IVD_DECODE_FRAME_OUT;
    ih264d_api_function(dec,&si,&so);
    if(jumped)replay_sets();
    demux();
    emit(); show_held();
    barrier(); ended=1; wake();
    for(;;)idle1();
}
/* core 1 from byte `byte` of the file; `ms` is the moment that byte holds */
static void start_at(unsigned byte,unsigned ms){
    os->core1_stop();
    size_t lent=0; void *more=os->lend(&lent);
    pool=(unsigned char *)more+VIDEO_RING; pool_left=lent>VIDEO_RING?lent-VIDEO_RING:0;
    qr=qw=0; srow=0; held.y=0; len=0; fresh=left_out=0; ended=0; broke=0; lag=0; skipped=errs=0;
    jumped=byte!=0; fpos=byte; seen=(unsigned)(ms*1000ull/frame_us);
    open_from(byte);
    if(two){turns_again(); tk[0].got=byte;}
    if(film){film_run=0; sound_play(0); sound_drop(); film_seek(ms);}
    pump(); /* the first handshake before core 1 runs: nothing else needs the processor then */
    os->core1_start(decode,stack1,sizeof stack1);
}

static int dw=LCD_W,dh=LCD_W*9/16,px0,py0; /* the picture on the screen: the video's own shape, as big as fits it */
static int hinted,osd_on,dirty,want_pause,frozen,cover,stalled;
static int16_t ty[256],tv_r[256],tv_g[256],tu_g[256],tu_b[256]; static uint16_t xs[LCD_W];
static const uint8_t *fy,*fuv; static int fys,fuvs,fw,fh; static unsigned fdue; /* the one on the screen */
static unsigned t0; static int started; static unsigned lastsec; static unsigned osd_until;
static char now_text[12],len_text[12]; static int bar_w;
static inline int c8(int v){return v<0?0:v>255?255:v;}
static int in_zone(int sy){ return sy>=(cover?LCD_H-64:LCD_H-32)||(!cover&&sy<30&&title[0]); }
/* one screen row, pixels x0..x0+w-1: darkened under the controls, then the controls */
static void __attribute__((noinline)) overlay(uint16_t *o,int sy,int x0,int w){
    if(!osd_on||!in_zone(sy))return;
    for(int i=0;i<w;i++)o[i]=__builtin_bswap16((uint16_t)((__builtin_bswap16(o[i])>>2)&0x39E7));
    if(cover){put_text(o,sy,x0,w,8,LCD_H-58,title,UI_INK); put_text(o,sy,x0,w,8,LCD_H-46,by,UI_GREY);}
    else{put_text(o,sy,x0,w,8,6,title,UI_INK); put_text(o,sy,x0,w,8,18,by,UI_GREY);}
    put_rect(o,sy,x0,w,8,LCD_H-18,LCD_W-16,3,UI_GREY); put_rect(o,sy,x0,w,8,LCD_H-18,bar_w,3,UI_INK);
    if(sy>=LCD_H-9){
        char b[54]; play_bar(b,now_text,len_text,msg,next_link[0]?"n next  / search  b back  q quit":"n next  / search  b back  q quit"+8);
        put_rect(o,sy,x0,w,0,sy,LCD_W,1,UI_INK); put_text(o,sy,x0,w,1,LCD_H-8,b,UI_PAPER);
    }
}
static void show(void){
    os->window(px0,py0,dw,dh);
    for(int y=0,b=0;y<dh;y+=2,b^=1){
        if(film&&y%32==0)os->sound_poll(); /* the radio is asked every few ms */
        uint16_t *o=line[b];
        for(int k=0;k<2;k++){
            int sy=(y+k)*fh/dh; const uint8_t *py=fy+sy*fys,*puv=fuv+(sy>>1)*fuvs;
            for(int x=0;x<dw;x++){
                int sx=xs[x],l=ty[py[sx]],u=puv[sx&~1],v=puv[sx|1];
                int r=c8((l+tv_r[v])>>6),g=c8((l+tv_g[v]+tu_g[u])>>6),bl=c8((l+tu_b[u])>>6);
                *o++=__builtin_bswap16((uint16_t)((r>>3)<<11|(g>>2)<<5|bl>>3));
            }
            overlay(o-dw,py0+y+k,px0,dw);
        }
        if(!frozen){srow=(y+2)*fh/dh&~1; wake();} /* the decoder may write over these rows now */
        os->pixels((const uint8_t *)line[b],dw*2*2); /* waits for the one before, and goes on while this one is sent */
    }
    os->pixels(NULL,0);
}
static void paint_sides(void){ /* the controls' rows where there is no picture */
    for(int sy=0;sy<LCD_H;sy++){
        if(!in_zone(sy))continue;
        uint16_t *o=line[0]; memset(o,0,LCD_W*2); overlay(o,sy,0,LCD_W);
        if(sy<py0||sy>=py0+dh)os->blit(0,sy,LCD_W,1,(const uint8_t *)o);
        else if(px0){
            os->blit(0,sy,px0,1,(const uint8_t *)o);
            os->blit(px0+dw,sy,LCD_W-px0-dw,1,(const uint8_t *)(o+px0+dw));
        }
    }
}
static void redraw(void){ if(frozen)show(); paint_sides(); dirty=0; } /* a picture is only ours while `frozen` */
static unsigned shown_ms(void){return (unsigned)(fdue*(uint64_t)frame_us/1000);}
static void osd_update(unsigned ms){ /* the time, the length and the bar */
    lastsec=ms/1000; dirty=1; clock_text(now_text,ms/1000);
    len_text[0]=0; bar_w=0;
    if(totalms){clock_text(len_text,totalms/1000); bar_w=ms>=totalms?LCD_W-16:(int)((long long)ms*(LCD_W-16)/totalms);}
}
static void osd_open(void){ osd_on=1; osd_until=os->millis()+3000; osd_update(shown_ms()); }
static void clock_line(void){ /* once per picture: the controls hide when their time is up */
    if(!hinted){hinted=1; osd_open(); return;}
    if(!osd_on)return;
    if((int)(os->millis()-osd_until)>0){osd_on=0; dirty=1; return;}
    if(shown_ms()/1000!=lastsec)osd_update(shown_ms());
}
static void seek(int by){
    if(!segs||!started)return;
    int at=(int)shown_ms()+by; if(at<0)at=0;
    unsigned i=seg_at(at);
    osd_open(); osd_update(segms[i]); status("jumping..."); stalled=1;
    os->core1_stop(); t0=0; start_at(segoff[i],segms[i]);
}
static int sound; /* what the computer said about its sound: 1 asked, 2 it is loading, 3 start */
static char sound_link[64];
static void sound_say(const char *how){ if(film)return; char b[96]; snprintf(b,sizeof b,"\033]7777;%s;%s\007",how,sound_link); tell(b); }
static void keys(void){ /* space pauses; left and right (h l) jump 10 s, down and up (j k) 60 s; q stops */
    int c=key(),by_=0;
    if(!c)return;
    if(c==FROM_COMPUTER+99){ sound_say("alt"); return; } /* the computer has just connected */
    if(c==FROM_COMPUTER+98){ sound=2; return; }
    if(c==FROM_COMPUTER+97){ sound=3; return; }
    if(c=='@'){ /* "@seconds": the computer played on; the picture goes where the sound is */
        int to=0; for(int d;(d=os->read_byte(100))>='0'&&d<='9';)to=to*10+d-'0';
        seek(to*1000-(int)shown_ms()); return;
    }
    if(!osd_on&&c!='q'&&started)osd_open(); /* any key shows the controls again */
    if(c=='+')c='=';
    if(c=='q'||c==3)act=A_QUIT;
    else if(c=='b'||c==27)act=A_BACK;
    else if(c=='/')act=A_SEARCH;
    else if(c=='n'&&next_link[0])act=A_NEXT;
    else if(c=='p'&&is_music)act=A_PREV;
    else if((c=='-'||c=='=')&&film){
        int vol=mode.volume+(c=='-'?-1:1); mode.volume=(unsigned char)(vol<0?0:vol>10?10:vol); sound_volume(mode.volume*10);
        static char said[16]; snprintf(said,sizeof said,"volume %d",mode.volume*10); status(said); osd_open(); }
    else if(c=='-'||c=='='){ char b[20]; snprintf(b,sizeof b,"\033]7777;v;%c\007",c=='-'?'-':'+'); tell(b); }
    else if(c==' ')want_pause=1; /* paused once a picture is held, so it can be drawn again */
    else if(c=='h')by_=-10000; else if(c=='l')by_=10000; else if(c=='j')by_=-60000; else if(c=='k')by_=60000;
    if(by_)seek(by_);
}
static void film_lose(const char *why){ /* the picture goes on alone; a computer on the cable may play the sound */
    film=film_run=0; tk[1].off=1; sound_play(0); status(why); sound_say("snd"); if(started)osd_open();
}
static void film_tick(int spare){ /* everywhere core 0 waits. spare: ms until the next picture is due */
    if(!film)return;
    os->sound_poll();
    if(fm.broken||tk[1].off)small_sound=0; /* the small file failed: from the next video (or this one again) the other one */
    if(fm.broken){film_lose("no sound: cannot decode it"); return;}
    if(tk[1].off){film_lose("no sound: YouTube refused"); return;}
    if(sound_state()!=SOUND_READY){film_lose("no sound: headphones gone"); return;}
    if(spare>10)film_step();
    else for(int i=0;i<12&&sound_room()>fm.most/2&&film_step();i++)os->sound_poll(); /* little waits: the sound goes first */
}
static void nap(void){unsigned from=os->millis(); os->sleep(1); st.slept+=os->millis()-from;}
static void film_hold(void){ if(film_run){film_run=0; sound_play(0); st.stops++; st.still_at=os->millis();} } /* MEASURING: the sound stops */
static void pause_play(void){
    unsigned from=os->millis(); film_hold();
    tell("\033]7777;p\007"); osd_open(); status("paused");
    while(!act){
        pump(); film_tick(1000); os->sleep(5);
        int c=key();
        if(c==' ')break;
        if(c==FROM_COMPUTER+99)sound_say("alt");
        if(c=='q'||c==3)act=A_QUIT; else if(c=='b'||c==27)act=A_BACK; else if(c=='/')act=A_SEARCH; else if(c=='n'&&next_link[0])act=A_NEXT;
    }
    if(t0)t0+=os->millis()-from;
    status(""); osd_open();
}
static void wait_sound(void){ /* the first picture is ready: hold it until the computer has the sound, so both start together */
    unsigned from=os->millis();
    sound=1; tell("\033]7777;wait\007");
    while(!act&&sound<3&&os->millis()-from<(sound==2?15000u:500u)){pump(); keys(); os->sleep(2);}
}

/* The video from its address to its last picture. Returns what ended it */
static int watch(void){
    int pfw=0,pfh=0;
    started=0; hinted=osd_on=dirty=want_pause=frozen=stalled=cover=0; msg=""; t0=0; fdue=0;
    segs=0; totalms=0; setlen=0; stride=1; frame_us=33333; timescale=0; timed=0; is_song=0; trex_size=0;
    start_at(0,0);
    unsigned begun_at=os->millis();
    while(!act){
        unsigned waited=os->millis();
        /* the first picture also waits until the download has run ahead: 3/4 of its buffer, 12 s at most */
        while((qr==qw||(film&&!film_run&&!film_ready())||(!started&&film&&!ended&&wr-rd<ring_size*3/4&&os->millis()-begun_at<12000u))&&!act){
            if(ended&&qr==qw){
                unsigned end=os->millis(); /* let the headphones run out */
                while(film&&film_run&&sound_room()<fm.most&&os->millis()-end<2000u){pump(); film_tick(1000); os->sleep(5);}
                return A_ENDED;
            }
            if(broke){load_end(); trouble(broke==1?"video: not enough memory":"video: no decoder"); return A_FAILED;}
            if(dead){load_end(); trouble("connection lost"); return A_FAILED;}
            if(!started&&os->millis()-begun_at>30000u){load_end(); trouble("no picture came"); return A_FAILED;}
            pump(); film_tick(1000); keys(); nap();
            if(os->millis()-waited>250&&qr==qw){st.nopic+=film_run; film_hold();} /* no picture: the sound waits for it */
            if(film&&!film_run&&qr!=qw&&os->millis()-waited>8000u)film_lose("no sound came");
            if(started&&!stalled&&os->millis()-waited>700){osd_open(); status("buffering..."); stalled=1; waited=os->millis();}
        }
        if(act)break;
        if(!started){ started=1; load_end(); if(!film)wait_sound(); continue; } /* a key may have jumped meanwhile: look again */
        barrier(); {const pic_t *p=&q[qr&3]; fy=p->y;fuv=p->uv;fys=p->ys;fuvs=p->uvs;fw=p->w;fh=p->h;fdue=p->due;}
        unsigned now=os->millis(),ms=(unsigned)(fdue*(uint64_t)frame_us/1000);
        if(film_run&&film_dry()){st.dry++; film_hold(); continue;} /* no sound: the picture waits for it */
        int clocked=film&&!(fm.ended&&sound_room()==fm.most); /* sound over before the picture: the clock goes on alone */
        if(!clocked)film_hold();
        if(clocked){
            unsigned to=now+200-film_ms(); int off=(int)(to-t0); /* headphones play about 200 ms late */
            if(!film_run||off>100||off<-100)t0=to; else t0+=(unsigned)(off/16);
            if(!film_run){
                if((int)(now-t0-ms)>40)t0=now-ms; /* behind the sound, which waits: as fast as they come */
                else{film_run=1; sound_play(1); if(st.still_at){st.still_ms+=os->millis()-st.still_at; st.still_at=0;}}
            }
        }
        if(!t0)t0=now+frame_us/1000-ms; /* one picture of slack for the decoder */
        unsigned at=t0+ms; /* keep the video's own timing */
        int behind=(int)(now-at);
        lag=behind>0&&behind<=(film_run?1000:200)?behind:0;
        if(film_run&&behind>(int)st.late)st.late=(unsigned)behind; /* MEASURING: how far the picture is behind the sound */
        if(clocked){ if(film_run&&behind>250)film_hold(); }
        else if(behind>200)t0+=(unsigned)behind+frame_us/1000;
        for(int left;(left=(int)(at-os->millis()))>0&&(clocked||behind<=200);){pump(); film_tick(left); nap();}
        film_tick(0);
        /* late, or little sound waits: this picture is not drawn, but one of four always is */
        static unsigned in_a_row; int skip=film_run&&(behind>2*(int)(frame_us/1000)||film_low())&&++in_a_row%4;
        if(fw!=pfw||fh!=pfh){ /* keep the video's shape: as big as fits above the controls, centred */
            pfw=fw; pfh=fh;
            cover=is_music&&fw==fh;
            if((long)fw*LCD_H>(long)fh*LCD_W){dw=LCD_W; dh=(int)((long)LCD_W*fh/fw);} else {dh=LCD_H; dw=(int)((long)LCD_H*fw/fh);}
            dh&=~1; if(dh<2)dh=2; if(dw<2)dw=2; if(dw>LCD_W)dw=LCD_W;
            px0=(LCD_W-dw)/2; py0=(LCD_H-dh)/2;
            for(int x=0;x<dw;x++)xs[x]=x*fw/dw;
            if(has_thumb&&dw==LCD_W){has_thumb=0; rect(0,0,LCD_W,py0,UI_PAPER); rect(0,py0+dh,LCD_W,LCD_H-py0-dh,UI_PAPER);} /* black round it; the picture stays till the video covers it */
            else lcd_bar(0,1,0); /* black round it; wipes the loading words */
            osd_on=0; hinted=0;
        }
        clock_line(); frozen=want_pause; /* about to pause: the decoder must leave this picture alone */
        st.skip+=skip;
        if(frozen||(!skip&&(!cover||dirty))){unsigned from=os->millis(); show(); st.shown++; st.show_ms+=os->millis()-from;}
        if(film&&os->millis()-st.at>=5000u){ /* to the computer: USB, kept by PICOOS_LOG */
            char b[300]; snprintf(b,sizeof b,"\r\nstats: ms %u dry %u nopic %u video %u sound %u asks %u waited %u aac %u/%u show %u/%u skip %u ahead %u free %u recv %u empty %u late %u stops %u still %u starve %u frame %u pics %u pool %u asc %x\r\n",
                (unsigned)(os->millis()-st.at),st.dry,st.nopic,st.got[0],st.got[1],st.asks,st.waited,st.aac_ms,st.aac_n,st.show_ms,st.shown,st.skip,(unsigned)(qw-qr),st.slept,st.recv_ms,st.empty_ms,st.late,st.stops,st.still_ms,st.starve_ms,(unsigned)frame_us,(unsigned)(seen-st.pics),(unsigned)pool_left,film_asc); st.pics=0;
            tell(b); unsigned asked_at=st.asked_at,still_at=st.still_at; memset(&st,0,sizeof st); st.at=os->millis(); st.asked_at=asked_at; st.still_at=still_at; st.pics=seen; /* one may be on its way */
        } /* a cover does not move: only when the clock or the controls change */
        if(dirty){paint_sides(); dirty=0;}
        if(frozen){want_pause=0; pause_play(); frozen=0;}
        static unsigned told; /* twice a second, unseen: which moment is on the screen, for the computer's sound */
        if(!film&&os->millis()-told>500){told=os->millis(); char b[24]; snprintf(b,sizeof b,"\033]7777;t;%u\007",ms); tell(b);}
        srow=0; barrier(); qr++; wake();
        if(stalled){stalled=0; status(""); osd_open();}
        pump(); film_tick(0); keys();
    }
    return act;
}


/* ---- from a link to the screen ---- */
static void video_words(void){ /* this video's words and the next one's link, from the list */
    char length[12];
    track_find(list,vid,title,sizeof title,by,sizeof by,length,sizeof length,next_link,sizeof next_link);
}
/* /player once for both addresses. url: the picture's; `two` if the sound's is on the same server. 0 = no picture */
static int resolve_both(void){
    ytp_itag2=small_sound&&os->sound_aac(0,0)!=1?139:140; /* `bt aac on` sends 140, `lo` 139 */ ytp_keep=(char *)nal; int both=resolve_ask(160); ytp_itag2=0;
    {char b[64]; snprintf(b,sizeof b,"\r\nstats: pick asked %d got %u saw %u both %d\r\n",small_sound&&os->sound_aac(0,0)!=1?139:140,ytp_kept==160?yp.itag:ytp_kept,ytp_saw,both); tell(b);}
    if(!both){ if(act||ytp_kept!=160)return 0; strcpy(url,ytp_keep); return split(); }
    char *picture_at=ytp_kept==160?ytp_keep:url,*sound_at=ytp_kept==160?url:ytp_keep;
    const char *a=strchr(picture_at+8,'/'),*b=strchr(sound_at+8,'/');
    if(a&&b&&a-picture_at==b-sound_at&&!memcmp(picture_at,sound_at,(size_t)(a-picture_at))&&strlen(b)<sizeof film_mem->path){
        strcpy(film_mem->path,b); two=1;
        memset(tk,0,sizeof tk);
        tk[0]=(struct track){.ring=vring,.size=VIDEO_RING,.rd=&rd,.wr=&wr};
        tk[1]=(struct track){.path=film_mem->path,.ring=film_mem->ring,.size=sizeof film_mem->ring,.rd=&srd,.wr=&swr};
        /* MEASURING: every piece costs a round trip, and 16 KB/s of sound in 4 KB pieces does not come. Sent as it is,
         * the decoder's numbers (16 KB of spec and over) stand idle: the ring goes there, and the pieces are bigger */
        sound_least=PIECE;
        if(os->sound_aac(0,0)){
            _Static_assert(sizeof film_mem->aac.spec+sizeof film_mem->aac.over==16384,"the ring's size is a power of two");
            if(os->sound_aac(0,0)==2){ /* small sound: its 8 KB of `ring` are 1.3 s, so the picture's download gets the 16 KB */
                tk[0].ring=(unsigned char *)film_mem->aac.spec; tk[0].size=16384; ring=tk[0].ring; ring_size=16384;
            }else{ tk[1].ring=(unsigned char *)film_mem->aac.spec; tk[1].size=16384; sound_least=2*PIECE; }
        }
    }
    if(picture_at!=url)strcpy(url,picture_at);
    return split();
}
static void call_headphones(void){ /* before the video comes in: the call gets through while Wi-Fi is quiet. 15 s at most */
    static int unanswered; /* they are switched off: the next videos do not wait for them */
    if(sound_state()==SOUND_GONE)film_call(film_mem);
    if(unanswered)return;
    unsigned from=os->millis();
    if(sound_state()==SOUND_LOOKING)status("calling headphones...");
    while(sound_state()==SOUND_LOOKING&&!stopped()&&os->millis()-from<15000u){os->sound_poll(); os->sleep(5);}
    unanswered=!act&&sound_state()!=SOUND_READY;
}
static int watch_one(int cell){
    act=A_NONE; video_words(); loading_stops=1; started=0;
    load_start(title,cell); load_step(LCD_W/8);
    snprintf(sound_link,sizeof sound_link,"https://%s.youtube.com/watch?v=%.11s",is_music?"music":"www",vid);
    two=0; film=film_run=0;
    if(phones)call_headphones();
    if(act)return act;
    int ears=phones&&sound_state()==SOUND_READY;
    if(!ears)sound_say("snd"); else tell("\033]7777;stop\007"); /* the computer may still play the one before */
    if(!online())return act?act:(trouble("no Wi-Fi"),A_FAILED);
    load_step(LCD_W*3/8); status("asking YouTube...");
    if(ears?!resolve_both():!resolve(160))return act?act:(trouble("YouTube said no"),A_FAILED);
    if(two){sound_drop(); film_begin(film_mem); film=1;}
    else if(ears){status("no sound for headphones"); sound_say("snd");}
    load_step(LCD_W*3/4); status("loading video...");
    os->speed(1);
    int how=watch();
    os->core1_stop(); shut(); linked=0; os->speed(0); ring=vring; ring_size=VIDEO_RING;
    if(phones){film=film_run=0; sound_play(0); sound_drop();}
    two=0;
    return how;
}
static int video_step(int how){ /* 1 = vid is the next or previous one */
    char link[64]; track_step(list,vid,how,0,link,sizeof link);
    if(how==TRACK_NEXT&&!link[0]&&next_link[0])snprintf(link,sizeof link,"%s",next_link);
    return link[0]&&take(link);
}
/* The chosen video, then what follows it. Returns A_QUIT, A_BACK (the list) or A_SEARCH */
static int play_video(int cell){
    for(;;){
        int how=watch_one(cell); cell=-1;
        if(how==A_NEXT&&video_step(TRACK_NEXT))continue;
        if(how==A_PREV&&(video_step(TRACK_PREV)||1))continue; /* no one before: this one again */
        if(how==A_ENDED&&is_music&&video_step(TRACK_NEXT))continue;
        load_end(); loading_stops=0;
        tell("\033]7777;stop\007");
        if(how==A_ENDED){ status("the end"); os->sleep(2000); }
        act=A_NONE;
        return how==A_QUIT||how==A_SEARCH?how:A_BACK;
    }
}

