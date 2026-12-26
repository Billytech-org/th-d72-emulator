/* lcd.c -- TH-D72 LCD: ST7565 / S1D15xxx-compatible dot-matrix controller on an 8080-style
   parallel bus (firmware 0x96764/0x9679c). Our own code.
   P3 = D0..D7, P4.0 = A0 (0 command / 1 data), P4.1 = /WR (latched on rising edge),
   P4.2 = /CS, P4.3 = /RES. Display RAM: 9 pages x 132 columns (page 8 = icon row). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef D72_WEB
#include <zlib.h>
#endif
#include <stdio.h>
#include "d72hw.h"

#define COLS 132
#define PAGES 9
static unsigned char ram[PAGES][COLS];
static int page, col, start_line, adc, comrev, reverse, allon, dispon, contrast = 0x20, arg_pending;
static int rmw, rmw_col, last_p4 = 0xff;
unsigned long lcd_cmds, lcd_data; static int minc = 999, maxc = -1, maxp = -1;
FILE *lcd_log;
extern unsigned char d72_lcd_p3 (void);

static void cmd (int c)
{
  lcd_cmds++;
  if (lcd_log && lcd_cmds < 4000) fprintf (lcd_log, "C %02x\n", c);
  if (arg_pending) { if (arg_pending == 0x81) contrast = c & 0x3f; arg_pending = 0; return; }
  if (c == 0xae || c == 0xaf) dispon = c & 1;
  else if ((c & 0xc0) == 0x40) start_line = c & 0x3f;
  else if ((c & 0xf0) == 0xb0) page = c & 0x0f;
  else if ((c & 0xf0) == 0x10) col = (col & 0x0f) | ((c & 0x0f) << 4);
  else if ((c & 0xf0) == 0x00) col = (col & 0xf0) | (c & 0x0f);
  else if (c == 0xa0 || c == 0xa1) adc = c & 1;
  else if (c == 0xa6 || c == 0xa7) reverse = c & 1;
  else if (c == 0xa4 || c == 0xa5) allon = c & 1;
  else if (c == 0xc0 || c == 0xc8) comrev = (c >> 3) & 1;
  else if (c == 0xe0) { rmw = 1; rmw_col = col; }
  else if (c == 0xee) { rmw = 0; col = rmw_col; }
  else if (c == 0xe2) { start_line = 0; page = 0; col = 0; adc = 0; comrev = 0; }
  else if (c == 0x81 || c == 0xad || c == 0xf8) arg_pending = c;   /* 2-byte commands */
  /* A2/A3 bias, 2x power control, 2x regulator, AC static off, E3 nop: no visible effect */
}
/* N120 debug: D72_LCDCOLS=lo-hi logs every display-data write to RAM columns lo..hi ("lcdw p=.. c=.. d=.." on stderr; tools/emu.py passes the lcd prefix). */
static int lcdlog_lo = -2, lcdlog_hi = -1;
static void data (int d)
{
  lcd_data++;
  if (lcdlog_lo == -2) { const char *e = getenv ("D72_LCDCOLS"); lcdlog_lo = -1;
    if (e && sscanf (e, "%i-%i", &lcdlog_lo, &lcdlog_hi) != 2) lcdlog_lo = -1; }
  if (lcdlog_lo >= 0 && col >= lcdlog_lo && col <= lcdlog_hi)
    fprintf (stderr, "lcdw p=%d c=%d d=%02x rmw=%d\n", page, col, d & 0xff, rmw);
  if (page < PAGES && col < COLS) { ram[page][col] = d; if (col < minc) minc = col; if (col > maxc) maxc = col; if (page > maxp) maxp = page; }
  if (col < 0xff) col++;
}
void lcd_hook_write (unsigned a, unsigned char v)
{
  if (a != 0x3e8) return;
  /* /WR rising edge with /CS low latches P3 */
  if (!(last_p4 & 0x02) && (v & 0x02) && !(v & 0x04))
    {
      unsigned char d = d72_mem_sfr (0x3e5);
      if (v & 0x01) data (d); else cmd (d);
    }
  if ((last_p4 & 0x08) && !(v & 0x08)) cmd (0xe2);   /* /RES low = reset */
  last_p4 = v;
}

