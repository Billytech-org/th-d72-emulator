/* d72hw.c -- TH-D72 peripheral stand-ins (M16C/60-series SFR map). Our own code.
   Every SFR access can be logged (unique addr/RW/PC with counts). Peripherals are modelled
   just enough for the firmware to progress; each stand-in answer is documented in
   docs/EMULATOR.md. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu.h"
#include "d72hw.h"
extern double sin (double);
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

unsigned long long hw_cycles;
static unsigned char sfr[0x10000];          /* shadow of SFR / ext-SFR writes */
static FILE *logf;

/* ---- access log: unique (addr, rw, pc) ---- */
#define LOGN (1 << 16)
struct ent { unsigned key; unsigned pc; unsigned cnt; unsigned char last; };
static struct ent tab[LOGN];
static void note (unsigned a, int w, unsigned char v)
{
  unsigned pc = m32c_opcode_pc & 0xfffff;
  unsigned key = (a << 1) | w;
  unsigned h = (key * 2654435761u ^ pc * 40503u) & (LOGN - 1);
  for (int i = 0; i < LOGN; i++, h = (h + 1) & (LOGN - 1))
    {
      if (tab[h].cnt == 0) { tab[h].key = key; tab[h].pc = pc; tab[h].cnt = 1; tab[h].last = v;
          if (logf) fprintf (logf, "%010llu %c %04x %02x pc=%05x\n", hw_cycles, w ? 'W' : 'R', a, v, pc);
          return; }
      if (tab[h].key == key && tab[h].pc == pc) { tab[h].cnt++; tab[h].last = v; return; }
    }
}
void hw_set_log (FILE *f) { logf = f; }
static int cmp (const void *x, const void *y)
{ const struct ent *a = x, *b = y; return a->key != b->key ? (a->key > b->key) - (a->key < b->key) : (a->pc > b->pc) - (a->pc < b->pc); }
void hw_report (FILE *f)
{
  static struct ent s[LOGN]; int n = 0;
  for (int i = 0; i < LOGN; i++) if (tab[i].cnt) s[n++] = tab[i];
  qsort (s, n, sizeof s[0], cmp);
  for (int i = 0; i < n; i++)
    fprintf (f, "%04x %c pc=%05x n=%u last=%02x\n", s[i].key >> 1, (s[i].key & 1) ? 'W' : 'R', s[i].pc, s[i].cnt, s[i].last);
}

/* ---- interrupt control registers: M16C/60 0x44..0x5F -> vectors 4..31 (vector = addr-0x40);
   extended ICs of the M16C/64A/65 class are mapped by the table below (filled from the log). */
static int ic_vec (unsigned a)
{
  if (a >= 0x44 && a <= 0x5f) return a - 0x40;
  if (a >= 0x69 && a <= 0x7f) return a - 0x40;      /* INFERRED ext ICs (vectors 41..63) */
  return -1;
}
static void set_ir (unsigned icaddr) { sfr[icaddr] |= 0x08; }

int hw_irq_pending (int *vector, int *icaddr)
{
  int best = -1, blvl = 0;
  for (unsigned a = 0x44; a <= 0x7f; a++)
    {
      int v = ic_vec (a); if (v < 0) continue;
      unsigned char c = sfr[a];
      if ((c & 0x08) && (c & 7) > blvl) { blvl = c & 7; best = a; }
    }
  if (best < 0) return 0;
  *vector = ic_vec (best); *icaddr = best;
  return blvl;
}

