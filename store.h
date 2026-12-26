/* Flash layout. picoos keeps its files from 1 MB up, and the Wi-Fi name and password at 3 MB. */
#define URL_AT 0x301000u     /* "URL1" + address: fetch this on the next start (written by picoos) */
#define RET_AT 0x302000u     /* "RET2", page digit, search words: the list the player returns to */
#define QUE_AT 0x303000u     /* the queue: page 0 "QUE1", the queued song now playing (a row), where the list goes on after it; then the waiting rows */
#define ALL_AT 0x304000u     /* every song of the album or playlist last opened: page 0 "ALL1" and its search words, then rows */
#define ALL_SIZE 0x3000u
#define NET_AT_OFF 0x300000u /* written by picoos */
/* 0x30F000: the last router, channel and address (wifi_fast.h, the same file in all three) */
#define PLAYER_AT 0x310000u   /* this player; picoos jumps to it */
#define PLAY_MAGIC 0x79743d31u /* in watchdog scratch 0: start the player, not picoos */
#define IN_FLASH(off) ((const unsigned char *)(XIP_BASE+(off)))
extern int is_music; /* the address is a music.youtube.com one: sound first, the picture is the cover */
extern int song_on;  /* headphones are paired: the song's sound is decoded here (song.h), not on the computer */
extern int film;     /* 1: a video whose sound goes to the headphones, 2: it did, now it is silent here (film_lose) */
void *film_memory(void **speaker,int *size); /* the sound decoder's and the speaker's, from the heap: 0 = none left */
void film_free(void);
#ifndef PIECE /* turns.h, for play.c: track 1 is the sound */
#define PIECE 4096u
int turns_over(int t); void turns_go(int t,unsigned byte); unsigned turns_have(int t),turns_at(int t); void turns_take(int t,void *to,unsigned n);
int film_silent(void); /* the server gives no sound */
#endif
void *song_speaker(int *size);   /* what waits for the headphones lives in the part of pictures[] no song screen uses */
void song_cover(const unsigned char *jpg,unsigned n);
int stream_song_move(int how);   /* core 0, core 1 parked: 1 next, -1 previous, 0 it ran out. 1 = it is loading, 0 = there is none */
extern char track_title[44],track_by[28],track_next[64]; /* from the saved list; empty for a link typed by hand */
void stream_next(void);          /* restart the player on the next song of the list; returns if there is none */
void stream_prev(void);          /* the same, one back */
void stream_ended(void);         /* a song ran out: repeat it, or go on */
int stream_volume(int step);     /* of the headphones: tens up or down (0 = as it was), returns percent */
const char *stream_mode(int key);/* 'r' repeat, 's' shuffle: change it, and say what it is now */
void stream_about(int key);      /* 'a' album, 'i' artist of the song: show it as a list */
void low_power(void);            /* a slower clock: all the cover needs */
int stream_asks(void);           /* this start is the search box */
void stream_search(void);
void stream_sound(void);         /* tell the computer which song this is: it may have connected in the middle */
void stream_grid(void); /* restart into the grid with the saved list, if there is one */
int grid_draw(const char *rows,int page),grid_link(const char *rows,int i,char *out,unsigned cap);
void grid_mark(const char *rows,int old,int sel,int page),grid_pic(int i,const unsigned char *jpg,unsigned n);
int kb_asleep(void);             /* there is a Bluetooth keyboard, and it is not connected */
void grid_wait(const char *rows),grid_wake(const char *rows,int page),grid_say(const char *s),grid_words(const char *rows,int i,char title[108],char by[30]),wait_box(void);
void wait_say(const char *a,const char *b),load_say(const char *t);
void load_start(const char *title,int cell),load_step(int to),load_end(void);
int loading_screen(void);        /* restart into the search box */
void box_draw(int music,const char *words,int up);
int box_key(char *words,unsigned cap,int *changed);
#define PICTURES 221184
#define NAL_MAX 18432 /* the biggest compressed picture seen at 144p is 16350 */
extern unsigned char nal[NAL_MAX+8]; /* where a video's next picture gathers; Pinterest plays none and keeps its names there */
extern unsigned char pictures[PICTURES]; /* the video decoder's memory; free while there is no video */
void rect(int x,int y,int w,int h,int colour);
void text(int x,int y,int scale,const char *s,int colour);
void stream_open(void);          /* core 0: join, ask for the video, return at its first byte */
void stream_poll(void);          /* core 0: keep the network moving */
extern unsigned stream_reconnects; /* how many times the connection was opened again */
int stream_get(void *,unsigned); /* core 1: 0 = the video ended */
void back_to_os(void);  /* restart into picoos */
void check_quit(void);  /* back_to_os() if q was typed */
void lcd_bar(int done,int total,int colour);
void stream_seek(unsigned byte); /* core 0, while core 1 is parked: continue from this byte of the file */
void stream_idle(void); /* core 0: nothing is wrong, the player is paused */
void notice(const char *); /* no picture: one centred line, big */
void status(const char *); /* a short word on the screen above the picture; "" clears it */
void back_after_error(void); /* back to the list if there is one, else to picoos */
