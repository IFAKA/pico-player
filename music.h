/* A song on the headphones: the cover, the queue, what follows it (an album's or a playlist's radio) and the keys. The list, the
 * queue and the way back are only in RAM. Part of play.c. */
void sound_start(void *m,int size){os->sound_start(m,size);}
int sound_state(void){return os->sound_state();}
const char *sound_name(void){return os->sound_name();}
void sound_play(int on){os->sound_play(on);}
void sound_drop(void){os->sound_drop();}
uint32_t sound_played(void){return os->sound_played();}
void sound_poll(void){os->sound_poll();}
void sound_volume(int p){os->sound_volume(p);}
int sound_room(void){return os->sound_room();}
void sound_write(const int16_t *lr,int n){os->sound_write(lr,n);}

static int song_screen; /* the cover is up: words go under it */
#define resume mem.m.resume
#define queued_row mem.m.queued_row
#define all_query mem.m.all_query
#define album_ref mem.m.album_ref
static int queued_now,paused,shown,all_in,dirty;
static unsigned shown_sec;
/* repeat (0 off, 1 this song, 2 the list), shuffle, volume in tens */
static struct {unsigned char repeat,shuffle,volume; unsigned seed;} mode={0,0,2,0};
#define SEED (mode.shuffle?mode.seed|1:0)

/* ---- the song screen ---- */
static void paint(void){ /* the 64 rows under the cover */
    char now[12],len[12]="",line1[54]; unsigned ms=song_ms(); int fill=0;
    clock_text(now,ms/1000);
    if(totalms){clock_text(len,totalms/1000); fill=ms>=totalms?LCD_W-16:(int)((long long)ms*(LCD_W-16)/totalms);}
    play_bar(line1,now,len,msg,"n next  / search  b back  q quit");
    for(int y=LCD_H-64;y<LCD_H;y++){
        uint16_t *o=line[0]; memset(o,0,LCD_W*2);
        put_text(o,y,0,LCD_W,8,LCD_H-58,title,UI_INK); put_text(o,y,0,LCD_W,8,LCD_H-46,by,UI_GREY);
        if(y>=LCD_H-18&&y<LCD_H-15){put_rect(o,y,0,LCD_W,8,y,LCD_W-16,1,UI_GREY); put_rect(o,y,0,LCD_W,8,y,fill,1,UI_INK);}
        if(y>=LCD_H-9){put_rect(o,y,0,LCD_W,0,y,LCD_W,1,UI_INK); put_text(o,y,0,LCD_W,1,LCD_H-8,line1,UI_PAPER);}
        os->blit(0,y,LCD_W,1,(const uint8_t *)o);
    }
}
static void song_say(const char *t){ msg=t; paint(); }
#define COVER 160
static void song_cover(unsigned n){ /* the square middle of the video's picture, from ring */
    load_end(); lcd_bar(0,1,0);
    if(!n||!thumb_read(ring,n)){rect((LCD_W-COVER)/2,4,COVER,COVER,UI_GREY); return;}
    int h=T->h_,w=T->w,side=h<w?h:w; uint16_t *o=line[0];
    for(int y=0;y<COVER;y++){
        const uint16_t *s=T->px+((h-side)/2+y*side/COVER)*w+(w-side)/2;
        for(int x=0;x<COVER;x++)o[x]=s[x*side/COVER];
        os->blit((LCD_W-COVER)/2,4+y,COVER,1,(const uint8_t *)o);
    }
}
static void volume_say(void){ static char b[16]; snprintf(b,sizeof b,"volume %d",mode.volume*10); song_say(b); }
static void say_state(int s){
    static char b[54];
    if(os->wifi_state()!=PLAT_WIFI_UP&&(s==SONG_BUFFERING||s==SONG_LOADING))msg="no network";
    else if(s==SONG_CONNECTING){snprintf(b,sizeof b,"connecting to %.20s...",sound_name()); msg=b;}
    else if(s==SONG_GONE){snprintf(b,sizeof b,"%.18s not there: space retries",sound_name()); msg=b;}
    else msg=s==SONG_LOADING?"loading...":s==SONG_BUFFERING?"buffering...":s==SONG_PAUSED?"paused":"";
}

