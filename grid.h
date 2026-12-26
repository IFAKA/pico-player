/* The pictures of the video search: a 3x3 grid to choose from, and the loading screen of the one chosen (its title
 * and a bar that never stops). Part of play.c. The JPEG reader takes only what i.ytimg.com sends
 * (baseline, up to 120x90; 4:2:0 as YouTube's, or 4:4:4 as the covers'). All its memory is pictures[], which the video decoder is not using yet. */
#pragma GCC push_options
#pragma GCC optimize ("Os") /* the player's slot in flash is nearly full */
#include <stddef.h>
#include "ui.h"
/* The bar (picoos's DESIGN.md): 53 letters, what is going on at the left, `key word` pairs at the right. */
#define BAR (LCD_H-9)
#define PLAYER_KEYS "n next  / search  b back  q quit"
static void __attribute__((unused)) bar_line(char out[54],const char *left,const char *keys){
    int room=53-(*keys?(int)strlen(keys)+2:0); if(room<0)room=0;
    snprintf(out,54,"%-*.*s%s%s",room,room,left,*keys?"  ":"",keys);
}
void bar(const char *left,const char *keys){
    char b[54]; bar_line(b,left,keys);
    rect(0,BAR,LCD_W,1,UI_INK); rect(0,BAR+1,1,8,UI_INK); rect(319,BAR+1,LCD_W-319,8,UI_INK);
    text(1,BAR+1,1,b,UI_PAPER);
}
static void __attribute__((unused)) play_bar(char out[54],const char *now,const char *len,const char *msg,const char *keys){
    char l[54];
    if(strlen(msg)>11){ snprintf(l,54,"%s",msg); if(strlen(msg)+2+strlen(keys)>53)keys="b back  q quit"; }
    else snprintf(l,54,"%s%s%s  %s",now,*len?"/":"",len,msg);
    bar_line(out,l,keys);
}
#define TW LCD_W
#define TH (LCD_W*9/16)
#define TY ((LCD_H-TH)/2) /* where the video will be, so the picture turns into it */
#define JW 120 /* the pictures read: i.ytimg.com's "default" */
#define JH 90
#define PW 100 /* a picture in the grid */
#define PH 56
typedef struct {uint8_t count[17],sym[256];} huff_t;
typedef struct {
    const uint8_t *p,*end; uint32_t bits; int left,w,h_;
    uint16_t q[4][64]; huff_t h[2][4]; 
    struct {int q,dc,ac,last;} c[3];
    uint8_t y[256],cb[64],cr[64];
    uint16_t px[JW*JH];
    uint16_t small[9][PH][PW]; /* the grid's pictures, kept so the chosen one can grow */
} thumb_t;
_Static_assert(sizeof(thumb_t)<=PICTURES,"the thumbnail needs more than the pictures' memory");
#define T ((thumb_t*)pictures)
static int has_thumb,loading,waiting; static unsigned kept; /* bit i: small[i] is there */
static const uint8_t zz[64]={0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63};
/* 4096 * the cosines of the inverse transform */
static const int16_t cs[64]={1448,2009,1892,1703,1448,1138,784,400,1448,1703,784,-400,-1448,-2009,-1892,-1138,1448,1138,-784,-2009,-1448,400,1892,1703,1448,400,-1892,-1138,1448,1703,-784,-2009,1448,-400,-1892,1138,1448,-1703,-784,2009,1448,-1138,-784,2009,-1448,-400,1892,-1703,1448,-1703,784,400,-1448,2009,-1892,1138,1448,-2009,1892,-1703,1448,-1138,784,-400};
static int bit(void){
    if(!T->left){
        int b=T->p<T->end?*T->p:0; if(b==0xFF&&T->p+1<T->end&&T->p[1])b=0; else T->p+=b==0xFF?2:1; /* FF00 is FF; a marker is not data */
        T->bits=b; T->left=8;
    }
    return T->bits>>--T->left&1;
}
static int symbol(const huff_t *h){
    for(int n=1,code=0,first=0,at=0;n<=16;n++){
        code|=bit(); if(code-first<h->count[n])return h->sym[(at+code-first)&255];
        at+=h->count[n]; first=(first+h->count[n])<<1; code<<=1;
    }
    return 0;
}
static int number(int n){ int x=0; for(int i=0;i<n;i++)x=x<<1|bit(); return n&&x<1<<(n-1)?x-(1<<n)+1:x; }
static void block(int ci,uint8_t *out,int stride){
    int f[64]={0},t[64]; const uint16_t *q=T->q[T->c[ci].q];
    T->c[ci].last+=number(symbol(&T->h[0][T->c[ci].dc])&15); f[0]=T->c[ci].last*q[0];
    for(int k=1;k<64;k++){
        int s=symbol(&T->h[1][T->c[ci].ac]),n=s&15;
        if(!n){if(s!=0xF0)break; k+=15; continue;}
        k+=s>>4; int x=number(n); if(k<64)f[zz[k]]=x*q[k];
    }
    for(int v=0;v<8;v++)for(int x=0;x<8;x++){int a=0; for(int u=0;u<8;u++)a+=f[v*8+u]*cs[x*8+u]; t[v*8+x]=a>>6;}
    for(int x=0;x<8;x++)for(int y=0;y<8;y++){int a=0; for(int v=0;v<8;v++)a+=t[v*8+x]*cs[y*8+v]; a=(a+(128<<18)+(1<<17))>>18; out[y*stride+x]=a<0?0:a>255?255:(uint8_t)a;}
}
static uint16_t rgb(int y,int cb,int cr){
    cb-=128; cr-=128;
    int r=y+(359*cr>>8),g=y-((88*cb+183*cr)>>8),b=y+(454*cb>>8);
    r=r<0?0:r>255?255:r; g=g<0?0:g>255?255:g; b=b<0?0:b>255?255:b;
    return (r&0xF8)<<8|(g&0xFC)<<3|b>>3;
}
static int thumb_read(const uint8_t *d,unsigned n){ /* 1 = it is in T->px */
    const uint8_t *p=d+2,*end=d+n; int half=0; /* 2: colour at half size, 1: at full size */
    if(n<4||d[0]!=0xFF||d[1]!=0xD8)return 0;
    memset(T,0,offsetof(thumb_t,px));
    while(p+4<=end&&p[0]==0xFF){
        int m=p[1],len=p[2]<<8|p[3]; const uint8_t *s=p+4,*e=p+2+len; if(e>end||len<2)return 0;
        if(m==0xDB)while(s+65<=e){int id=*s&3; if(*s++>>4)return 0; for(int i=0;i<64;i++)T->q[id][i]=*s++;}
        else if(m==0xC4)while(s+17<=e){
            huff_t *h=&T->h[*s>>4&1][*s&3]; s++; int total=0;
            for(int i=1;i<=16;i++)total+=h->count[i]=*s++;
            if(total>256||s+total>e)return 0;
            memcpy(h->sym,s,total); s+=total;
        }
        else if(m==0xC0){
            if(len<17||s[5]!=3||(s[7]!=0x22&&s[7]!=0x11)||s[10]!=0x11||s[13]!=0x11)return 0;
            T->h_=s[1]<<8|s[2]; T->w=s[3]<<8|s[4]; if(!T->w||!T->h_||T->w>JW||T->h_>JH)return 0;
            for(int i=0;i<3;i++)T->c[i].q=s[8+i*3]&3; half=s[7]&3;
        }
        else if(m==0xDA){
            if(!half||len<12||s[0]!=3)return 0;
            for(int i=0;i<3;i++){T->c[i].dc=s[2+i*2]>>4&3; T->c[i].ac=s[2+i*2]&3;}
            T->p=e; T->end=end;
            int m8=8*half; /* the side of the square that is coded together */
            for(int my=0;my<T->h_;my+=m8)for(int mx=0;mx<T->w;mx+=m8){
                for(int i=0;i<half*half;i++)block(0,T->y+(i>>1)*128+(i&1)*8,16);
                block(1,T->cb,8); block(2,T->cr,8);
                for(int y=0;y<m8&&my+y<T->h_;y++)for(int x=0;x<m8&&mx+x<T->w;x++){
                    int at=y/half*8+x/half; uint16_t c=rgb(T->y[y*16+x],T->cb[at],T->cr[at]);
                    T->px[(my+y)*T->w+mx+x]=c>>8|c<<8; /* the screen takes the high byte first */
                }
            }
            return 1;
        }
        else if(m==0xC2||m==0xDD)return 0;
        p=e;
    }
    return 0;
}
/* ---- the grid ---- */
static int cell_x(int i){return (LCD_W-320)/2+3+i%3*107;}
static int cell_y(int i){return (LCD_H-240)/2+1+i/3*74;}
/* the screen's letters are ASCII: an accented Latin letter loses its accent, any other sign is one '?' */
static void plain(char *out,int cap,const char *s,const char *end){
    static const char latin[]="AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    int n=0;
    while(s<end&&n+1<cap){
        unsigned char c=*s++;
        if(c<0x80){out[n++]=c; continue;}
        if(c==0xC3&&s<end){out[n++]=latin[*s++&63]; continue;}
        while(s<end&&(*s&0xC0)==0x80)s++;
        out[n++]='?';
    }
    out[n]=0;
}
typedef struct {char length[12],title[108],by[30]; const char *link; int linklen;} row_t;
static int row_get(const char *rows,int i,row_t *r){ /* `LENGTH title \x1f channel TAB link`, one a line; \x01 starts another page */
    const char *p=rows;
    for(;;){
        const char *e=p+strcspn(p,"\n\1");
        const char *tab=memchr(p,'\t',e-p); if(!tab)return 0;
        if(!i--){
            while(*p==' ')p++;
            const char *sp=memchr(p,' ',tab-p),*us=memchr(p,31,tab-p); if(!sp)return 0;
            if(!us)us=tab;
            plain(r->length,sizeof r->length,p,sp); plain(r->title,sizeof r->title,sp+1,us);
            plain(r->by,sizeof r->by,us<tab?us+1:tab,tab);
            r->link=tab+1; r->linklen=(int)(e-tab-1); return 1;
        }
        if(*e!='\n')return 0;
        p=e+1;
    }
}
int grid_link(const char *rows,int i,char *out,unsigned cap){
    row_t r; if(!row_get(rows,i,&r)||r.linklen<=0||(unsigned)r.linklen>=cap)return 0;
    memcpy(out,r.link,r.linklen); out[r.linklen]=0; return 1;
}
void grid_words(const char *rows,int i,char title[108],char by[30]){
    row_t r={0}; row_get(rows,i,&r); strcpy(title,r.title); strcpy(by,r.by);
}
static const char *line_of(char *out,int w,const char *s){ /* up to w letters into out, broken between words; returns the rest */
    int n=strlen(s),k=n;
    if(n>w){k=w; while(k>w/2&&s[k]!=' ')k--; if(s[k]!=' ')k=w;}
    snprintf(out,w+1,"%.*s",k,s); s+=k; while(*s==' ')s++; return s;
}
static const char *fit(char *out,int w,const char *s){ /* all of s, or its first words and ".." */
    if((int)strlen(s)<=w){snprintf(out,w+1,"%s",s); return out;}
    int k=w-2; while(k>w/2&&s[k]!=' ')k--; if(s[k]!=' ')k=w-2;
    snprintf(out,w+1,"%.*s..",k,s); return out;
}
static void frame_of(int i,int colour){
    int x=cell_x(i),y=cell_y(i);
    rect(x-2,y-1,PW+4,1,colour); rect(x-2,y+PH,PW+4,1,colour); rect(x-2,y,2,PH,colour); rect(x+PW,y,2,PH,colour);
}
static int dimmed; /* the grid is there, but nothing can be chosen yet: grey, with the waiting box over its middle */
static void number_of(int i){ char n[2]={'1'+i,0}; text(cell_x(i),cell_y(i),1,n,dimmed?UI_GREY:UI_INK); }
static void small_show(int i){
    uint16_t *o=(uint16_t*)line[0];
    for(int y=0;y<PH;y++){
        const uint16_t *s=T->small[i][y];
        for(int x=0;x<PW;x++){uint16_t c=s[x]; if(dimmed){c=c>>8|c<<8; c=c>>1&0x7BEF; c=c>>8|c<<8;} o[x]=c;}
        lcd_blit(cell_x(i),cell_y(i)+y,PW,1,(const uint8_t*)o);
    }
    number_of(i);
}
static void cell_show(const char *rows,int i){ /* no rows: the empty shape of a cell */
    row_t r; char l[18],b[18]; int there=rows&&row_get(rows,i,&r),x=cell_x(i),y=cell_y(i);
    const char *rest=there?r.title:"";
    if(kept>>i&1)small_show(i);
    else{rect(x,y,PW,PH,rows&&!there?UI_PAPER:UI_GREY); if(there)number_of(i);}
    for(int k=0;k<2;k++){ if(k)fit(l,17,rest); else rest=line_of(l,17,rest); snprintf(b,sizeof b,"%-17s",l); text(x,y+57+8*k,1,b,dimmed?UI_GREY:UI_INK);}
    if(!rows){rect(x,y+59,PW-14,4,UI_GREY); rect(x,y+67,PW/2,4,UI_GREY);}
}
static const char *grid_keys="q quit";
void grid_mark(const char *rows,int old,int sel,int page){ /* the chosen one: its frame, its words, and the keys */
    row_t r; char a[54],b[54],c[54];
    if(old>=0)frame_of(old,UI_PAPER);
    if(!row_get(rows,sel,&r))return;
    frame_of(sel,UI_INK);
    int box=r.link[0]=='b',music=box||!strncmp(r.link,"https://music",13);
    snprintf(a,sizeof a,"%s%s%s",r.length[0]=='-'?"":r.length,r.length[0]=='-'?"":"  ",r.by);
    snprintf(b,sizeof b,"%-30.30s %-18.18s p%d",fit(c,30,r.title),fit((char[19]){0},18,a),page+1);
    snprintf(c,sizeof c,"%-53s",b); text(1,LCD_H-17,1,c,UI_INK);
    /* songs, albums, artists, playlists have more keys than videos */
    grid_keys=box?"sart type  / search  q quit":music?"e queue  sart type  / search  q quit":"1-9 pick  n next  / search  q quit";
    bar("",grid_keys);
}
void grid_say(const char *s){ bar(s,grid_keys); } /* until the next move */
int grid_draw(const char *rows,int page){ /* everything but the pictures: it can be read and used at once. Returns how many */
    row_t r; int n=0; kept=0;
    while(n<9&&row_get(rows,n,&r))n++;
    if(!n)return 0;
    for(int i=0;i<9;i++)if(!dimmed||i!=4)cell_show(rows,i); /* the box is over the one in the middle */
    if(!dimmed)grid_mark(rows,-1,0,page);
    return n;
}
void grid_wake(const char *rows,int page){ /* it can be used now */
    load_end(); dimmed=0; frame_of(4,0);
    for(int i=0;i<9;i++)cell_show(rows,i);
    grid_mark(rows,-1,0,page);
}
void grid_pic(int i,const unsigned char *jpg,unsigned n){
    if(!thumb_read(jpg,n))return;
    /* a 4:3 picture holds the 16:9 one between two black bars */
    int w=T->w,h=T->h_,used=w*9/16<h?w*9/16:h,top=(h-used)/2;
    for(int y=0;y<PH;y++){
        const uint16_t *from=T->px+(top+y*used/PH)*w;
        for(int x=0;x<PW;x++)T->small[i][y][x]=from[x*w/PW];
    }
    kept|=1u<<i; if(!dimmed||i!=4)small_show(i);
}
/* The chosen picture grows from its place in the grid to where the video will be, over the grid, in a quarter second. */
static void grow(int i){
    uint16_t *out=(uint16_t*)line[0];
    int ox=cell_x(i),oy=cell_y(i),ow=PW,oh=PH;
    uint32_t from=time_us_32(); int t;
    do{
        t=(int)((time_us_32()-from)/1000); if(t>250)t=250;
        int k=256-(250-t)*(250-t)*256/62500; /* fast, then settling */
        int x=cell_x(i)*(256-k)/256,y=(cell_y(i)*(256-k)+TY*k)/256,w=PW+(TW-PW)*k/256,h=PH+(TH-PH)*k/256;
        for(int r=0;r<h;r++){
            const uint16_t *s=T->small[i][r*PH/h];
            for(int c=0;c<w;c++)out[c]=s[c*PW/w];
            lcd_blit(x,y+r,w,1,(const uint8_t*)out);
        }
        /* black where it was and is no longer */
        if(y>oy)rect(ox,oy,ow,y-oy,UI_PAPER);
        if(oy+oh>y+h)rect(ox,y+h,ow,oy+oh-y-h,UI_PAPER);
        if(x>ox)rect(ox,oy,x-ox,oh,UI_PAPER);
        if(ox+ow>x+w)rect(x+w,oy,ox+ow-x-w,oh,UI_PAPER);
        ox=x; oy=y; ow=w; oh=h;
    }while(t<250);
}
/* ---- the loading screen ---- */
/* The bar: red up to where the loading is, and a white piece that never stops running along it. A timer moves it, so it
 * goes on while the Pico is busy with a handshake. It draws only when nothing else is drawing (lcd_busy). */
