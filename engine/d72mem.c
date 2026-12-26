/* d72mem.c -- TH-D72 emulator memory: replaces the GNU sim's mem.c (same API).
   Flat 1 MB M16C/60 address space. 0x0000-0x03FF (SFR) and the extended SFR window
   are routed to d72hw.c. Our own code (TH-D72 project). */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "cpu.h"
#include "mem.h"
#include "d72hw.h"

unsigned char d72_mem[0x100000];

void init_mem (void) { memset (d72_mem, 0, sizeof d72_mem); }
void mem_usage_stats (void) {}
int sign_ext (int v, int bits)
{
  if (bits < 32) { v &= (1 << bits) - 1; if (v & (1 << (bits - 1))) v -= (1 << bits); }
  return v;
}
void m32c_sim_restore_console (void) {}
int m32c_use_raw_console = 0;

static inline int is_io (unsigned a) { return a < 0x400 || (a >= 0xD000 && a < 0xD800); }

/* D72_WTRACE=lo-hi[,lo-hi...] (hex): log every RAM write that changes a byte in the ranges (E16) */
static unsigned wt_lo[8], wt_hi[8]; static int wt_n;
static void wtrace (unsigned a, unsigned char v)
{
  for (int i = 0; i < wt_n; i++) if (a >= wt_lo[i] && a <= wt_hi[i])
    { extern unsigned long long hw_cycles;
      fprintf (stderr, "WT %05x %02x->%02x pc=%05x t=%llums\n", a, d72_mem[a], v, m32c_opcode_pc, hw_cycles / 3 / 7373); return; }
}
void wtrace_init (const char *e)
{
  char *x = (char *) e;
  while (x && *x && wt_n < 8) { wt_lo[wt_n] = strtoul (x, &x, 16); wt_hi[wt_n] = *x == '-' ? strtoul (x + 1, &x, 16) : wt_lo[wt_n]; wt_n++; if (*x == ',') x++; else break; }
}
static void put_byte (int address, unsigned char v)
{
  unsigned a = address & 0xfffff;
  if (is_io (a)) { if (wt_n) wtrace (a, v); hw_write (a, v); return; }   /* SFR: every write logged (old = shadow) */
  if (a >= 0x10000) { hw_rom_write (a, v); return; }     /* flash: commands/ignored */
  if (wt_n && v != d72_mem[a]) wtrace (a, v);
  d72_mem[a] = v;
}
unsigned d72_watch = 0xfffffff; int d72_watch_hits;
/* D72_WATCHR=addr[-addr2]: log every distinct PC that reads the range (after the first n insns) */
unsigned d72_wr_lo = 1, d72_wr_hi = 0; static unsigned wr_seen[512]; static int wr_n;
static void watch_r (unsigned a)
{
  unsigned pc = m32c_opcode_pc & 0xfffff, s_p = get_reg (sp);
  unsigned ret = d72_mem[s_p] | d72_mem[(s_p + 1) & 0xffff] << 8 | (d72_mem[(s_p + 2) & 0xffff] & 15) << 16;
  unsigned long long key = (unsigned long long) pc << 24 | ret << 4 | (a - d72_wr_lo);
  static unsigned long long seen[1024]; static int n;
  for (int i = 0; i < n; i++) if (seen[i] == key) return;
  if (n < 1024) seen[n++] = key;
  extern unsigned long long hw_cycles;
  fprintf (stderr, "WR %05x pc=%05x ret?=%05x val=%02x t=%llums\n", a, pc, ret, d72_mem[a], hw_cycles / 3 / 7373);
}
static unsigned char get_byte (int address)
{
  unsigned a = address & 0xfffff;
  if (a == d72_watch && d72_watch_hits++ < 3) { fprintf (stderr, "WATCH read %05x pc=%05x sp=%04x stack:", a, m32c_opcode_pc, get_reg (sp)); for (int k = 0; k < 40; k++) fprintf (stderr, " %02x", d72_mem[(get_reg (sp) + k) & 0xffff]); fprintf (stderr, "\n"); }
  if (a >= d72_wr_lo && a <= d72_wr_hi) watch_r (a);
  if (is_io (a)) return hw_read (a);
  return d72_mem[a];
}
void mem_put_qi (int a, unsigned char v) { put_byte (a, v); }
void mem_put_hi (int a, unsigned short v) { put_byte (a, v); put_byte (a + 1, v >> 8); }
void mem_put_psi (int a, unsigned long v) { put_byte (a, v); put_byte (a + 1, v >> 8); put_byte (a + 2, v >> 16); }
void mem_put_si (int a, unsigned long v) { mem_put_hi (a, v); mem_put_hi (a + 2, v >> 16); }
void mem_put_blk (int a, const void *b, int n) { const unsigned char *p = b; while (n--) put_byte (a++, *p++); }
unsigned char mem_get_pc (void) { return d72_mem[regs.r_pc & 0xfffff]; }
unsigned char mem_get_qi (int a) { return get_byte (a); }
unsigned short mem_get_hi (int a) { return get_byte (a) | (get_byte (a + 1) << 8); }
unsigned long mem_get_psi (int a) { return get_byte (a) | (get_byte (a + 1) << 8) | ((unsigned long) get_byte (a + 2) << 16); }
unsigned long mem_get_si (int a) { return mem_get_hi (a) | ((unsigned long) mem_get_hi (a + 2) << 16); }
void mem_get_blk (int a, void *b, int n) { unsigned char *p = b; while (n--) *p++ = get_byte (a++); }
