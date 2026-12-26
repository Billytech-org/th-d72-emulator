/* rtc.c -- I2C real-time-clock stand-in at 7-bit address 0x32 on P5.5 (SCL) / P5.6 (SDA) (E18). Our code.
   E12 found the firmware's bit-banged master (0x95768 start, 0x957B6 byte out, 0x9580E byte in, 0x9579C
   stop): SDA push-pull from P5.6 when PD5.6 = 1, released (input) for ACK/data reads. Register byte =
   register << 4 | transfer format (Ricoh-style, INFERRED): format 4 (`64 E4`, then 2 reads with no
   repeated START) turns the bus around after the register byte; a plain read (`65`) starts at register 0. Model: 16
   registers, 0-6 = sec min hour wday day month year (BCD), 0xE/0xF = control 1/2. The time runs from
   D72_RTC=YYMMDDhhmmss (default 261225120000) on the firmware clock (f1 = 11.0592 MHz, E16); writes to
   registers 0-6 set it. Control 2 reads 0x20 (24-hour, oscillator running). D72_RTC=0 disables it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern unsigned long long hw_cycles;
static int on = 1, inited, scl = 1, sda = 1, slave_sda = 1, clk, st, rd, addr_ok, first, ptr, ackwait;
static unsigned char sh, reg[16]; static long long base_s; static unsigned long long base_cyc;
static unsigned long nread, nwrite;
static int bcd (int v) { return (v / 10) << 4 | (v % 10); }
static int unbcd (int v) { return (v >> 4) * 10 + (v & 15); }
static long long days_from_civil (int y, int m, int d)
{ y -= m <= 2; long long era = (y >= 0 ? y : y - 399) / 400; int yoe = y - era * 400; int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy; return era * 146097 + doe - 719468; }
static void civil (long long z, int *y, int *m, int *d)
{ z += 719468; long long era = (z >= 0 ? z : z - 146096) / 146097; int doe = z - era * 146097; int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int doy = doe - (365 * yoe + yoe / 4 - yoe / 100); int mp = (5 * doy + 2) / 153; *d = doy - (153 * mp + 2) / 5 + 1; *m = mp + (mp < 10 ? 3 : -9); *y = yoe + era * 400 + (*m <= 2); }
static long long now_s (void) { return base_s + (long long) ((hw_cycles - base_cyc) / 11059200ULL); }
static void load_time (void)
{
  long long t = now_s (); int y, m, d; civil (t / 86400, &y, &m, &d); int s = t % 86400;
  reg[0] = bcd (s % 60); reg[1] = bcd (s / 60 % 60); reg[2] = bcd (s / 3600); reg[3] = (t / 86400 + 4) % 7;
  reg[4] = bcd (d); reg[5] = bcd (m); reg[6] = bcd (y % 100);
}
static void store_time (void)
{
  long long days = days_from_civil (2000 + unbcd (reg[6]), unbcd (reg[5] & 0x1f), unbcd (reg[4]));
  base_s = days * 86400 + unbcd (reg[2] & 0x3f) * 3600 + unbcd (reg[1]) * 60 + unbcd (reg[0] & 0x7f); base_cyc = hw_cycles;
}
static void init (void)
{
  inited = 1; const char *e = getenv ("D72_RTC"); if (e && !strcmp (e, "0")) { on = 0; return; }
  int Y = 26, M = 12, D = 25, h = 12, mi = 0, s = 0;
  if (e && strlen (e) >= 12) sscanf (e, "%2d%2d%2d%2d%2d%2d", &Y, &M, &D, &h, &mi, &s);
  base_s = days_from_civil (2000 + Y, M, D) * 86400 + h * 3600 + mi * 60 + s; base_cyc = 0;
  reg[0xe] = 0x00; reg[0xf] = 0x20;
}
static void byte_in (unsigned char b)       /* a byte the master wrote, after our ACK decision */
{
  if (first) { first = 0; addr_ok = (b >> 1) == 0x32; rd = b & 1; if (rd && addr_ok) load_time (); return; }
  if (!addr_ok) return;
  if (ptr < 0) { ptr = b >> 4; load_time (); if ((b & 15) == 4) rd = 1; return; }   /* register byte: reg << 4 | format; format 4 = read on from here (no repeated START) */
  reg[ptr & 15] = b; nwrite++; if ((ptr & 15) <= 6) store_time (); ptr = (ptr + 1) & 15;
}
/* called on every write to P5 (0x3E9) or PD5 (0x3EB); returns the slave's SDA level */
int rtc_bus (unsigned char p5, unsigned char pd5)
{
  if (!inited) init ();
  if (!on) return 1;
  int nscl = p5 >> 5 & 1, msda = (pd5 >> 6 & 1) ? (p5 >> 6 & 1) : 1, nsda = msda & slave_sda;
  if (scl && nscl && sda && !nsda) { st = 1; clk = 0; sh = 0; first = 1; ptr = -1; slave_sda = 1; }   /* START (also repeated) */
  else if (scl && nscl && !sda && nsda) { st = 0; slave_sda = 1; }                                  /* STOP */
  else if (st && !scl && nscl)                                                                        /* SCL rising */
    {
      clk++;
      if (st == 1 && clk <= 8) sh = sh << 1 | msda;
      if (st == 2 && clk == 9) ackwait = msda;          /* master ACK (0) / NACK (1) */
    }
  else if (st && scl && !nscl)                                                                        /* SCL falling */
    {
      if (st == 1 && clk == 8) { int was_first = first; byte_in (sh); slave_sda = (was_first ? addr_ok : addr_ok) ? 0 : 1; }
      else if (st == 1 && clk == 9) { slave_sda = 1; clk = 0; sh = 0; if (addr_ok && rd) st = 2;
                                      if (st == 2) { if (ptr < 0) ptr = 0; sh = reg[ptr & 15]; slave_sda = sh >> 7 & 1; nread++; } }
      else if (st == 2 && clk >= 1 && clk <= 7) slave_sda = sh >> (7 - clk) & 1;
      else if (st == 2 && clk == 8) slave_sda = 1;      /* release for the master's ACK */
      else if (st == 2 && clk == 9) { clk = 0; ptr = (ptr + 1) & 15; if (!ackwait) { sh = reg[ptr]; slave_sda = sh >> 7 & 1; nread++; } else { slave_sda = 1; st = 3; } }
    }
  scl = nscl; sda = msda & slave_sda;
  return slave_sda;
}
void rtc_report (void) { if (nread || nwrite) fprintf (stderr, "rtc: %lu bytes read, %lu written\n", nread, nwrite); }