/* ---- the lists: what comes next ---- */
static const char *whole_rows(void){ return mem.m.all[0]&&!strcmp(all_query,query)?mem.m.all:NULL; } /* the whole album or playlist on screen */
static const char *list_rows(void){ /* what next and previous walk: the whole one when this song is on it */
    char link[64]; const char *a=whole_rows();
    return a&&track_step(a,vid,TRACK_NEXT,0,link,sizeof link)?a:list;
}
static void remember(void){ /* this song's words and the next one's link */
    char len[12],any[64];
    track_find(list,vid,title,sizeof title,by,sizeof by,len,sizeof len,next_link,sizeof next_link);
    const char *a=whole_rows();
    if(a&&track_step(a,vid,TRACK_NEXT,0,any,sizeof any))
        track_find(a,vid,title,sizeof title,by,sizeof by,len,sizeof len,next_link,sizeof next_link);
    if(queued_now){
        if(!title[0])track_find(queued_row,vid,title,sizeof title,by,sizeof by,len,sizeof len,next_link,sizeof next_link);
        snprintf(next_link,sizeof next_link,"%s",resume);
    }
}
static int first_of_list(void){ char link[64]; track_step(list,"",TRACK_FIRST,0,link,sizeof link); return link[0]&&take(link); }
static int radio(void){ /* the album or playlist is over: its radio, and when that ends the last song's */
    if(query[0]!=2||query[1]!=6)return 0;
    const char *id=query+2; int len=(int)strcspn(id,"\x1f\x1e");
    char seed[64],note[sizeof query];
    if(!strncmp(id,"MPRE",4)&&!strncmp(album_ref,"OLAK5uy_",8))snprintf(seed,sizeof seed,"RDAMPL%.47s",album_ref);
    else if(!strncmp(id,"VL",2))snprintf(seed,sizeof seed,"RDAMPL%.*s",len-2,id+2);
    else snprintf(seed,sizeof seed,"RDAMVM%.11s",ask);
    snprintf(note,sizeof note,"\x02\x06%s%s",seed,id+len); strcpy(query,note); qpage=0;
    return search_page()&&first_of_list();
}
static int step(int how){ char link[64]; track_step(list_rows(),vid,how,SEED,link,sizeof link); return link[0]&&take(link); }
static int go_next(void){ /* 1 = vid is the next song */
    if(queue[0]){
        size_t n=strcspn(queue,"\n"); char link[64];
        if(n&&queue[n]&&n+2<sizeof queued_row){
            memcpy(queued_row,queue,n+1); queued_row[n+1]=0; memmove(queue,queue+n+1,strlen(queue+n+1)+1);
            const char *tab=strchr(queued_row,'\t');
            if(tab){
                if(!queued_now)snprintf(resume,sizeof resume,"%s",next_link);
                track_copy(link,sizeof link,tab+1,queued_row+n); queued_now=1;
                if(take(link))return 1;
            }
        }else queue[0]=0;
    }
    queued_now=0;
    if(mode.shuffle&&(step(TRACK_NEXT)||step(TRACK_FIRST)))return 1;
    if(next_link[0]&&take(next_link))return 1;
    if(mode.repeat==2&&step(TRACK_FIRST))return 1;
    if(list_rows()!=list)return radio();
    char any[64];
    if(qpage>=9||!track_step(list,vid,TRACK_NEXT,0,any,sizeof any))return 0;
    qpage++;
    if(search_page()&&first_of_list())return 1;
    qpage--; return 0;
}
static int go_prev(void){ queued_now=0; return step(TRACK_PREV)||((mode.shuffle||mode.repeat==2)&&step(TRACK_LAST)); }

/* ---- while a song plays ---- */
static int seek_ms,about;
static void song_keys(void){
    int c=key(),by_=0;
    if(!c)return;
    if(c=='+')c='=';
    if(c=='q'||c==3)act=A_QUIT;
    else if(c=='b'||c==27)act=A_BACK;
    else if(c=='/')act=A_SEARCH;
    else if(c=='n')act=A_NEXT;
    else if(c=='p')act=A_PREV;
    else if(c=='a'||c=='i'){about=c; act=A_ABOUT;}
    else if(c=='r'){mode.repeat=(mode.repeat+1)%3; song_say(mode.repeat==1?"repeat song":mode.repeat==2?"repeat all":"repeat off");}
    else if(c=='s'){mode.shuffle^=1; mode.seed=os->millis()*2654435761u; song_say(mode.shuffle?"shuffle on":"shuffle off");}
    else if(c=='-'||c=='='){ int v=mode.volume+(c=='-'?-1:1); mode.volume=(unsigned char)(v<0?0:v>10?10:v); sound_volume(mode.volume*10); volume_say(); }
    else if(c=='\t')song_say("no list while a song plays");
    else if(c==' '){
        if(sound_state()==SOUND_GONE)sound_start(mem.m.speaker,SPEAKER); /* try the headphones again */
        else paused^=1;
        shown=-1;
    }
    else if(c=='h')by_=-10000; else if(c=='l')by_=10000; else if(c=='j')by_=-60000; else if(c=='k')by_=60000;
    if(by_&&segs){ seek_ms=(int)song_ms()+by_; if(seek_ms<0)seek_ms=0; act=A_SEEK; }
}
static void tick(void){ /* the network, the sound, the keys and the screen: from every wait of the decoder, and after each frame */
    pump(); sound_poll(); song_keys();
    sound_play(song_flows(all_in)&&!paused);
    int s=song_state(all_in,paused,os->millis());
    if(s!=shown){shown=s; say_state(s); dirty=1;}
    if(song_ms()/1000!=shown_sec){shown_sec=song_ms()/1000; say_state(s); dirty=1;}
    if(dirty){dirty=0; paint();}
}
static int song_wait(void){ tick(); if(!act)os->sleep(2); return !act; }

