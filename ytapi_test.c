/* Mac check: cc -Wall -Wextra -fsanitize=address,undefined ytplayer_test.c -o /tmp/y && /tmp/y [player.json]
 * With a file (the real answer of /player) it prints the url found for itag 160, else only the built-in cases run. */
#include <stdio.h>
#include <stdlib.h>
#include "ythttp.h"
#include "ytjson.h"
#include "ytplayer.h"
#include "ytsearch.h"
#include "tracks.h"
static const char *query="words";
static int keep; static char all[11776];
static int fails;
static char *search; static int page; /* set: run the search parser, writing its rows there */
/* wrap json in an HTTP head (chunked or not), cut into random chunks, feed in random pieces; returns ytp_feed's last answer */
static int run(const char *head,const char *json,int chunked,unsigned seed){
    size_t n=strlen(json),cap=n*2+4096,w=0; unsigned char *buf=malloc(cap); srand(seed);
    w+=(size_t)snprintf((char*)buf,cap,"%s\r\n",head);
    if(chunked){
        for(size_t i=0;i<n;){ size_t k=1+rand()%(n-i<1500?n-i:1500); w+=(size_t)snprintf((char*)buf+w,cap-w,"%zx\r\n",k); memcpy(buf+w,json+i,k); w+=k; memcpy(buf+w,"\r\n",2); w+=2; i+=k; }
        memcpy(buf+w,"0\r\n\r\n",5); w+=5;
    }else{ memcpy(buf+w,json,n); w+=n; }
    if(search){yts_start(search,4096,page,query); if(keep){ys.all=all; ys.allcap=sizeof all; all[0]=0;}} else ytp_reset();
    int r=0;
    for(size_t i=0;i<w&&r==0;){ size_t k=1+rand()%97; if(k>w-i)k=w-i; r=search?yts_feed(buf+i,(unsigned)k):ytp_feed(buf+i,(unsigned)k); i+=k; }
    free(buf); return r;
}
static void expect(const char *name,const char *head,const char *json,int chunked,int want,const char *url){
    for(unsigned seed=1;seed<=40;seed++){
        int r=run(head,json,chunked,seed);
        if(r!=want||(want==1&&strcmp(ytp_url,url))){printf("FAIL %s seed %u: got %d '%s'\n",name,seed,r,ytp_url); fails++; return;}
    }
    printf("ok   %s\n",name);
}
int main(int argc,char **argv){
    const char *ok="HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Type: application/json\r\n";
    const char *plain="HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n";
    const char *j1="{\"playabilityStatus\":{\"status\":\"OK\"},\"videoDetails\":{\"thumbnail\":{\"thumbnails\":[{\"url\":\"http://x/t.jpg\",\"width\":1}]}},"
        "\"streamingData\":{\"formats\":[{\"itag\":18,\"url\":\"https://a/18\"}],\"adaptiveFormats\":["
        "{\"itag\":133,\"url\":\"https://a/133\",\"initRange\":{\"start\":\"0\",\"end\":\"739\"}},"
        "{\"itag\":160,\"url\":\"https://r1.example/videoplayback?a=1\\u0026b=2\\u0026c=x%2Fy\\/z\",\"mimeType\":\"video/mp4; codecs=\\\"avc1.4d400b\\\"\",\"initRange\":{\"start\":\"0\",\"end\":\"739\"}},"
        "{\"itag\":139,\"url\":\"https://a/139\"}]}}";
    const char *j2="{\"streamingData\":{\"adaptiveFormats\":[{\"url\":\"https://a/133\",\"itag\":133},{\"bitrate\":123,\"url\":\"https://r1/160\",\"itag\":160,\"x\":{\"url\":\"nested\"}}]}}";
    const char *j3="{\"streamingData\":{\"adaptiveFormats\":[{\"itag\":133,\"url\":\"https://a/133\"},{\"itag\":139,\"url\":\"https://a/139\"}]}}";
    const char *j4="{\"streamingData\":{\"adaptiveFormats\":[{\"itag\":160}, {\"itag\":139,\"url\":\"https://a/139\"}]}}";
    expect("chunked, unicode escapes, nested objects",ok,j1,1,1,"https://r1.example/videoplayback?a=1&b=2&c=x%2Fy/z");
    expect("not chunked",plain,j1,0,1,"https://r1.example/videoplayback?a=1&b=2&c=x%2Fy/z");
    expect("url before itag, nested url ignored",ok,j2,1,1,"https://r1/160");
    expect("no itag 160: not found",ok,j3,1,-1,"");
    expect("itag 160 without a url, next object's url not taken",ok,j4,1,-1,"");
    expect("HTTP 403",  "HTTP/1.1 403 Forbidden\r\nContent-Type: x\r\n",j1,1,-1,"");
    { /* a video with its sound here: two formats, in any order; a dubbed voice is not the sound */
        static const char v[]="{\"itag\":160,\"url\":\"https://r1/160\"}",d[]="{\"itag\":140,\"url\":\"https://r1/140?xtags=acont%3Ddubbed-auto\"}",o[]="{\"itag\":140,\"url\":\"https://r1/140?xtags=acont%3Doriginal\"}";
        const char *order[][4]={{v,d,o,o},{d,o,d,v},{o,o,v,d},{v,d,d,d}}; int bad=0;
        for(int i=0;i<4;i++)for(unsigned seed=1;seed<=40;seed++){
            char j[600]; snprintf(j,sizeof j,"{\"streamingData\":{\"adaptiveFormats\":[%s,%s,%s,%s]}}",order[i][0],order[i][1],order[i][2],order[i][3]);
            ytp_itag2=140; int r=run(ok,j,1,seed); const char *first=i==1||i==2?"https://r1/140?xtags=acont%3Doriginal":"https://r1/160",*second=i==1||i==2?"https://r1/160":"https://r1/140?xtags=acont%3Doriginal";
            if(!ytp_kept||strcmp(ytp_kept,first)||r!=(i==3?-1:1)||(i<3&&strcmp(ytp_url,second)))bad++;
            free(ytp_kept); ytp_kept=0; ytp_itag2=ytp_kept_itag=0;
        }
        if(bad){printf("FAIL picture and sound addresses (%d)\n",bad); fails++;} else puts("ok   picture and sound addresses, any order, no dubbed voice");
    }
    char req[4096]; int n=ytp_request(req,sizeof req,"dQw4w9WgXcQ");
    if(n<=0||!strstr(req,"\"videoId\":\"dQw4w9WgXcQ\"")||!strstr(req,"POST /youtubei/v1/player")){printf("FAIL request\n"); fails++;} else printf("ok   request (%d bytes)\n",n);
    n=yts_request(req,sizeof req,"say \"hi\" \\ x"); if(n<=0||!strstr(req,"\"query\":\"say \\\"hi\\\" \\\\ x\"")||!strstr(req,"/youtubei/v1/search")){printf("FAIL search request\n"); fails++;} else printf("ok   search request\n");
    n=yts_request(req,sizeof req,"la ni\xC3\xB1" "a"); if(n<=0||!strstr(req,"\"query\":\"la ni\xC3\xB1" "a\"")){printf("FAIL search with a Spanish letter\n"); fails++;} else printf("ok   search with a Spanish letter\n");
    n=yts_request(req,sizeof req,"ni\xC3"); if(n<=0||!strstr(req,"\"query\":\"ni\"")){puts("FAIL search cut in the middle of a letter"); fails++;} else puts("ok   search cut in the middle of a letter");
    if(ytp_request(req,40,"dQw4w9WgXcQ")){printf("FAIL request must not overflow\n"); fails++;}
    if(argc>1){
        FILE *f=fopen(argv[1],"rb"); if(!f){perror(argv[1]); return 2;}
        fseek(f,0,SEEK_END); long sz=ftell(f); rewind(f); char *json=malloc(sz+1); if(fread(json,1,sz,f)!=(size_t)sz)return 2; json[sz]=0; fclose(f);
        int r=run(ok,json,1,7); printf("real file (%ld bytes): %d\n%s\n",sz,r,r==1?ytp_url:""); if(r!=1)fails++;
    }
    { /* search: rows for page 0 and page 1 from a small answer, then the real one */
        static char rows[4096]; search=rows;
        const char *s1="{\"contents\":[{\"compactVideoRenderer\":{\"videoId\":\"AAAAAAAAAAA\",\"title\":{\"runs\":[{\"text\":\"One \\ud83d\\udcda two\"},{\"text\":\" three\"}]},"
            "\"lengthText\":{\"runs\":[{\"text\":\"3:21\"}],\"accessibility\":{\"label\":\"3 minutes\"}},\"viewCountText\":{\"runs\":[{\"text\":\"12,899\"}]},\"shortBylineText\":{\"runs\":[{\"text\":\"Chan\"}]}}},"
            "{\"compactVideoRenderer\":{\"videoId\":\"LIVELIVELIV\",\"title\":{\"runs\":[{\"text\":\"live\"}]},\"viewCountText\":{\"runs\":[{\"text\":\"5 watching\"}]}}},"
            "{\"compactVideoRenderer\":{\"title\":{\"runs\":[{\"text\":\"Q \\\"x\\\"\"}]},\"lengthText\":{\"runs\":[{\"text\":\"1:02:03\"}]},\"videoId\":\"B-_BBBBBBBB\"}}]}";
        page=0; int r=run(ok,s1,1,3); yts_finish();
        if(r!=-1||strcmp(rows,"    3:21 One two three\x1f" "Chan\thttps://www.youtube.com/watch?v=AAAAAAAAAAA\n 1:02:03 Q \"x\"\x1f\thttps://www.youtube.com/watch?v=B-_BBBBBBBB\n")){printf("FAIL search small: %d\n%s",r,rows); fails++;}
        else printf("ok   search: titles joined, emoji dropped, live skipped, keys in any order\n");
        page=1; r=run(ok,s1,1,4); yts_finish(); if(rows[0]){printf("FAIL search page 1 must be empty: %s",rows); fails++;} else printf("ok   search page 1 of a short answer is empty\n");
        { /* a song: columns of runs, the dot as UTF-8 and as an escape */
            const char *m="{\"a\":[{\"musicResponsiveListItemRenderer\":{\"flexColumns\":[{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":[{\"text\":\"Song\"}]}}},"
                "{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":[{\"text\":\"Art\"},{\"text\":\" \xe2\x80\xa2 \"},{\"text\":\"25/8\"},{\"text\":\" \\u2022 \"},{\"text\":\"6:08\"}]}}}],"
                "\"menu\":{\"text\":\"mix\"},\"playlistItemData\":{\"videoId\":\"JseJETvMtHY\"}}}]}";
            query="\x02"; page=0; run(ok,m,1,5); yts_finish(); query="words";
            if(strcmp(rows,"    6:08 Song\x1f" "Art\thttps://music.youtube.com/watch?v=JseJETvMtHY\n")){printf("FAIL music row: %s",rows); fails++;} else printf("ok   music row\n");
            char two[400],ti[44],by[28],le[12],nx[64];
            snprintf(two,sizeof two,"%s    1:00 B\thttps://music.youtube.com/watch?v=BBBBBBBBBBB\n\x01" "1",rows);
            track_find(two,"JseJETvMtHY",ti,sizeof ti,by,sizeof by,le,sizeof le,nx,sizeof nx);
            if(strcmp(ti,"Song")||strcmp(by,"Art")||strcmp(le,"6:08")||strcmp(nx,"https://music.youtube.com/watch?v=BBBBBBBBBBB")){printf("FAIL track: %s|%s|%s|%s\n",ti,by,le,nx); fails++;} else printf("ok   track and the one after it\n");
        }
        for(int i=3;i+1<argc;i+=2){ /* pairs: a query and the real answer to it */
            FILE *f=fopen(argv[i+1],"rb"); if(!f){perror(argv[i+1]); return 2;}
            fseek(f,0,SEEK_END); long sz=ftell(f); rewind(f); char *json=malloc(sz+1); if(fread(json,1,sz,f)!=(size_t)sz)return 2; json[sz]=0; fclose(f);
            query=argv[i]; page=0; keep=argv[i][1]==6; r=run(ok,json,1,9); int n=yts_finish();
            if(keep){int c=0; for(char *q=all;(q=strchr(q,10));q++)c++; printf("whole list: %d songs, %u bytes\n",c,ys.alln); keep=0;}
            printf("== %s: %d, %d rows, found %d %.*s\n%s",argv[i+1],r,n,ys.found,(int)ys.idl,ys.id,n?rows:""); if(!n&&!ys.found)fails++;
            query="words"; free(json);
        }
        {
            const char *l="    1:00 a\thttps://music.youtube.com/watch?v=AAAAAAAAAAA\n       - alb\tb:MPREb_1234567890\n    1:00 c\thttps://music.youtube.com/watch?v=CCCCCCCCCCC\n\x01" "1";
            char a[64],b[64],c[64]; int bad=0;
            track_step(l,"AAAAAAAAAAA",TRACK_NEXT,0,a,64); track_step(l,"CCCCCCCCCCC",TRACK_PREV,0,b,64);
            track_step(l,"CCCCCCCCCCC",TRACK_NEXT,0,c,64); bad|=c[0]!=0;
            if(bad||!strstr(a,"CCCCCCCCCCC")||!strstr(b,"AAAAAAAAAAA")){printf("FAIL steps %s|%s|%s\n",a,b,c); fails++;} else printf("ok   next and previous pass over albums\n");
            static char many[4000]; unsigned n=0;
            for(int i=0;i<40;i++)n+=(unsigned)snprintf(many+n,sizeof many-n,"    1:00 s\thttps://music.youtube.com/watch?v=SONG%07d\n",i);
            for(unsigned seed=1;seed<50;seed+=7){ /* shuffled: all 40 once, and previous goes back */
                char at[64],next[64],prev[64]; int seen[40]={0},ok=1;
                track_step(many,"-----------",TRACK_FIRST,seed,at,64);
                for(int i=0;i<40&&at[0];i++){
                    int k=atoi(at+strlen(at)-7); ok&=!seen[k]++;
                    track_step(many,at+strlen(at)-11,TRACK_NEXT,seed,next,64);
                    if(next[0]){ track_step(many,next+strlen(next)-11,TRACK_PREV,seed,prev,64); ok&=!strcmp(prev,at); }
                    else ok&=i==39;
                    strcpy(at,next);
                }
                if(!ok){printf("FAIL shuffle seed %u\n",seed); fails++; break;}
            }
            printf("ok   shuffle checked\n");
        }
        if(argc==3){
            FILE *f=fopen(argv[2],"rb"); if(!f){perror(argv[2]); return 2;}
            fseek(f,0,SEEK_END); long sz=ftell(f); rewind(f); char *json=malloc(sz+1); if(fread(json,1,sz,f)!=(size_t)sz)return 2; json[sz]=0; fclose(f);
            for(page=0;page<3;page++){ r=run(ok,json,1,9); int n=yts_finish(); printf("real search page %d (%ld bytes): %d, %d rows\n%s",page,sz,r,n,rows); if((page==0&&n!=9)||(page==2&&n))fails++; }
            free(json);
        }
        search=NULL;
    }
    { /* the song behind an album's video upload */
        const char *r=" 4:36 Give Life Back to Music\x1f" "Daft Punk\thttps://music.youtube.com/watch?v=SONGSONG111\n"
                      " 4:09 Get Lucky (feat. Pharrell Willia\x1f" "Daft Punk\thttps://music.youtube.com/watch?v=SONGSONG222\n";
        char out[12];
        track_song(r,"VIDEOVIDEO1","Give Life Back to Music","Daft Punk",out); if(strcmp(out,"SONGSONG111")){printf("FAIL song version %s\n",out); fails++;}
        track_song(r,"VIDEOVIDEO2","Get Lucky (Official Audio) (feat. Pharr","Daft Punk",out); if(strcmp(out,"SONGSONG222")){printf("FAIL song version, cut title %s\n",out); fails++;}
        track_song(r,"SONGSONG222","Get Lucky","Daft Punk",out); if(strcmp(out,"SONGSONG222")){printf("FAIL already a song %s\n",out); fails++;}
        track_song(r,"VIDEOVIDEO4","Give Life Back to Music","",out); if(strcmp(out,"VIDEOVIDEO4")){printf("FAIL no artist %s\n",out); fails++;}
        track_song(r,"VIDEOVIDEO3","Give Life Back to Music","Someone Else",out); if(strcmp(out,"VIDEOVIDEO3")){printf("FAIL other artist %s\n",out); fails++;}
    }
    printf(fails?"FAILED\n":"all ok\n"); return fails!=0;
}
