/* Flash layout. picoos keeps its files from 1 MB up, and the Wi-Fi name and password at 3 MB. */
#define URL_AT 0x301000u     /* "URL1" + address: fetch this on the next start (written by picoos) */
#define RET_AT 0x302000u     /* "RET2", page digit, search words: the list the player returns to (written by picoos) */
#define QUE_AT 0x303000u     /* the queue: page 0 "QUE1", the queued song now playing (a row), where the list goes on after it; then the waiting rows */
#define ALL_AT 0x304000u     /* every song of the album or playlist last opened: page 0 "ALL1" and its search words, then rows */
#define ALL_SIZE 0x3000u
#define RET_MAGIC 0x79743d33u /* in watchdog scratch 1: picoos shows that list again */
#define NET_AT_OFF 0x300000u /* written by picoos */
/* 0x30F000: the last router, channel and address (wifi_fast.h, the same file in all three) */
#define PLAYER_AT 0x310000u   /* this player; picoos jumps to it */
#define PLAY_MAGIC 0x79743d31u /* in watchdog scratch 0: start the player, not picoos */
#define IN_FLASH(off) ((const unsigned char *)(XIP_BASE+(off)))
extern int is_music; /* the address is a music.youtube.com one: sound first, the picture is the cover */
extern char track_title[44],track_by[28],track_next[64]; /* from the saved list; empty for a link typed by hand */
#define RET_SEARCH 0x79743d32u /* in watchdog scratch 1: picoos asks for a new search */
void stream_next(void);          /* restart the player on the next song of the list; returns if there is none */
void stream_prev(void);          /* the same, one back */
void stream_ended(void);         /* a song ran out: repeat it, or go on */
const char *stream_mode(int key);/* 'r' repeat, 's' shuffle: change it, and say what it is now */
void stream_about(int key);      /* 'a' album, 'i' artist of the song: show it as a list */
void low_power(void);            /* a slower clock: all the cover needs */
int stream_asks(void);           /* this start is the search box */
void stream_search(void);
void stream_sound(void);         /* tell the computer which song this is: it may have connected in the middle */
void stream_grid(void); /* restart into the video grid, if the saved list is one */
int grid_draw(const char *rows,int page),grid_link(const char *rows,int i,char *out,unsigned cap);
void grid_mark(const char *rows,int old,int sel,int page),grid_pic(int i,const unsigned char *jpg,unsigned n);
int kb_asleep(void);             /* there is a Bluetooth keyboard, and it is not connected */
void grid_wait(const char *rows),grid_wake(const char *rows,int page),list_wait(void),wait_box(void);
void wait_say(const char *a,const char *b),load_say(const char *t);
void load_start(const char *title,int cell),load_step(int to),load_end(void);
int loading_screen(void);        /* restart into the search box */
void box_draw(int music,const char *words,int up);
int box_key(char *words,unsigned cap,int *changed);
#define PICTURES 221184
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