/* Without an account, albums list video uploads: find the song itself in a songs search. `vid` stays for next and previous */
static void song_version(void){
    char any[64]; const char *a=whole_rows();
    if(!a||!title[0]||!track_step(a,vid,TRACK_NEXT,0,any,sizeof any))return;
    char q[sizeof query];
    snprintf(q,sizeof q,"\x02%s %.*s",title,(int)strcspn(by,",&"),by);
    yts_start((char *)ring,1200,0,q);
    ask_json("music.youtube.com",yts_request(request,REQUEST_MAX,q),yts_feed);
    yts_finish(); track_song((char *)ring,vid,title,by,ask);
}
/* One song, from the address to its last sample. Returns what ended it */
static int hear_one(int cell){
    act=A_NONE; loading_stops=1; paused=0; all_in=0; shown=-1; shown_sec=~0u;
    remember(); sound_drop();
    if(cell<0){lcd_bar(0,1,0);}
    load_start(title,cell); status("finding song..."); song_screen=1;
    if(!online())return act?act:(trouble("no Wi-Fi"),A_FAILED);
    song_version();
    if(act)return act;
    char at[40]; snprintf(at,sizeof at,"/vi/%.11s/default.jpg",ask);
    unsigned n=picture("i.ytimg.com",at);
    song_cover(n); song_say("asking YouTube...");
    if(!resolve(140))return act?act:(song_say("YouTube said no"),os->sleep(3000),A_FAILED);
    song_say("loading...");
    is_song=0; segs=0; totalms=0; setlen=0; fpos=0; trex_size=0; timed=0;
    song_begin(pictures+SONG_AT,os->millis()); sound_volume(mode.volume*10);
    open_from(0); pump(); /* the first handshake from here, not from deep inside the decoder: the stack is picoos's */
    for(;;){
        demux();
        if(act==A_SEEK){
            act=A_NONE;
            unsigned i=seg_at(seek_ms);
            sound_drop(); song_jump(segms[i],os->millis()); fpos=segoff[i]; open_from(segoff[i]); shown=-1;
            continue;
        }
        if(act)break;
        if(dead){song_say("connection lost"); os->sleep(3000); return A_FAILED;}
        all_in=1; /* all of it is decoded: let the speaker run out, a jump back may still come */
        while(!act){ tick(); if(shown==SONG_ENDED||shown==SONG_BROKEN)break; os->sleep(2); }
        if(act==A_SEEK){all_in=0; act=A_NONE; unsigned i=seg_at(seek_ms); sound_drop(); song_jump(segms[i],os->millis()); fpos=segoff[i]; open_from(segoff[i]); shown=-1; continue;}
        if(!act)act=shown==SONG_BROKEN?A_FAILED:A_ENDED;
        if(act==A_FAILED){song_say("cannot play this song"); os->sleep(3000);}
        break;
    }
    return act;
}
/* The chosen song, then what follows it, until a key or the end. Returns A_QUIT, A_BACK (the list), A_SEARCH or A_ABOUT */
static int play_songs(int cell){
    queued_now=0; resume[0]=0;
    for(;;){
        int how=hear_one(cell); cell=-1;
        sound_play(0); sound_drop(); shut(); linked=0;
        if(how==A_QUIT||how==A_BACK||how==A_SEARCH||how==A_ABOUT||how==A_FAILED)break;
        act=A_NONE; status(how==A_PREV?"previous":"next");
        if(how==A_ENDED&&mode.repeat==1)continue;
        if(how==A_PREV?go_prev():go_next())continue;
        if(act){how=act; break;}
        if(how==A_ENDED){song_say("the end"); os->sleep(2000); how=A_BACK; break;}
        song_say("no other song"); os->sleep(1000); /* there is no other one: this one again */
    }
    song_screen=loading_stops=0; load_end();
    return act==A_ABOUT?A_ABOUT:act==A_QUIT?A_QUIT:act==A_SEARCH?A_SEARCH:A_BACK;
}

static int put(const void *p,unsigned n){return songs?song_put(p,n):nal_put(p,n);}
static void keep(void){if(songs){song_keep(); tick();}}