/* ---- timers (timer mode only): TA0-4 0x326.., TB0-2 0x330.., TB3-5 0x310.. ---- */
struct tmr { unsigned cnt, reload; int pre; };
static struct tmr ta[5], tb[6];
static int tsrc_div (unsigned char mr)
{
  static const int d[4] = { 1, 8, 32, 0 /* fc32 */ };
  int x = d[(mr >> 6) & 3]; return x ? x : 1024;   /* fC32: 32768/32 Hz ~ CPU/ 1024 approx */
}
static void tick_timer (struct tmr *t, int on, unsigned char mr, unsigned icaddr, int cyc)
{
  if (!on || (mr & 3) != 0) return;      /* timer mode only */
  int div = tsrc_div (mr);
  t->pre += cyc;
  while (t->pre >= div)
    {
      t->pre -= div;
      if (t->cnt == 0) { t->cnt = t->reload; set_ir (icaddr); }
      else t->cnt--;
    }
}
#define UART_TX_DELAY 300            /* BCLK, ~14 us at 22 MHz: below one bit time at 55 kbaud */
static unsigned long long uart_tx_due[16]; static int uart_tx_n;       /* n = bytes in flight */
static const int txic[16];
void hw_tick (int cyc)
{
  hw_cycles += cyc;
  if (uart_tx_n) for (int u = 0; u < 8; u++) if (uart_tx_due[u] && hw_cycles >= uart_tx_due[u]) { uart_tx_due[u] = 0; uart_tx_n--; set_ir (txic[u]); }
  unsigned char tabsr = sfr[0x320];
  if (tabsr & 0x1f) for (int i = 0; i < 5; i++) if (tabsr >> i & 1) tick_timer (&ta[i], 1, sfr[0x336 + i], 0x55 + i, cyc);
  if (tabsr & 0xe0) for (int i = 0; i < 3; i++) if (tabsr >> (5 + i) & 1) tick_timer (&tb[i], 1, sfr[0x33b + i], 0x5a + i, cyc);
  /* TB3-5: TBSR 0x340 bits 5-7, TB3MR 0x35b.. ; IC: TB3 0x47, TB4 0x46, TB5 0x45 */
  if (sfr[0x300] & 0xe0) for (int i = 0; i < 3; i++) if (sfr[0x300] >> (5 + i) & 1) tick_timer (&tb[3 + i], 1, sfr[0x31b + i], 0x47 - i, cyc);
}

/* ---- UART receive queues (per UART base 0x240..0x2A0), fed by the driver ---- */
static unsigned char rxq[16][256]; static int rxh[16], rxt[16];
static int ubase (unsigned a) { int b = (a - 0x240) >> 4; return b <= 2 ? b : b + 1; }   /* UART number: blocks 0,1,2 = U0-U2, 4,5,6 = U5-U7 */
int uart_rx_ready (unsigned a) { int u = ubase (a); return rxh[u] != rxt[u] ? 0x08 : 0; }
int uart_rx_byte (unsigned a) { int u = ubase (a); if ((a & 1) || rxh[u] == rxt[u]) return 0; unsigned char c = rxq[u][rxt[u]]; rxt[u] = (rxt[u] + 1) & 255; return c; }
int uart_rx_space (int u) { return 255 - ((rxh[u] - rxt[u]) & 255); }
void uart_feed (int u, unsigned char c) { rxq[u][rxh[u]] = c; rxh[u] = (rxh[u] + 1) & 255; }
static void set_ir (unsigned icaddr);
FILE *uart_txlog;
/* RX interrupt per UART block (base 0x240 + 16*u): U0 S0RIC 0x52, U1 0x54, U2 0x50, U5 0x6d, U6 0x70, U7 0x73 */
static const int rxic[16] = { 0x52, 0x54, 0x50, 0, 0, 0x6d, 0x70, 0x73 };
static const int txic[16] = { 0x51, 0x53, 0x4f, 0, 0, 0x6c, 0x6f, 0x72 };
int uart_rxpend[16];
void uart_rx_tick (void)       /* every 0.5 ms: raise RX IRQ while bytes are queued */
{
  for (int u = 0; u < 8; u++) if (rxh[u] != rxt[u] && rxic[u]) set_ir (rxic[u]);
}

/* ---- A/D: 10-bit values per (ADGSEL group, channel); defaults INFERRED, set via ad_set() ---- */
unsigned ad_val[32]; unsigned long ad_count;
/* Sub-audible tone on the band A/B audio inputs (AN0/AN1), sampled by the 8 kHz TB2 ISR 0xCE916 (E16).
   Script step tone:BAND:HZ[:AMP] (HZ 0 = off); ad:0 / ad:1 set the DC level (firmware offset 0x5F98/0x5F96). */
double tone_hz[2], tone_amp[2] = { 120, 120 };
void tone_set (int band, double hz, double amp) { if (band >= 0 && band < 2) { tone_hz[band] = hz; if (amp > 0) tone_amp[band] = amp; } }
/* N24: DCS on AN0/AN1. Script step dcs:BAND:CODE[:AMP] (CODE octal, 0 = off; AMP < 0 = inverted polarity).
   23-bit word = 0x800|code (12 bits) | Golay parity << 12, the parity from the firmware's own LFSR (poly 0xC75,
   0xCFB06; 023 -> 0x763813), sent LSB first as NRZ at 134.4 bit/s. */
