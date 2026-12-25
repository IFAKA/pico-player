/* Mac check of box.h:  cc -I. -I../os/src -o box_test box_test.c ../os/src/keys.c && ./box_test */
#include <stdio.h>
#include "box.h"
static const char *in; /* what the keyboard sends */
static int byte(int ms){(void)ms; return *in?(unsigned char)*in++:-1;}
static int last; /* what box_typed said to the last key */
static const char *typed(const char *bytes,unsigned cap){
    static char w[96]; w[0]=0; in=bytes; last=0;
    for(int k;!last&&(k=keys_read(byte))!=KEY_EOF;)last=box_typed(w,cap,k);
    return w;
}
static int bad;
static void ok(const char *what,int good){printf("%s %s\n",good?"ok  ":"FAIL",what); bad|=!good;}
static int same(const char *bytes,const char *words){return !strcmp(typed(bytes,95),words);}
static int draws(const char *words,const uint8_t *want){const char *t=words; return !memcmp(letter(&t),want,5)&&!*t;}
int main(void){
    ok("plain letters",same("la luna","la luna"));
    ok("Alt+n is a Spanish letter",same("la ni\033na","la ni\xC3\xB1" "a"));
    ok("Alt+1 is the turned !",same("\0331ay","\xC2\xA1" "ay"));
    ok("Backspace takes a whole letter",same("ni\033n\x7F","ni"));
    ok("Backspace on nothing",same("\x7F","")&&!last);
    ok("Ctrl-W takes a word",same("una ma\033nana\027","una "));
    ok("Ctrl-U takes all",same("una ma\033nana\025",""));
    ok("arrows do nothing",same("a\033[Db","ab"));
    ok("Enter ends",same("sol\rx","sol")&&last==1);
    ok("Esc leaves",same("sol\033","sol")&&last==-1);
    ok("full: no letter",!strcmp(typed("abcd",4),"abc"));
    ok("full: no half letter",!strcmp(typed("ab\033n",4),"ab"));
    ok("the tail starts at a letter",!strcmp(box_tail("a\xC3\xB1" "bc",3),"\xC3\xB1" "bc"));
    ok("the tail of a short one is all of it",!strcmp(box_tail("\xC3\xB1" "b",25),"\xC3\xB1" "b"));
    ok("draws a plain letter",draws("a",font5x7['a'-' ']));
    ok("draws a Spanish letter",draws("\xC3\xB1",font_extra[0]));
    ok("draws ? for what the font lacks",draws("\xE2\x82\xAC",font5x7['?'-' ']));
    puts(bad?"FAILED":"all ok"); return bad;
}