#define GLINT 32
static int bar_fill,glint,run_x,run_y,run_w=LCD_W; static repeating_timer_t anim; static int animating;
static void piece(int x,int w,int colour){
    uint8_t out[8*3*2]; for(int i=0;i<w*3;i++){out[2*i]=colour>>8; out[2*i+1]=colour;}
    lcd_blit(run_x+x,run_y,w,3,out);
}
static bool move(repeating_timer_t *t){
    if(lcd_busy)return true;
    int tail=(glint+run_w-GLINT)%run_w; piece(glint,8,UI_PAPER); piece(tail,8,tail<bar_fill?UI_INK:UI_GREY);
    glint=(glint+8)%run_w; return true;
}
int loading_screen(void){return loading;}
void load_end(void){if(animating){cancel_repeating_timer(&anim); animating=0;} loading=0; waiting=0;}
static void run_at(int x,int y,int w){ rect(x,y,w,3,UI_GREY); run_x=x; run_y=y; run_w=w; bar_fill=glint=0; animating=add_repeating_timer_ms(-30,move,0,&anim); }
/* The waiting box: the list or grid is drawn at once, empty and grey, and this says what it waits for. It is as wide as
 * the middle column, so the pictures of the other two can come in beside it. status() writes in it. */
#define BX (LCD_W/2-52)
#define BY (LCD_H/2-41)
static void wait_line(int y,const char *s){ char b[18]; int n=strlen(s),l=(16-n)/2; snprintf(b,sizeof b,"%*s%-*s",l,"",16-l,s); text(BX+4+(n&1)*3,y,1,b,UI_INK); }
void wait_say(const char *a,const char *b){ wait_line(BY+9,a); wait_line(BY+21,b); }
void wait_box(void){
    load_end(); rect(BX,BY,104,48,UI_GREY); rect(BX+1,BY+1,102,46,UI_PAPER); run_at(BX+8,BY+37,88); waiting=1;
}
#define STOP_KEYS "esc stops  q quit"
static void way_out(void){ bar("",STOP_KEYS); } /* while something loads */
void grid_wait(const char *rows){ /* rows: the list that is saved, 0 = not known yet */
    load_end(); lcd_bar(0,1,0); kept=0; dimmed=1;
    for(int i=0;i<9;i++)cell_show(rows,i);
    wait_box(); way_out();
}
void load_say(const char *t){ bar(t,STOP_KEYS); }
void load_start(const char *title,int cell){ /* at once: the picture chosen in the grid (cell), or a grey box */
    char b[54],c[54]; load_end();
    has_thumb=cell>=0&&kept>>cell&1;
    if(has_thumb){grow(cell); rect(0,0,LCD_W,TY,UI_PAPER); rect(0,TY+TH,LCD_W,LCD_H-TY-TH,UI_PAPER);}
    else{lcd_bar(0,1,0); rect(0,TY,TW,TH,UI_GREY);}
    plain(b,sizeof b,title,title+strlen(title)); fit(c,52,b); text(4,8,1,c,UI_INK);
    way_out();
    run_at(0,TY+TH,LCD_W); loading=1;
}
void load_step(int to){ /* how far the loading is, in pixels */
    bar_fill=to; for(int x=0;x<to;x+=8)piece(x,to-x<8?to-x:8,UI_INK);
}
#pragma GCC pop_options