unsigned dcs_word[2]; double dcs_amp[2] = { 120, 120 };
void dcs_set (int band, unsigned code, double amp)
{ if (band < 0 || band > 1) return; if (!code) { dcs_word[band] = 0; return; }
  unsigned r = 0x800 | (code & 0x1ff), d = r; for (int i = 0; i < 12; i++) r = (r & 1) ? (r ^ 0xc75) >> 1 : r >> 1;
  dcs_word[band] = d | r << 12; if (amp != 0) dcs_amp[band] = amp; }
void ad_set (int idx, unsigned v) { if (idx >= 0 && idx < 32) ad_val[idx] = v; }

/* ---- ports: input pin levels (1 = high). Keys etc. modify these. ---- */
unsigned char port_in[16] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
static int port_of (unsigned a)      /* P0..P10 data regs: 0x3E0,3E1,3E4,3E5,3E8,3E9,3EC,3ED,3F0,3F1,3F4 */
{
  if (a < 0x3e0 || a > 0x3fd) return -1;
  int o = a - 0x3e0; if (o & 2) return -1;
  return (o >> 2) * 2 + (o & 1);
}
static int pdir_of (int p) { return 0x3e2 + (p / 2) * 4 + (p & 1); }

unsigned char lcd_hook_read (unsigned a, int *handled);
void lcd_hook_write (unsigned a, unsigned char v);
void ee_port (unsigned char p12);

/* ---- 5x5 key matrix (fw 0x9ff52): columns driven low on P13.6, P13.7, P5.0, P5.1, P5.2;
   rows read on P13.0..4, active low. key_down[row][col] set by key_press(). ---- */
static unsigned char key_down[5][5];
void key_matrix (int row, int col, int down) { if (row >= 0 && row < 5 && col >= 0 && col < 5) key_down[row][col] = down; }
/* Destination (market) straps: the firmware (0xA00FA, at power-on) drives each matrix column low
   in turn and reads P13.5; a strap (diode) on column c gives bit c of a 5-bit code. Low nibble ->
   ROM letter table 0x706AE "JJEMEMEEKMKKMMXM" (K = TH-D72A US/Canada, E = TH-D72E, J = Japan);
   bit 4 = Sky Command II fitted (0x9FBDA gate; CAT TY field 4). No straps = 0 = 'J', which is why
   the emulator looked Japanese before. The code is copied to EEPROM[0] at a full reset and taken
   from there (RAM 0x778E) at every warm boot, so a new D72_DEST needs --fresh.
   D72_DEST = K/A (0x18, TH-D72A) | E (0x02) | J (0x00) | M (0x03) | number 0-31 (default K). */
int dest_straps = 0x18;
static unsigned char matrix_rows (void)
{
  unsigned char p13 = sfr[0x3f9], p5 = sfr[0x3e9], rows = 0x3f;
  int colact[5] = { !(p13 & 0x40), !(p13 & 0x80), !(p5 & 1), !(p5 & 2), !(p5 & 4) };
  for (int c = 0; c < 5; c++) if (colact[c]) for (int r = 0; r < 5; r++) if (key_down[r][c]) rows &= ~(1 << r);
  for (int c = 0; c < 5; c++) if (colact[c] && (dest_straps >> c & 1)) rows &= ~0x20;
  return rows;
}

