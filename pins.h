/* `pins`: Pinterest pictures. A search, a 3x2 grid, one picture with zoom and pan. No account: the address the website's own search uses; not a promised service, it can change.
 * The answer (400 KB) is read as it arrives, only the pictures' names are kept. A picture's file is kept in memory
 * (`file`) and read again for every view (pjpeg.h): its pixels would not fit. Part of play.c.
 * The memory, all of mem.v in one piece: the view's brightness, the decoder's work (both over the video's pictures), the
 * picture's file, the pins' names and one line. The view's colour and the row notes are in the memory picoos lends. */
#include "pjpeg.h"
#include "ui.h"
#define PINS 60
#define PIN_NAME 48                /* "ab/cd/ef/<32 hex>.jpg" */
#define VW 320
#define VH 240
#define COLOURS (VW*VH/2)          /* two planes, one value for 2x2 dots */
#define PJ_MEM (VW*VH+65024u)       /* brightness, then the decoder's work */
#define FILE_MAX (136*1024u)       /* the biggest 736 px file seen was 124 KB; a bigger one is shown from 474 px */
#define AFTER (PJ_MEM+FILE_MAX)     /* names and a line */
_Static_assert(AFTER+PINS*PIN_NAME+VW*2<=sizeof mem.v&&PINS*PIN_NAME%4==0,"pins do not fit");
static unsigned char *const file=(unsigned char*)&mem+PJ_MEM; static unsigned file_len;
static char (*const pin)[PIN_NAME]=(void*)((unsigned char*)&mem+AFTER); static int npins;
static uint16_t *const pline=(void*)((unsigned char*)&mem+AFTER+PINS*PIN_NAME); /* VW pixels */
static uint8_t *FCB,*FCR; static pj_idx *IDX; static unsigned idx_cap; /* lent */
static void pins_memory(unsigned char *lent,unsigned n){
    FCB=lent; FCR=lent+COLOURS/2; IDX=(pj_idx*)(lent+COLOURS); idx_cap=n-COLOURS;
}
/* ---- the search answer: find each pin's 236 px picture ---- */
static const char PIN_A[]="\"236x\":{\"width\":236,\"height\":",PIN_B[]=",\"url\":\"https://i.pinimg.com/236x/";
static struct {int part; unsigned n; char name[PIN_NAME];} scan;
static int pin_byte(unsigned char c){ /* 1 = the list is full */
    if(scan.part==0){ scan.n=c==PIN_A[scan.n]?scan.n+1:c==PIN_A[0]; if(!PIN_A[scan.n]){scan.part=1; scan.n=0;} }
    else if(scan.part==1){
        if(!scan.n&&c>='0'&&c<='9')return 0;
        if(c!=PIN_B[scan.n]){scan.part=0; scan.n=0;}else if(!PIN_B[++scan.n]){scan.part=2; scan.n=0;}
    }else if(c!='"'){ if(scan.n<PIN_NAME-1)scan.name[scan.n++]=c; else{scan.part=0; scan.n=0;} }
    else{
        scan.name[scan.n]=0; scan.part=0; scan.n=0;
        int i=0; while(i<npins&&strcmp(pin[i],scan.name))i++;
        if(i==npins)strcpy(pin[npins++],scan.name);
    }
    return npins==PINS;
}
static unsigned pin_query(const char *words){ /* the request, at the start of pictures */
    char *req=(char*)pictures; unsigned cap=2048,n;
    n=snprintf(req,cap,"GET /resource/BaseSearchResource/get/?data=%%7B%%22options%%22%%3A%%7B%%22query%%22%%3A%%22");
    for(const unsigned char *w=(const unsigned char*)words;*w&&n<1200;w++){
        if((*w|32)>='a'&&(*w|32)<='z'||*w>='0'&&*w<='9')req[n++]=*w;
        else if(*w!='"'&&*w!='\\')n+=snprintf(req+n,cap-n,"%%%02X",*w);
    }
    n+=snprintf(req+n,cap-n,"%%22%%2C%%22scope%%22%%3A%%22pins%%22%%2C%%22page_size%%22%%3A60%%7D%%2C%%22context%%22%%3A%%7B%%7D%%7D HTTP/1.1\r\n"
        "Host: www.pinterest.com\r\nUser-Agent: Mozilla/5.0\r\nX-Pinterest-PWS-Handler: www/search/[scope].js\r\nConnection: close\r\n\r\n");
    return n;
}
static int pin_fetch(int i,const char *size){
    for(int t=0;t<2;t++){ /* the server may have closed the kept connection: once more on a new one */
        if(!online())return 0;
        if(strcmp(peer,"i.pinimg.com")&&!dial("i.pinimg.com"))continue;
        char req[160]; int n=snprintf(req,sizeof req,"GET /%s/%s HTTP/1.1\r\nHost: i.pinimg.com\r\n\r\n",size,pin[i]);
        if(os->link_send(req,(size_t)n)!=PLAT_OK){shut(); continue;}
        int code=read_head(); const char *cl=code?header("Content-Length:"):NULL; unsigned len=cl?strtoul(cl,NULL,10):0;
        if(!code){shut(); continue;}
        if(code!=200||!len||len>FILE_MAX||hlen-hend>len){shut(); return 0;}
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
/* ---- drawing ---- */
static void pin_push(int x,int y,int w){ /* pline, the screen takes the high byte first */
    for(int i=0;i<w;i++)pline[i]=pline[i]>>8|pline[i]<<8;
    lcd_blit(x,y,w,1,(const uint8_t*)pline);
}
static void busy(const char *s){ bar(s,""); }
static struct {int x,y,w,h,sx,sy,ow,oh,tw,th,vx,vy,next,x0,x1,y1,den;} v; /* where on screen, what of the picture */
#define CW 104
#define CH 112
static int cellx(int i){return (LCD_W-VW)/2+2+i%3*106;}
static int celly(int i){return (LCD_H-VH)/2+1+i/3*114;}
static void cell_frame(int i,int colour){
    int x=cellx(i)-2,y=celly(i)-1;
    rect(x,y,CW+4,1,colour); rect(x,y+CH+1,CW+4,1,colour); rect(x,y,2,CH+2,colour); rect(x+CW+2,y,2,CH+2,colour);
}
#define SUM_BYTES (CW*4*2) /* one row of a cell being added up: red, green, blue, how many */
#define SUM ((uint16_t (*)[4])(pictures+PJ_MEM-SUM_BYTES))
static void cell_row(void *u,int y,const uint16_t *p){ /* every dot of the cell is the average of the picture's dots under it */
    for(int x=0;x<v.ow;x++){ uint16_t *s=SUM[x*v.tw/v.ow]; s[0]+=p[x]>>11; s[1]+=p[x]>>5&63; s[2]+=p[x]&31; s[3]++; }
    int row=y*v.th/v.oh; if(y+1<v.oh&&(y+1)*v.th/v.oh==row)return;
    for(int x=0;x<v.tw;x++){ uint16_t *s=SUM[x]; int n=s[3],h=n/2; pline[x]=(uint16_t)((s[0]+h)/n<<11|(s[1]+h)/n<<5|(s[2]+h)/n); }
    pin_push(v.x,v.y+row,v.tw); memset(SUM,0,SUM_BYTES);
}
static void cell_pic(int i,int at){ /* all of picture `at` in cell i, as big as fits */
    int w,h;
    if(!pin_fetch(at,"236x")||!pj_size(file,file_len,pictures,PJ_MEM,&w,&h)||pj_index(file,file_len,pictures,PJ_MEM,IDX,idx_cap)!=1)return;
    v.tw=w; v.th=h; /* a small one stays as it is */
    if(v.tw>CW){v.tw=CW; v.th=h*CW/w;}
    if(v.th>CH){v.th=CH; v.tw=w*CH/h;}
    if(!v.tw)v.tw=1; if(!v.th)v.th=1;
    int den=8; while(den>1&&(w/den<v.tw||h/den<v.th))den/=2;
    v.ow=(w+den-1)/den; v.oh=(h+den-1)/den;
    v.x=cellx(i)+(CW-v.tw)/2; v.y=celly(i)+(CH-v.th)/2;
    rect(cellx(i),celly(i),CW,CH,UI_PAPER);
    memset(SUM,0,SUM_BYTES);
    pj_draw(file,file_len,IDX,den,0,0,v.ow,v.oh,pictures,PJ_MEM-SUM_BYTES,cell_row,0);
}
/* A new view is made off the screen, so the old one stays until all of it is there: brightness for every dot, colour
 * for every 2x2 (as the file has it), at the start of pictures. The decoder gets what is left. */
#define FY pictures
/* one row of the decoded picture: every screen row that comes from it */
static void view_row(void *u,int y,const uint8_t *yy,const uint8_t *cb,int hb,const uint8_t *cr,int hr,int off){
    for(;v.next<v.y1&&(v.vy+v.next)*v.oh/v.th<=y;v.next++){
        uint8_t *to=FY+v.next*VW;
        for(int i=v.x0;i<v.x1;i++){
            int x=(v.vx+i)*v.ow/v.tw-v.sx; to[i]=yy[x];
            if(!((i|v.next)&1)){
                int at=v.next/2*(VW/2)+i/2;
                FCB[at]=cb?cb[(off+x)>>hb]:128; FCR[at]=cr?cr[(off+x)>>hr]:128;
            }
        }
    }
}
static void view_show(void){ /* the frame, to the screen */
    if(v.x){rect(0,0,v.x,LCD_H,UI_PAPER); rect(v.x+v.w,0,LCD_W-v.x-v.w,LCD_H,UI_PAPER);}
    if(v.y){rect(0,0,LCD_W,v.y,UI_PAPER); rect(0,v.y+v.h,LCD_W,LCD_H-v.y-v.h,UI_PAPER);}
    for(int y=0;y<v.h;y++){
        const uint8_t *yy=FY+y*VW,*cb=FCB+y/2*(VW/2),*cr=FCR+y/2*(VW/2);
        for(int x=0;x<v.w;x+=2){ /* one colour for two dots */
            int b=cb[x/2]-128,c=cr[x/2]-128,dr=(91881*c)>>16,dg=(22554*b+46802*c)>>16,db=(116130*b)>>16;
            for(int i=x;i<x+2&&i<v.w;i++){
                int r=yy[i]+dr,g=yy[i]-dg,bl=yy[i]+db;
                r=r<0?0:r>255?255:r; g=g<0?0:g>255?255:g; bl=bl<0?0:bl>255?255:bl;
                pline[i]=(uint16_t)((r&0xF8)<<8|(g&0xFC)<<3|bl>>3);
            }
        }
        pin_push(v.x,v.y+y,v.w);
    }
}
/* the dots x0..x1-1, y0..y1-1 of the view, into the frame */
static int view_decode(int x0,int y0,int x1,int y1){
    v.x0=x0; v.x1=x1; v.next=y0; v.y1=y1;
    v.sx=(v.vx+x0)*v.ow/v.tw; v.sy=(v.vy+y0)*v.oh/v.th;
    int sw=(v.vx+x1-1)*v.ow/v.tw-v.sx+1,sh=(v.vy+y1-1)*v.oh/v.th-v.sy+1;
    return pj_draw_ycc(file,file_len,IDX,v.den,v.sx,v.sy,sw,sh,pictures+VW*VH,PJ_MEM-VW*VH,view_row,0);
}
/* One step towards (tx,ty), along one side: what stays is moved in the frame, only the new strip is decoded. All
 * positions are even, so the colours (one for 2x2) move with their dots. */
#define STEP 16
#define SIDE_STEP 32 /* a tall strip costs as much to read at 16 dots as at 32 */
static int view_slide(int tx,int ty){
    int dx=tx-v.vx,dy=dx?0:ty-v.vy;
    dx=dx>SIDE_STEP?SIDE_STEP:dx<-SIDE_STEP?-SIDE_STEP:dx; dy=dy>STEP?STEP:dy<-STEP?-STEP:dy;
    int ax=dx<0?-dx:dx,ay=dy<0?-dy:dy;
    for(int y=0;ax&&y<v.h;y++){
        uint8_t *p=FY+y*VW; memmove(p+(dx<0?ax:0),p+(dx>0?ax:0),v.w-ax);
        if(y&1)continue;
        for(int p=0;p<2;p++){uint8_t *c=(p?FCR:FCB)+y/2*(VW/2); memmove(c+(dx<0?ax/2:0),c+(dx>0?ax/2:0),(v.w-ax)/2);}
    }
    if(ay){
        memmove(FY+(dy<0?ay:0)*VW,FY+(dy>0?ay:0)*VW,(v.h-ay)*VW);
        for(int p=0;p<2;p++){uint8_t *c=p?FCR:FCB; memmove(c+(dy<0?ay/2:0)*(VW/2),c+(dy>0?ay/2:0)*(VW/2),(VH/2-ay/2)*(VW/2));}
    }
    v.vx+=dx; v.vy+=dy;
    int r=view_decode(dx>0?v.w-ax:0,dy>0?v.h-ay:0,dx<0?ax:v.w,dy<0?ay:v.h);
    if(r==1)view_show();
    return r;
}
static int view_draw(int w,int h,int tw,int cx,int cy){ /* the picture tw wide, (cx,cy) thousandths of it in the middle */
    int th=h*tw/w; if(th<1)th=1;
    int den=8; while(den>1&&(w+den-1)/den<tw)den/=2;
    v.ow=(w+den-1)/den; v.oh=(h+den-1)/den; v.tw=tw; v.th=th;
    v.w=tw<VW?tw:VW; v.h=th<VH?th:VH;
    v.vx=(int)((int64_t)cx*tw/1000)-v.w/2; v.vy=(int)((int64_t)cy*th/1000)-v.h/2;
    if(v.vx<0)v.vx=0;
    if(v.vx>tw-v.w)v.vx=tw-v.w;
    if(v.vy<0)v.vy=0;
    if(v.vy>th-v.h)v.vy=th-v.h;
    v.x=(LCD_W-v.w)/2; v.y=(LCD_H-v.h)/2; v.vx&=~1; v.vy&=~1; v.den=den;
    int r=view_decode(0,0,v.w,v.h);
    if(r==1)view_show();
    return r;
}
/* one picture, until b: returns the last one shown */
static int view(int at){
    static const char *const sizes[]={"736x","474x","236x"};
    for(;;){
        int w=0,h=0,s=0,got=0;
        busy("loading...");
        for(;s<3&&!got;s++){ /* the biggest that can be read */
            if(!pin_fetch(at,sizes[s])||!pj_size(file,file_len,pictures,PJ_MEM,&w,&h)||pj_index(file,file_len,pictures,PJ_MEM,IDX,idx_cap)!=1)continue;
            int fit=w*VH>h*VW?VW:w*VH/h;
            got=view_draw(w,h,fit,500,500)==1;
        }
        int fit=got&&w*VH<=h*VW?w*VH/h:VW,widths[5],n=1,z=0,cx=500,cy=500;
        widths[0]=fit;
        for(int k=0;got&&k<4;k++){int t=k==0?VW:k==1?VW*3/2:k==2?w:w*3/2; if(t>widths[n-1]&&(k<3||w<600)&&t<=w*3/2)widths[n++]=t;}
        if(!got){lcd_bar(0,1,0); bar("cannot show this one","n next  p previous  b back");}
        int tx=v.vx,ty=v.vy;
        for(;;){
            int c=pin_key(),redraw=0,next;
            while((c=='h'||c=='j'||c=='k'||c=='l')&&(next=pin_key())>=0)c=next; /* a held key must not pile up */
            if(c<0&&(!got||(tx==v.vx&&ty==v.vy))){
                os->sleep(2); continue;
            }
            if(c=='q'||c==3)longjmp(pins_out,1);
            if(c=='b'||c==27||c=='\r'||(c=='d'&&!z)){lcd_bar(0,1,0); return at;}
            if((c==';'||c=='n')&&at+1<npins){at++; break;}
            if((c=='a'||c=='p')&&at){at--; break;}
            if(!got)continue;
            if((c=='f'||c=='+'||c=='=')&&z+1<n){z++; redraw=1;}
            else if((c=='d'||c=='-')&&z){z--; redraw=1;}
            else if(c=='0'&&(z||cx!=500||cy!=500)){z=0; cx=cy=500; redraw=1;}
            else if(c=='h'||c=='l'||c=='j'||c=='k'){ /* 32 dots further than what is shown */
                int across=c=='h'||c=='l',end=(across?v.tw-v.w:v.th-v.h)&~1;
                int to=(across?v.vx:v.vy)+(c=='h'||c=='k'?-32:32);
                to=to<0?0:to>end?end:to;
                if(across){tx=to; ty=v.vy;}else{ty=to; tx=v.vx;}
            }
            if(redraw){busy("..."); view_draw(w,h,widths[z],cx,cy); tx=v.vx; ty=v.vy; continue;}
            if(tx!=v.vx||ty!=v.vy){
                if(view_slide(tx,ty)!=1){tx=v.vx; ty=v.vy;}
                cx=(v.vx+v.w/2)*1000/v.tw; cy=(v.vy+v.h/2)*1000/v.th;
            }
        }
    }
}
static void pins_wait(void){ load_end(); lcd_bar(0,1,0); for(int i=0;i<6;i++)rect(cellx(i),celly(i),CW,CH,UI_GREY); wait_box(); }
static void pins_loop(char *words){ /* never returns */
    for(;;){
        status("searching...");
        pin_search(words);
        if(!npins)pins_fail("nothing found");
        int sel=0,page=0,drawn=0,again=0; unsigned done=0;
        load_end();
        while(!again){
            int first=page*6,n=npins-first<6?npins-first:6;
            if(!drawn){
                drawn=1; rect(cellx(1),celly(0)+CH,CW,2,UI_PAPER);
                for(int i=0;i<6;i++)if(!(done>>i&1))rect(cellx(i),celly(i),CW,CH,i<n?UI_GREY:UI_PAPER);
                char s[16]; snprintf(s,sizeof s,"page %d/%d",page+1,(npins+5)/6);
                bar(s,"enter open  n next  / search  q quit"); cell_frame(sel,UI_INK);
            }
            int c=pin_key(),to=sel,pick=-1,turn=0;
            if(c=='q'||c==27||c==3)longjmp(pins_out,1);
            else if(c=='/'){ /* new words, here: Wi-Fi is up */
                query[0]=3; query[1]=0; pin_ask(words); pins_wait(); again=1;
            }
            else if((c==';'||c=='n')&&first+6<npins)turn=1;
            else if((c=='a'||c=='p')&&page)turn=-1;
            else if(c>='1'&&c<'1'+n)pick=c-'1';
            else if(c=='f'||c=='\r'||c=='\n')pick=sel;
            else if(c=='h'){ if(sel)to=sel-1; else if(page){turn=-1; to=5;} }
            else if(c=='l'){ if(sel+1<n)to=sel+1; else if(first+6<npins){turn=1; to=0;} }
            else if(c=='k'&&sel>=3)to=sel-3;
            else if(c=='j'&&sel+3<n)to=sel+3;
            if(turn){ page+=turn; sel=to==sel?0:to; lcd_bar(0,1,0); drawn=0; done=0; continue; }
            if(to!=sel){cell_frame(sel,UI_PAPER); cell_frame(to,UI_INK); sel=to;}
            if(pick>=0){ int at=view(first+pick); page=at/6; sel=at%6; drawn=0; done=0; continue; }
            if(c<0){ /* no key waiting: the next picture */
                int i=0; while(i<n&&done>>i&1)i++;
                if(i<n){cell_pic(i,first+i); done|=1u<<i;}else os->sleep(2);
            }
        }
    }
}
