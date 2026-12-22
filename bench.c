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

/* where the decoder's time goes: core 1 notes its own place in the code 10,000 times a second, one count per 64 bytes */
#include <stdio.h>
#include "hardware/exception.h"
#include "hardware/structs/systick.h"
static uint16_t hits[2][15400];
__attribute__((used)) static void sample(uint32_t *sp){uint32_t pc=sp[6]; int r=pc>>28==2; uint32_t i=(pc-(r?0x20000000:0x10310000))>>6; if(i<15400)hits[r][i]++;}
static void __attribute__((naked)) tick(void){__asm__("tst lr,#4\nite eq\nmrseq r0,msp\nmrsne r0,psp\nb sample");}
void prof_start(void){exception_set_exclusive_handler(SYSTICK_EXCEPTION,tick); systick_hw->rvr=14999; systick_hw->cvr=0; systick_hw->csr=7;}
void prof_print(void){for(int r=0;r<2;r++)for(int i=0;i<15400;i++)if(hits[r][i])printf("@%x %u\n",(unsigned)((r?0x20000000:0x10310000)+i*64),hits[r][i]);}