unsigned char hw_read (unsigned a)
{
  unsigned char v = sfr[a];
  int p = port_of (a);
  if (p >= 0)
    {
      unsigned char dir = sfr[pdir_of (p)];
      unsigned char in = port_in[p];
      if (p == 13) in = (in & ~0x3f) | matrix_rows ();
      v = (sfr[a] & dir) | (in & ~dir);
    }
  else if (a >= 0x240 && a < 0x2b0 && (a & 15) == 0xd) v = (sfr[a] & ~0x0a) | 0x02 | uart_rx_ready (a);
  else if (a >= 0x240 && a < 0x2b0 && (a & 15) == 0xc) v = sfr[a] | 0x08;
  else if (a >= 0x240 && a < 0x2b0 && (a & 15) == 0xe) v = uart_rx_byte (a);
  else switch (a)
    {
    case 0x326: case 0x328: case 0x32a: case 0x32c: case 0x32e: v = ta[(a - 0x326) / 2].cnt; break;
    case 0x327: case 0x329: case 0x32b: case 0x32d: case 0x32f: v = ta[(a - 0x327) / 2].cnt >> 8; break;
    case 0x330: case 0x332: case 0x334: v = tb[(a - 0x330) / 2].cnt; break;
    case 0x331: case 0x333: case 0x335: v = tb[(a - 0x331) / 2].cnt >> 8; break;
    /* UART UiC1: TI (bit1)=1 tx buffer empty, RI (bit3)=0 */
    /* UiC0: TXEPT (bit3)=1 */
    case 0x3d6: v = sfr[a] & ~0x40; break;               /* ADCON0: ADST self-clears */
    case 0x3c0: case 0x3c2:                              /* AN0/AN1 = band A/B audio for the software CTCSS decoder (E16) */
      { int ch = (a - 0x3c0) / 2;
        extern int audio_on; extern double audio_an[2]; double au = audio_on ? audio_an[ch] : 0;   /* low-passed RX audio (emu/audio.c) */
        if (dcs_word[ch])
          { double t = (double) hw_cycles / 11059200.0; unsigned long n = (unsigned long) (t * 134.4);
            int bit = (dcs_word[ch] >> (n % 23)) & 1, x = (int) (ad_val[ch] + au) + (int) (bit ? dcs_amp[ch] : -dcs_amp[ch]);
            if (x < 0) x = 0; if (x > 1023) x = 1023; sfr[a] = x; sfr[a + 1] = x >> 8; }
        else if (tone_hz[ch] > 0)
          { double t = (double) hw_cycles / 11059200.0;   /* timer clock f1 = 11.0592 MHz: TB2 1382 -> 8 kHz; set by the 88.5 Hz decode test (E16) */
            int x = (int) (ad_val[ch] + au) + (int) (tone_amp[ch] * sin (2 * M_PI * tone_hz[ch] * t));
            if (x < 0) x = 0; if (x > 1023) x = 1023; sfr[a] = x; sfr[a + 1] = x >> 8; }
        else if (audio_on)
          { int x = (int) (ad_val[ch] + au); if (x < 0) x = 0; if (x > 1023) x = 1023; sfr[a] = x; sfr[a + 1] = x >> 8; }
        v = sfr[a]; } break;
    case 0x3c4: case 0x3c6: case 0x3c8: case 0x3ca: case 0x3cc: case 0x3ce:
      /* N38: ADCON0 0x98 + ADST (0x80A7C) = repeat sweep AN0-AN7: the hardware keeps converting, so a read
         returns the live input (before, AN2-AN7 froze at the last ADST, e.g. the VOX mic level AN6 during TX). */
      if ((sfr[0x3d6] & 0x58) == 0x58)
        { unsigned x = ad_val[((sfr[0x3d4] >> 1) & 3) * 8 + (a - 0x3c0) / 2]; sfr[a] = x; sfr[a + 1] = x >> 8; v = sfr[a]; }
      break;
    case 0x220: v = sfr[a] | 0x01; break;                /* FMR0 (M16C/65): RY = ready */
    }
  note (a, 0, v);
  return v;
}

static FILE *portlog; static int portlog_init;
int sw_reset_req;
/* Software reset (PM03): SFRs back to their reset state, timers stopped; RAM, EEPROM, flash, the
   LCD controller and the host-side links (PC port, TNC, KISS) are kept. The driver then restarts
   the CPU from the reset vector. The firmware uses this after a clone session ('E', 0xC299E). */
