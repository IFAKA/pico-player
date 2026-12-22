/* Speed test without Wi-Fi: the same player, fed from a clip inside the program (cmake -DBENCH=clip.mp4). */
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "store.h"
__asm__(".section .rodata\n.global clip,clip_end\nclip: .incbin \"" BENCH "\"\nclip_end:\n.previous");
extern const unsigned char clip[],clip_end[];
volatile int want; unsigned stream_reconnects; static unsigned at;
void stream_open(void){uint32_t i=save_and_disable_interrupts(); flash_range_erase(URL_AT,FLASH_SECTOR_SIZE); restore_interrupts(i);}
void stream_poll(void){}
void stream_idle(void){}
void stream_seek(unsigned b){at=b;}
int stream_get(void *d,unsigned n){if(want||at+n>(unsigned)(clip_end-clip))return 0; memcpy(d,clip+at,n); at+=n; return 1;}
