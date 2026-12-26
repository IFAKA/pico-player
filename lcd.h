/* ILI9341, 4-wire SPI. The wire itself is behind lcd_io_*. */
#ifndef PICOOS_LCD_H
#define PICOOS_LCD_H

#include <stddef.h>
#include <stdint.h>

/* The screen's size, landscape: change these two for another screen (and lcd_init, if its chip differs). */
#define LCD_W 320
#define LCD_H 240
_Static_assert(LCD_W>=320&&LCD_H>=240,"the grid and the controls are drawn for 320x240 or bigger");

void lcd_io_reset(void);      /* pulses RST */
void lcd_io_sleep(int ms);
/* one command byte (DC low), then n data bytes (DC high), CS low around both */
void lcd_io_cmd(uint8_t cmd, const uint8_t *data, size_t n);

void lcd_init(void); /* leaves the screen black and on */
/* px: w*h RGB565 pixels, high byte first */
void lcd_blit(int x, int y, int w, int h, const uint8_t *px);

extern volatile int lcd_busy;
void bar(const char *left,const char *keys); /* the one bar, last row (grid.h) */

#endif