void hw_soft_reset (void)
{
  memset (sfr, 0, sizeof sfr); sfr[0x220] = 1;
  memset (ta, 0, sizeof ta); memset (tb, 0, sizeof tb);
  sw_reset_req = 0;
}
void hw_write (unsigned a, unsigned char v)
{
  note (a, 1, v);
  /* D72_PORTLOG=file: every write to a port data register except the LCD bus (P3/P4), EEPROM (P12)
     and keypad (P13), with the cycle count and PC, for decoding bit-banged serial links (E12). */
  if (!portlog_init) { portlog_init = 1; if (getenv ("D72_PORTLOG")) portlog = fopen (getenv ("D72_PORTLOG"), "w"); }
  if (portlog && port_of (a) >= 0 && a != 0x3e5 && a != 0x3e8 && a != 0x3f8 && a != 0x3f9 && v != sfr[a])
    fprintf (portlog, "%llu %03x %02x %02x %05x\n", hw_cycles, a, sfr[a], v, m32c_opcode_pc);
  /* N24: D72_DALOG=file logs D/A0 (0x3D8) / D/A1 (0x3DA) writes: cycles addr value pc (tone/DTMF synthesis). */
  { static FILE *dalog; static int dainit; if (!dainit) { dainit = 1; if (getenv ("D72_DALOG")) dalog = fopen (getenv ("D72_DALOG"), "w"); }
    if (dalog && (a == 0x3d8 || a == 0x3da)) fprintf (dalog, "%llu %03x %02x %05x\n", hw_cycles, a, v, m32c_opcode_pc); }
  int vec = ic_vec (a);
  if (vec >= 0) { sfr[a] = (v & ~0x08) | (sfr[a] & v & 0x08); return; }   /* IR only cleared by write 0 */
  if (a == 0x004 && (v & 0x08) && (sfr[0x00a] & 0x02)) sw_reset_req = 1;
  if (a == 0x007 && (v & 0x01) && (sfr[0x00a] & 0x01)) { extern int cpu_stopped; cpu_stopped = 1;    /* CM1.CM10 with PRCR.PRC0: STOP mode (N30, fw 0xC8B86) */
    fprintf (stderr, "stop mode entered (CM10) t=%llums\n", hw_cycles / 3 / 7373); v &= ~0x01; }   /* PM0.PM03 with PRCR.PRC1: software reset (E14) */
  sfr[a] = v;
  if (a == 0x3fc || a == 0x3f1) { extern void audio_dac (unsigned char, unsigned char); audio_dac (sfr[0x3fc], sfr[0x3f1]); }   /* octal DAC: ch 2/3 = AF level */
  if (a == 0x3f0) { extern void audio_databand (int); audio_databand (v >> 7); }                          /* P8.7 = TNC chip on band B */
  switch (a)
    {
    case 0x326: case 0x328: case 0x32a: case 0x32c: case 0x32e:
      { struct tmr *t = &ta[(a - 0x326) / 2]; t->reload = (t->reload & 0xff00) | v; }
      break;
    case 0x327: case 0x329: case 0x32b: case 0x32d: case 0x32f:
      { struct tmr *t = &ta[(a - 0x327) / 2]; t->reload = (t->reload & 0xff) | v << 8; t->cnt = t->reload; }
      break;
    case 0x330: case 0x332: case 0x334:
      { struct tmr *t = &tb[(a - 0x330) / 2]; t->reload = (t->reload & 0xff00) | v; } break;
    case 0x331: case 0x333: case 0x335:
      { struct tmr *t = &tb[(a - 0x331) / 2]; t->reload = (t->reload & 0xff) | v << 8; t->cnt = t->reload; } break;
    case 0x310: case 0x312: case 0x314:
      { struct tmr *t = &tb[3 + (a - 0x310) / 2]; t->reload = (t->reload & 0xff00) | v; } break;
    case 0x311: case 0x313: case 0x315:
      { struct tmr *t = &tb[3 + (a - 0x311) / 2]; t->reload = (t->reload & 0xff) | v << 8; t->cnt = t->reload; } break;
    }
  /* TX buffer empty: raised UART_TX_DELAY BCLK after the write, not at once (N8). With an instant IRQ the U0 TX ISR
     0xD4E0C could run between the kick-start's write to U0TB and its `busy = 1` (0xD4FD2/0xD4FD7), empty the ring,
     clear busy, and then the kick-start set busy = 1 with nothing on the line: U0 stalled for good. On the chip the
     buffer-empty flag follows the transfer to the shift register on a BRG tick, i.e. some cycles later. */
  if (a >= 0x240 && a < 0x2b0 && (a & 15) == 0xa && txic[ubase (a)]) { if (!uart_tx_due[ubase (a)]) uart_tx_n++; uart_tx_due[ubase (a)] = hw_cycles + UART_TX_DELAY; }
  if (a >= 0x240 && a < 0x2b0 && (a & 15) == 0xa) { extern void pcport_tx (int, unsigned char); pcport_tx (ubase (a), v); }
  if (a == 0x288 && v == 5) { extern int tnc_reset_seen; tnc_reset_seen = 1; }   /* U5MR = UART 8N1: TNC chip link opened (fw 0xD51CE) */
  if (a >= 0x240 && a < 0x2b0 && (a & 15) == 0xa && uart_txlog) fprintf (uart_txlog, "%010llu U%d %02x %c\n", hw_cycles, ubase (a), v, v >= 32 && v < 127 ? v : '.');
  if (a == 0x3e9 || a == 0x3eb) { extern int rtc_bus (unsigned char, unsigned char); int b = rtc_bus (sfr[0x3e9], sfr[0x3eb]);   /* I2C RTC (E18) */
                                  port_in[5] = (port_in[5] & ~0x40) | (b ? 0x40 : 0); }
  if (a == 0x3f8 || a == 0x3fa) ee_port ((sfr[0x3f8] & sfr[0x3fa]) | (port_in[12] & ~sfr[0x3fa] & ~0x02));
  if (a == 0x3d6 && (v & 0x40))        /* ADST: conversion completes instantly */
    {
      int grp = (sfr[0x3d4] >> 1) & 3;
      for (int ch = 0; ch < 8; ch++) { unsigned x = ad_val[grp * 8 + ch]; sfr[0x3c0 + 2 * ch] = x; sfr[0x3c1 + 2 * ch] = x >> 8; }
      set_ir (0x4e); ad_count++;
    }
  lcd_hook_write (a, v);
}

