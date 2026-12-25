/* The words of the search box: UTF-8, as picoos hands them over and YouTube takes them. The keys and the letters are
 * picoos's, so Alt+n, Alt+a ... write ñ, á ... here too. Nothing of the Pico in it: box_test.c runs it on the Mac. */
#ifndef BOX_H
#define BOX_H
#include <string.h>
#include "plat.h" /* this one and the next three: picoos's */
#include "keys.h"
#include "glyphs.h"
#include "font5x7.h"
static void cut_word(char *w){ size_t n=strlen(w); while(n&&w[n-1]==' ')n--; while(n&&w[n-1]!=' ')n--; w[n]=0; }
static int box_typed(char *w,unsigned cap,int k){ /* one key: 1 Enter, -1 leave */
    size_t n=strlen(w);
    if(k==KEY_ENTER)return 1;
    if(k==3||k==27)return -1;
    if(k==KEY_BACKSPACE){ if(n)do n--; while(n&&(w[n]&0xC0)==0x80); w[n]=0; }
    else if(k==21)w[0]=0;
    else if(k==23)cut_word(w);
    else if(k>=KEY_LETTER||(k>=32&&k<127)){
        char t[3]; int m=glyph_utf8(k>=KEY_LETTER?k-KEY_LETTER:k,t);
        if(n+m<cap){memcpy(w+n,t,m); w[n+m]=0;}
    }
    return 0;
}
static const char *box_tail(const char *w,int letters){ /* the last ones: what fits on the screen */
    const char *p=w+strlen(w);
    for(;letters&&p>w;letters--)do p--; while(p>w&&(*p&0xC0)==0x80);
    return p;
}
static const uint8_t *letter(const char **t){ /* the picture of one letter, and t goes on to the next */
    int c=(unsigned char)*(*t)++,u=(c&3)<<6;
    if(c<0x80)return font5x7[c<' '||c>'~'?0:c-' '];
    for(;(**t&0xC0)==0x80;(*t)++)u|=**t&63;
    c=c==0xC2||c==0xC3?glyph_code(u):0;
    return c?font_extra[c-1]:font5x7['?'-' '];
}
#endif