int lcd_pixel (int x, int y)     /* x: 0..131 panel segment, y: 0..64 panel COM */
{
  if (!dispon) return 0;
  if (allon) return 1;
  int ln = y < 64 ? (y + start_line) & 63 : 64;
  int c = adc ? x : (COLS - 1 - x);     /* glass is mounted mirrored: fw sets ADC=1 */
  int on = (ram[ln >> 3][c] >> (ln & 7)) & 1;
  return on ^ reverse;
}

/* ---- PNG writer (8-bit RGB) ---- */
static void put32 (unsigned char *p, unsigned v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void chunk (FILE *f, const char *t, const unsigned char *d, unsigned n)
{
  unsigned char h[8]; put32 (h, n); memcpy (h + 4, t, 4); fwrite (h, 1, 8, f);
  if (n) fwrite (d, 1, n, f);
  unsigned c = crc32 (0, (const unsigned char *) t, 4); c = crc32 (c, d, n);
  put32 (h, c); fwrite (h, 1, 4, f);
}
/* geometry of the visible glass (see docs/EMULATOR.md); full controller RAM by default */
int lcd_x0 = 12, lcd_y0 = 0, lcd_w = 120, lcd_h = 48;   /* glass: RAM cols 12..131, pages 0..5 */
void lcd_png (const char *path, int s)
{
  int W = (lcd_w + 4) * s, H = (lcd_h + 4) * s;
  unsigned long raw = (unsigned long) H * (W * 3 + 1);
  unsigned char *img = malloc (raw);
  for (int y = 0; y < H; y++)
    {
      unsigned char *r = img + (unsigned long) y * (W * 3 + 1); r[0] = 0;
      for (int x = 0; x < W; x++)
        {
          int px = x / s - 2, py = y / s - 2, on = 0;
          extern int cpu_stopped;   /* N30: radio off (STOP) = glass unpowered, blank (INFERRED) */
          if (!cpu_stopped && px >= 0 && py >= 0 && px < lcd_w && py < lcd_h) on = lcd_pixel (px + lcd_x0, py + lcd_y0);
          int edge = (x % s == s - 1) || (y % s == s - 1);      /* faint pixel grid */
          unsigned char R = 0xd8, G = 0xd2, B = 0x9c;           /* amber-lit glass */
          if (on) { R = 0x2a; G = 0x26; B = 0x1c; }
          else if (edge && s >= 3) { R -= 8; G -= 8; B -= 8; }
          r[1 + x * 3] = R; r[2 + x * 3] = G; r[3 + x * 3] = B;
        }
    }
#ifndef D72_WEB
  uLongf zn = compressBound (raw); unsigned char *z = malloc (zn);
  compress2 (z, &zn, img, raw, 9);
  FILE *f = fopen (path, "wb"); if (!f) { perror (path); return; }
  static const unsigned char sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
  fwrite (sig, 1, 8, f);
  unsigned char ih[13]; put32 (ih, W); put32 (ih + 4, H); ih[8] = 8; ih[9] = 2; ih[10] = ih[11] = ih[12] = 0;
  chunk (f, "IHDR", ih, 13); chunk (f, "IDAT", z, zn); chunk (f, "IEND", 0, 0);
  fclose (f); free (img); free (z);
#else
  free (img);
#endif
  fprintf (stderr, "lcd: cols %d..%d pages 0..%d; %lu cmds %lu data, on=%d start=%d adc=%d com=%d contrast=%d -> %s\n",
           minc, maxc, maxp, lcd_cmds, lcd_data, dispon, start_line, adc, comrev, contrast, path);
}
/* the glass as hex, 120 x 48, row by row, MSB = left (live panel) */
void lcd_hex (char *o)
{
  extern int cpu_stopped; for (int y = 0; y < lcd_h; y++) for (int x = 0; x < lcd_w; x += 4)
    { int v = 0; for (int k = 0; k < 4; k++) v = v << 1 | (!cpu_stopped && lcd_pixel (x + k + lcd_x0, y + lcd_y0)); *o++ = "0123456789abcdef"[v]; }
  *o = 0;
}
void lcd_dump_text (FILE *f)
{
  for (int y = 0; y < 65; y++) { for (int x = 0; x < COLS; x++) fputc (lcd_pixel (x, y) ? '#' : '.', f); fputc ('\n', f); }
}
void key_press (int code, int down) { (void) code; (void) down; }