void hw_rom_write (unsigned a, unsigned char v)
{
  static int n; if (n++ < 20) fprintf (stderr, "ROM write %05x=%02x pc=%05x\n", a, v, m32c_opcode_pc);
}
unsigned char d72_mem_sfr (unsigned a) { return sfr[a]; }
unsigned hw_ta_reload (int i) { return ta[i].reload; }
void hw_set_ir (unsigned icaddr) { set_ir (icaddr); }
/* N30: external interrupt pins. INT0 = P8.2 (power key / sense), INT1 = P8.3, INT3 = P1.5 (M16C/60 pin-out, INFERRED
   from the power-off routine 0xC8AEC arming ICs 0x5D/0x5E/0x44 before STOP). IC bit 4 (POL) 0 = falling edge. */
void hw_pin_edge (int port, int bit, int old, int now)
{
  unsigned ic = port == 8 && bit == 2 ? 0x5d : port == 8 && bit == 3 ? 0x5e : port == 1 && bit == 5 ? 0x44 : 0;
  if (!ic || old == now) return;
  int rising = now > old, pol = sfr[ic] >> 4 & 1;
  if (getenv ("D72_PINLOG")) fprintf (stderr, "pin P%d.%d %d->%d IC 0x%02x=%02x\n", port, bit, old, now, ic, sfr[ic]);
  if (rising == pol) { set_ir (ic); fprintf (stderr, "pin P%d.%d %s -> IR 0x%02x (level %d)\n", port, bit, rising ? "rise" : "fall", ic, sfr[ic] & 7); }
}
void hw_init (void) { for (int k = 0; k < 32; k++) ad_val[k] = 0x200; ad_val[7] = 0x3ff;   /* AN7 = key ladder, 0x3FF = no key */ ad_val[19] = 0x268; ad_val[0] = ad_val[1] = 0x1f0;   /* audio DC = factory offset 496 (0x5F96/0x5F98 default) */   /* battery (ADCON2 group 2 ch 3, fw 0x90602): >>2 = 0x9A, full; E12 */ memset (sfr, 0, sizeof sfr); sfr[0x220] = 1; }
void hw_dbg_timers (void)
{
  if (!getenv ("D72_TMRDBG")) return;
  fprintf (stderr, "TMR TABSR=%02x TBSR=%02x", sfr[0x320], sfr[0x300]);
  for (int i = 0; i < 5; i++) fprintf (stderr, " TA%d mr=%02x ic=%02x cnt=%u rl=%u", i, sfr[0x336 + i], sfr[0x55 + i], ta[i].cnt, ta[i].reload);
  for (int i = 0; i < 3; i++) fprintf (stderr, " TB%d mr=%02x ic=%02x cnt=%u rl=%u", i, sfr[0x33b + i], sfr[0x5a + i], tb[i].cnt, tb[i].reload);
  fprintf (stderr, "\n");
}
