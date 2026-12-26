/* web.c -- WebAssembly front end of the TH-D72 emulator. Our own code.
   It includes the native driver (d72emu.c, built with D72_WEB: no main, no sockets) so the run loop, the stand-in
   boot block and the key/script player are the same code in both builds. The page's worker (web/worker.js):
     e_prep()                          blank machine, blank EEPROM + serial flash, then copies in:
     e_mem()+0x40000 <- image          the 720,896-byte main-firmware image the user's own updater carries
     e_ee(0) / e_ee(1) <- settings     optional saved EEPROM (64 KB) and serial flash (1 MB)
     e_start(live)                     stand-in boot; live=1 switches on the audio path (speaker out, receiver in)
     e_run(n)                          n CPU instructions; returns 0, or the fixed-vector number + 1 when the firmware crashed
     e_key(name, down) e_pin(port, bit, v) e_enc(steps) e_vol(x100) e_line(text)   inputs
     e_lcd()                           120 x 48 glass, one byte per pixel (0/1)
     e_spk() / e_nspk()                speaker samples, 16 kHz radio time, Int16
     e_rxbuf() / e_rxput(n)            receiver audio in, 48 kHz Int16 (band A discriminator audio)
     e_micbuf() / e_micput(n)          microphone audio in, 48 kHz Int16 */
#include "d72emu.c"
#include <math.h>
#define X(name) __attribute__((export_name (#name))) name
void ee_load (const char *); unsigned char *ee_mem (int);
void tnc_init (void); void rfmcu_init (void); void audio_init (void); void audio_vol (double);
void hw_pin_edge (int, int, int, int); void lcd_hex (char *);
extern int dest_straps;
int live_on;
static unsigned long long icount, poll_at; static int bad;
static char text[1024];

/* ---- receiver audio in (48 kHz) with the same noise squelch as the native live port (emu/live.c) ---- */
static short rq[1 << 16], mq[1 << 16], inb[8192]; static unsigned rh, rt, mh, mt; static int primed, open_, hang;
static double hf, amp, x1, x2;
int live_rx (double *x, int *carrier)
{
  unsigned n = rh - rt;
  if (!primed) { if (n < 4800) { *carrier = 0; open_ = 0; return 0; } primed = 1; hang = 0; }
  if (!n) { primed = 0; *carrier = 0; open_ = 0; return 0; }
  double v = rq[rt++ & 0xffff] / 32768.0, h = v - 2 * x1 + x2; x2 = x1; x1 = v;
  hf += (fabs (h) - hf) * 0.0005; amp += (fabs (v) - amp) * 0.0005;
  int good = amp > 0.002 && hf < (open_ ? 0.9 : 0.7) * amp; if (good) hang = 2400; else if (hang) hang--;
  open_ = good || hang; *carrier = open_; *x = v; return 1;
}
int web_mic (double *x) { if (mh == mt) return 0; *x = mq[mt++ & 0xffff] / 32768.0; return 1; }
static short spk[16384]; static int nspk;
void live_spk (double x) { if (nspk < 16384) spk[nspk++] = (short) (x * 32767); }

unsigned char *X(e_mem) (void) { return d72_mem; }
unsigned char *X(e_ee) (int i) { return ee_mem (i); }
char *X(e_text) (void) { return text; }
short *X(e_spk) (void) { return spk; }
int X(e_nspk) (void) { int n = nspk; nspk = 0; return n; }
short *X(e_inbuf) (void) { return inb; }
void X(e_rxput) (int n) { for (int i = 0; i < n && i < 8192; i++) if (rh - rt < 0xff00) rq[rh++ & 0xffff] = inb[i]; }
void X(e_micput) (int n) { for (int i = 0; i < n && i < 8192; i++) if (mh - mt < 0xff00) mq[mh++ & 0xffff] = inb[i]; }
int X(e_rxq) (void) { return rh - rt; }
void X(e_prep) (void)
{
  init_mem (); hw_init ();
  memset (d72_mem + IMG_BASE, 0xff, 0x100000 - IMG_BASE);
  memset (d72_mem + 0xE000, 0xff, 0x2000);
  ee_load (0);
}
void X(e_start) (int live)
{
  tnc_init (); audio_init (); rfmcu_init ();
  live_on = audio_on = live ? 1 : 0;
  port_in[1] &= ~0x02;
  m32c_set_cpu (CPU_M16C);
  standin_boot ();
  icount = 0; poll_at = 0; bad = 0; rh = rt = mh = mt = 0; nspk = 0;
}
void X(e_dest) (int straps) { dest_straps = straps & 31; }
/* the native main loop without its debugging aids (breakpoints, PC histogram, trace ring) */
int X(e_run) (unsigned n)
{
  if (bad) return bad;
  for (unsigned k = 0; k < n; k++)
    {
      unsigned long long i = icount++;
      /* wake from STOP first (as d72emu.c) */
      if (cpu_stopped)
        { int vec, ic;
          if ((get_reg (flags) & FLAGBIT_I) && hw_irq_pending (&vec, &ic) > ((get_reg (flags) >> 12) & 7)) cpu_stopped = 0;
          else { hw_cycles += CYC_PER_INSN; if (scr && i >= scr_next) script_step (i); continue; } }
      if ((i & 7) == 0 && (get_reg (flags) & FLAGBIT_I))
        { int vec, ic, lvl = hw_irq_pending (&vec, &ic); if (lvl > ((get_reg (flags) >> 12) & 7)) trigger_peripheral_interrupt (vec, ic); }
      unsigned cpc = get_reg (pc) & 0xfffff;
      if (cpc >= STUB_FIXED && cpc < STUB_FIXED + 36) return bad = (cpc - STUB_FIXED) / 4 + 1;
      m32c_opcode_pc = cpc; step_result = 0;
      int rc = decode_opcode ();
      if (rc != 0 && !M32C_STEPPED (rc)) return bad = 100;
      hw_tick (CYC_PER_INSN);
      if (audio_on) audio_poll ();
      { extern int sw_reset_req; extern void hw_soft_reset (void); if (sw_reset_req) { hw_soft_reset (); standin_boot (); } }
      if (scr && i >= scr_next) script_step (i);
      if (enc_pending && (i % (INSN_PER_MS * 4)) == 0) encoder_step ();
      if (i == poll_at) { poll_at += INSN_PER_MS / 2; extern void uart_rx_tick (void); uart_rx_tick (); tnc_poll (i);
                          { extern void rfmcu_poll (unsigned long long); rfmcu_poll (i); } }
    }
  return 0;
}
int X(e_stopped) (void) { return cpu_stopped; }
double X(e_insns) (void) { return (double) icount; }
double X(e_radio_s) (void) { return hw_cycles / 11059200.0; }
/* a script for the player (same commands as the native -k file); text is in e_text() */
static char scrbuf[65536];
void X(e_script) (void) { strncpy (scrbuf, text, sizeof scrbuf - 1); if (scr) fclose (scr); scr = fmemopen (scrbuf, strlen (scrbuf), "r"); scr_next = icount; }
int X(e_script_busy) (void) { return scr != 0 || scr_rel != 0; }
int X(e_key) (int down) { const struct keydef *k = findkey (text); if (!k) return 0; key_matrix (k->row, k->col, down); return 1; }
void X(e_pin) (int port, int bit, int v) { int old = port_in[port] >> bit & 1; if (v) port_in[port] |= 1 << bit; else port_in[port] &= ~(1 << bit); hw_pin_edge (port, bit, old, !!v); }
void X(e_enc) (int steps) { enc_pending += steps; }
void X(e_vol) (int v100) { audio_vol (v100 / 100.0); }
void X(e_line) (void) { char l[1024]; strncpy (l, text, 700); l[700] = 0; script_line (l, icount); }
static unsigned char glass[120 * 48];
unsigned char *X(e_lcd) (void)
{ char h[1500]; lcd_hex (h); for (int i = 0; i < 1440; i++) { int v = h[i] <= '9' ? h[i] - '0' : h[i] - 'a' + 10; for (int b = 0; b < 4; b++) glass[i * 4 + b] = v >> (3 - b) & 1; } return glass; }
/* lamp, band A/B audio LEDs, transmit (1 voice, 2/3 packet on A/B), radio off -- as the native live port's `stat` */
int X(e_stat) (int k)
{
  switch (k) { case 0: return d72_mem_sfr (0x3f8) >> 7; case 1: return d72_mem_sfr (0x3e4) >> 7; case 2: return d72_mem_sfr (0x3e4) >> 5 & 1;
    case 3: return !(port_in[11] & 2) ? 2 + (d72_mem_sfr (0x3f0) >> 7) : (d72_mem_sfr (0x3f0) >> 6 & 1); case 4: return cpu_stopped; case 5: return open_; }
  return 0;
}
/* A/D input value (tests: AN6 = microphone level the VOX listens to) */
unsigned X(e_ad) (int i) { extern unsigned ad_val[32]; return ad_val[i & 31]; }
