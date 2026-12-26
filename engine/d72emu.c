/* d72emu.c -- TH-D72 (Kenwood TH-D72A/E) emulator driver. Our own code.
   CPU core: GNU sim m32c (M16C mode, decode_r8c), unmodified, from tools/ext/sim-m32c.
   usage: d72emu IMAGE [-n Minsn] [-l acclog] [-r report] [-p out.png] [-k keyscript] [-v] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "cpu.h"
#include "mem.h"
#include "int.h"
#include "d72hw.h"
void ee_load (const char *); void ee_save (const char *);

static void catlog_byte (int dir, unsigned char c);
void tnc_rx_frame (const unsigned char *f, int n);
int (*decode_opcode) (void);
int decode_m32c (void) { abort (); }
#define CYC_PER_INSN 3          /* average BCLK cycles per instruction (estimate) */
#define IMG_BASE 0x40000
#define FW_ENTRY 0x80000        /* firmware ncrt0 start (ldc #..,isp at 0x80000) */
#define STUB_FIXED 0xFFF00      /* our stand-in boot: fixed-vector catch area */

/* --- stand-in boot block (our own code, replaces Kenwood's boot block 0xF0000-0xFFFFF) ---
   Fixed vector table 0xFFFDC..0xFFFFF: reset -> FW_ENTRY; every other fixed vector points
   to STUB_FIXED+4*n where the driver reports it (UND/INTO/BRK/address-match/WDT/NMI). */
static void standin_boot (void)
{
  for (int n = 0; n < 9; n++)
    {
      unsigned t = (n == 8) ? FW_ENTRY : STUB_FIXED + 4 * n;
      unsigned va = 0xFFFDC + 4 * n;
      d72_mem[va] = t; d72_mem[va + 1] = t >> 8; d72_mem[va + 2] = t >> 16; d72_mem[va + 3] = 0;
      /* stub: JMP.B to itself (FE FE) -- the driver detects PC in the stub area */
      d72_mem[STUB_FIXED + 4 * n] = 0xfe; d72_mem[STUB_FIXED + 4 * n + 1] = 0xff;
    }
  /* the sim's UND/INTO use 16-bit fixed-vector addresses 0xFFDC/0xFFE0: mirror them */
  memcpy (&d72_mem[0xFFDC], &d72_mem[0xFFFDC], 8);
  init_regs ();
  put_reg (pc, mem_get_psi (0xFFFFC));
  put_reg (flags, 0);
}

/* ---- key/screenshot script: one command per line ----
   wait MS | key NAME|CODE [HOLD_MS] | hold NAME | release NAME | enc N | shot PATH | ad IDX VAL | pin PORT BIT 0|1
   Time base: INSN_PER_MS instructions per emulated millisecond (estimate, see docs/EMULATOR.md). */
#define INSN_PER_MS 7373ULL      /* TA4 tick = 22118 timer clocks; 3 clocks/insn (estimate) */
struct keydef { const char *name; int row, col; };
/* key code = ROM table 0x71D3B[row*5+col]; names from code (digits certain, others see EMULATOR.md) */
static const struct keydef keys[] = {
  { "0", 1, 0 }, { "1", 0, 3 }, { "2", 1, 3 }, { "3", 2, 3 }, { "4", 0, 2 }, { "5", 1, 2 }, { "6", 2, 2 },
  { "7", 0, 1 }, { "8", 1, 1 }, { "9", 2, 1 },
  { "k0e", 0, 0 }, { "k0f", 2, 0 }, { "k0d", 3, 0 }, { "k0c", 3, 1 }, { "k0b", 3, 2 }, { "k0a", 3, 3 },
  { "F", 3, 3 }, { "ENT", 2, 0 }, { "UP", 4, 2 }, { "DOWN", 4, 0 }, { "AB", 2, 4 }, { "MENU", 3, 4 },
  { "k15", 0, 4 }, { "k14", 1, 4 }, { "k16", 2, 4 }, { "k17", 3, 4 },
  /* names from the VFO-mode key handler (fw 0xC0DD2, function table 0x6D750) + screen reaction */
  { "VFO", 3, 2 }, { "MR", 3, 1 }, { "CALL", 3, 0 }, { "MHZ", 0, 0 }, { "ESC", 4, 3 }, { "OK", 4, 1 },
  { "MONI", 1, 4 }, { "LAMP", 0, 4 },
  { "MARK", 0, 3 }, { "TNC", 1, 3 }, { "POS", 2, 3 }, { "MSG", 0, 2 }, { "LIST", 1, 2 }, { "BCON", 2, 2 },
  { "REV", 0, 1 }, { "TONE", 1, 1 },
  { "k13", 4, 0 }, { "k12", 4, 1 }, { "k11", 4, 2 }, { "k10", 4, 3 },
  { 0, 0, 0 } };
void key_matrix (int row, int col, int down);
void hw_set_ir (unsigned icaddr);
extern unsigned char port_in[16];
static const struct keydef *findkey (const char *n)
{ for (int i = 0; keys[i].name; i++) if (!strcmp (keys[i].name, n)) return &keys[i]; return 0; }
static FILE *scr; static unsigned long long scr_next; static const struct keydef *scr_rel; static int enc_pending, enc_phase;
/* one script line; also used by the live control port (emu/live.c) */
void script_line (char *line, unsigned long long now)
{
  char a[256], b[256];
    {
      int n = sscanf (line, "%255s %255s %255s", a, b, line + 300);
      if (n < 1 || a[0] == '#') return;
      if (!strcmp (a, "wait")) scr_next = now + atof (b) * INSN_PER_MS;
      else if (!strcmp (a, "shot")) lcd_png (b, 4);
      else if (!strcmp (a, "key") || !strcmp (a, "hold") || !strcmp (a, "release"))
        {
          const struct keydef *k = findkey (b);
          if (!k) { fprintf (stderr, "script: unknown key %s\n", b); return; }
          int down = strcmp (a, "release") != 0;
          key_matrix (k->row, k->col, down);
          if (!strcmp (a, "key"))
            { double hold = n >= 3 ? atof (line + 300) : 150; scr_next = now + hold * INSN_PER_MS; scr_rel = k; }
          fprintf (stderr, "script @%.0f ms: %s %s\n", now / (double) INSN_PER_MS, a, b);
        }
      else if (!strcmp (a, "uart"))      /* uart N TEXT  (\r appended; _ = space) */
        { extern void uart_feed (int, unsigned char); int u = atoi (b); char *t = line + 300;
          for (char *c = t; *c; c++) { if (*c == '_') *c = ' '; } extern int uart_rxpend[16];
          for (char *c = t; *c; c++) { uart_feed (u, *c); if (u == 6) catlog_byte (0, *c); }
          uart_feed (u, '\r'); if (u == 6) catlog_byte (0, '\r'); uart_rxpend[u] = 1;
          fprintf (stderr, "script: uart%d <- %s\n", u, t); }
      else if (!strcmp (a, "uartraw"))   /* uartraw N TEXT: no CR appended; _ = space, \r \n \xHH escapes */
        { extern void uart_feed (int, unsigned char); int u = atoi (b); char *t = line + 300;
          for (char *c = t; *c; c++)
            { int ch = *c;
              if (ch == '_') ch = ' ';
              else if (ch == '\\' && c[1] == 'r') { ch = 13; c++; }
              else if (ch == '\\' && c[1] == 'n') { ch = 10; c++; }
              else if (ch == '\\' && c[1] == 'x') { ch = strtol ((char[]) { c[2], c[3], 0 }, 0, 16); c += 3; }
              uart_feed (u, ch); }
          fprintf (stderr, "script: uart%d <- (raw) %s\n", u, t); }
      else if (!strcmp (a, "poke"))      /* poke ADDR VAL: write a RAM byte (stand-in state forcing, documented) */
        { unsigned ad = strtoul (b, 0, 16), v = strtoul (line + 300, 0, 16); d72_mem[ad & 0xfffff] = v;
          fprintf (stderr, "script: poke %05x=%02x\n", ad, v); }
      else if (!strcmp (a, "rxhex"))     /* rxhex HEX: AX.25 frame (no FCS) received by the TNC chip */
        { unsigned char f[600]; int n = 0; for (char *c = b; c[0] && c[1] && n < 600; c += 2) { char h[3] = { c[0], c[1], 0 }; f[n++] = strtol (h, 0, 16); }
          tnc_rx_frame (f, n); }
      else if (!strcmp (a, "audio"))     /* audio A|B FILE[@START[+LEN]]|off [GAIN]: receiver audio of a band (emu/audio.c) */
        { char fn[400]; double g = 1; extern int audio_play (int, const char *, double); if (sscanf (line, "%*s %*s %399s %lf", fn, &g) >= 1) audio_play (*b == 'B' || *b == 'b' || *b == '1', fn, g); }
      else if (!strcmp (a, "mic")) { double g = 1; extern int audio_play (int, const char *, double); sscanf (line, "%*s %*s %lf", &g); audio_play (2, b, g); }
      else if (!strcmp (a, "enc")) enc_pending += atoi (b);
      else if (!strcmp (a, "tone")) { extern void tone_set (int, double, double); char *q = line + 300; double hz = atof (q), amp = 0; sscanf (line, "%*s %*s %*s %lf", &amp);   /* 4th token (N24: was never read) */
                                      tone_set (atoi (b), hz, amp); fprintf (stderr, "script: tone band %s %.1f Hz\n", b, hz); }
      else if (!strcmp (a, "dcs")) { extern void dcs_set (int, unsigned, double); char *q = line + 300; unsigned code = strtoul (q, 0, 8); double amp = 0; sscanf (line, "%*s %*s %*s %lf", &amp);
                                     dcs_set (atoi (b), code, amp); fprintf (stderr, "script: dcs band %s %03o%s\n", b, code, amp < 0 ? " inverted" : ""); }
      else if (!strcmp (a, "ad")) { extern void ad_set (int, unsigned); ad_set (strtol (b, 0, 0), strtol (line + 300, 0, 0)); }
      else if (!strcmp (a, "pin")) { int port = atoi (b), bit, v; sscanf (line + 300, "%d", &bit); char *q = strrchr (line, ' '); v = q ? atoi (q) : 1;
          int old = port_in[port] >> bit & 1; extern void hw_pin_edge (int, int, int, int);
          if (v) port_in[port] |= 1 << bit; else port_in[port] &= ~(1 << bit); hw_pin_edge (port, bit, old, !!v); }
      else fprintf (stderr, "script: ? %s\n", a);
    }
}
static void script_step (unsigned long long now)
{
  char line[1024];
  if (scr_rel) { key_matrix (scr_rel->row, scr_rel->col, 0); scr_rel = 0; scr_next = now + 100 * INSN_PER_MS; return; }   /* 100 ms gap after release */
  while (scr && now >= scr_next)
    { if (!fgets (line, sizeof line, scr)) { fclose (scr); scr = 0; return; }        /* done: no more polling */
      script_line (line, now); }
}
/* rotary encoder: quadrature on P1.7 (A) / P1.6 (B); fw ISR 0x97e7a on INT5 (IC 0x48) */
static void encoder_step (void)
{
  static const int seq[4] = { 0xc0, 0x40, 0x00, 0x80 };
  if (!enc_pending) return;
  int dir = enc_pending > 0 ? 1 : -1;
  enc_phase = (enc_phase + dir) & 3;
  if ((enc_phase & 1) == 0) enc_pending -= dir;
  port_in[1] = (port_in[1] & 0x3f) | seq[enc_phase];
  hw_set_ir (0x48);
}

/* ---- PC/USB port = UART6 (fw RX ISR 0xC1FB0, line parser 0xC3A6C). D72_PCPORT=tcpport exposes it
   on 127.0.0.1 (one client). CTS (P1.1, active low) is asserted while the emulator runs.
   D72_CATLOG=file records every byte both ways. ---- */
static int pc_lfd = -1, pc_cfd = -1; static FILE *catlog; static int catlog_dir = -1;
static void catlog_byte (int dir, unsigned char c)
{
  if (!catlog) return;
  if (dir != catlog_dir) { fprintf (catlog, "%s%s ", catlog_dir >= 0 ? "\n" : "", dir ? "<-" : "->"); catlog_dir = dir; }
  if (c == 13) fputs ("\\r", catlog); else if (c >= 32 && c < 127) fputc (c, catlog); else fprintf (catlog, "\\x%02x", c);
  if (c == 13) { fputc ('\n', catlog); catlog_dir = -1; }
  fflush (catlog);
}
/* ---- stand-in for the external TNC chip on UART5 (our own minimal model). The firmware opens U5,
   resets the chip (P7.5) and waits up to 5 s for its banner: "Release <4-char version> ..." (handler
   0xD6960, needs 5 tokens) and "Checksum $<4 hex>" (0xD698A). We send both 1.5 s after U5 is
   opened; afterwards the chip only listens. D72_TNC=0 disables it; D72_TNCLOG=file logs U5 TX. ---- */
static FILE *tnclog;
void tnc_from_cpu (unsigned char c); void tnc_poll (unsigned long long now); void tnc_init (void);
void tnc_rx_frame (const unsigned char *f, int n); void tnc_report (void);   /* emu/tnc.c */
void pcport_tx (int u, unsigned char c)
{
  if (u == 5 && tnclog) { if (c == 13) fputs ("\\r\n", tnclog); else if (c >= 32 && c < 127) fputc (c, tnclog); else fprintf (tnclog, "<%02x>", c); fflush (tnclog); }
  if (u == 5) tnc_from_cpu (c);
  if (u == 0) { extern void rfmcu_from_cpu (unsigned char, unsigned long long); extern unsigned long long hw_cycles; rfmcu_from_cpu (c, hw_cycles / 3); }
  if (u != 6) return;
  catlog_byte (1, c);
  if (pc_cfd >= 0 && send (pc_cfd, &c, 1, MSG_NOSIGNAL) < 0) { close (pc_cfd); pc_cfd = -1; }
}
static void pcport_open (int port)
{
  struct sockaddr_in sa = { 0 }; int one = 1;
  pc_lfd = socket (AF_INET, SOCK_STREAM, 0);
  setsockopt (pc_lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sa.sin_family = AF_INET; sa.sin_port = htons (port); sa.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
  if (bind (pc_lfd, (struct sockaddr *) &sa, sizeof sa) || listen (pc_lfd, 1)) { perror ("pcport"); exit (1); }
  fcntl (pc_lfd, F_SETFL, O_NONBLOCK);
  fprintf (stderr, "pcport: UART6 on 127.0.0.1:%d\n", port);
}
static void pcport_poll (void)
{
  extern void uart_feed (int, unsigned char); extern int uart_rx_space (int);
  if (pc_lfd >= 0 && pc_cfd < 0)
    { pc_cfd = accept (pc_lfd, 0, 0); if (pc_cfd >= 0) { fcntl (pc_cfd, F_SETFL, O_NONBLOCK); fprintf (stderr, "pcport: client connected\n"); } }
  if (pc_cfd >= 0)
    {
      unsigned char b[64]; int n = uart_rx_space (6); if (n > (int) sizeof b) n = sizeof b;
      if (n <= 0) return;
      n = recv (pc_cfd, b, n, 0);
      if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) { close (pc_cfd); pc_cfd = -1; fprintf (stderr, "pcport: client gone\n"); return; }
      for (int i = 0; i < n; i++) { uart_feed (6, b[i]); catlog_byte (0, b[i]); }
    }
}

extern int live_on; void live_poll (unsigned long long now);          /* emu/live.c */
extern int audio_on; void audio_init (void); void audio_poll (void); void audio_close (void); int audio_play (int, const char *, double);   /* emu/audio.c */
static volatile sig_atomic_t stop_req;
int cpu_stopped;   /* N30: STOP mode, all clocks off until an enabled interrupt is requested */
static void on_term (int sig) { stop_req = 1; }

static const char *fixed_names[] = { "UND", "INTO", "BRK", "ADDR-MATCH", "SINGLE-STEP", "WDT/OSC/VDET", "DBC", "NMI", "RESET" };

#ifndef D72_WEB
int main (int argc, char **argv)
{
  const char *img = 0, *logp = 0, *rep = 0, *png = 0, *keys = 0, *eep = 0;
  double minsn = 50; int verbose_pc = 0, o;
  while ((o = getopt (argc, argv, "n:l:r:p:k:e:v")) != -1)
    switch (o)
      {
      case 'n': minsn = atof (optarg); break;
      case 'l': logp = optarg; break;
      case 'r': rep = optarg; break;
      case 'p': png = optarg; break;
      case 'k': keys = optarg; break;
      case 'e': eep = optarg; break;
      case 'v': verbose_pc++; break;
      default: fprintf (stderr, "usage\n"); return 1;
      }
  if (optind >= argc) { fprintf (stderr, "need image\n"); return 1; }
  img = argv[optind];
  init_mem (); hw_init ();
  memset (d72_mem + IMG_BASE, 0xff, 0x100000 - IMG_BASE);
  memset (d72_mem + 0xE000, 0xff, 0x2000);           /* data flash erased (INFERRED) */
  FILE *f = fopen (img, "rb"); if (!f) { perror (img); return 1; }
  size_t n = fread (d72_mem + IMG_BASE, 1, 0xF0000 - IMG_BASE, f); fclose (f);
  fprintf (stderr, "loaded %zu bytes at %05x\n", n, IMG_BASE);
  { extern FILE *uart_txlog; if (getenv ("D72_UARTLOG")) uart_txlog = fopen (getenv ("D72_UARTLOG"), "w"); }
  if (logp) hw_set_log (fopen (logp, "w"));
  if (getenv ("D72_LCDLOG")) lcd_log = fopen (getenv ("D72_LCDLOG"), "w");
  ee_load (eep);
  { extern void ad_set (int, unsigned); char *e = getenv ("D72_AD");      /* "idx=val,..." idx=grp*8+ch */
    if (e) for (char *t = strtok (strdup (e), ","); t; t = strtok (0, ",")) { int k; unsigned v; if (sscanf (t, "%i=%i", &k, &v) == 2) ad_set (k, v); } }
  if (getenv ("D72_CATLOG")) catlog = fopen (getenv ("D72_CATLOG"), "w");
  if (getenv ("D72_PCPORT")) pcport_open (atoi (getenv ("D72_PCPORT")));
  if (getenv ("D72_TNCLOG")) tnclog = fopen (getenv ("D72_TNCLOG"), "w");
  tnc_init (); audio_init (); { extern void live_init (void); live_init (); } { extern void rfmcu_init (void); rfmcu_init (); }
  { extern int dest_straps; char *e = getenv ("D72_DEST");     /* market straps, see d72hw.c */
    if (e) dest_straps = *e == 'K' || *e == 'k' || *e == 'A' || *e == 'a' ? 0x18 : *e == 'E' || *e == 'e' ? 2 : *e == 'J' || *e == 'j' ? 0
                       : *e == 'M' || *e == 'm' ? 3 : atoi (e) & 31;
    fprintf (stderr, "dest: straps %02x\n", dest_straps); }
  port_in[1] &= ~0x02;               /* P1.1 = CTS from the PC side, asserted (low) */
  signal (SIGTERM, on_term); signal (SIGINT, on_term);
  m32c_set_cpu (CPU_M16C);
  if (getenv ("D72_PROG"))           /* [PTT]+[1 MARK] at power-on: serial update first (emu/bootprog.c) */
    { extern int bootprog_session (int); if (bootprog_session (atoi (getenv ("D72_PROG")))) return 2; }
  standin_boot ();
  if (keys) { scr = fopen (keys, "r"); if (!scr) perror (keys); }

  unsigned bp[32], bpc[32] = { 0 }; int nbp = 0; unsigned bpmax = getenv ("D72_BPMAX") ? atoi (getenv ("D72_BPMAX")) : 3;
  if (getenv ("D72_BP")) for (char *t = strtok (strdup (getenv ("D72_BP")), ","); t && nbp < 32; t = strtok (0, ",")) bp[nbp++] = strtoul (t, 0, 16);
  unsigned long long snap_every = getenv ("D72_SNAP_EVERY") ? (unsigned long long) (atof (getenv ("D72_SNAP_EVERY")) * 1e6) : 0;
  const char *snap_pfx = getenv ("D72_SNAP_PFX") ? getenv ("D72_SNAP_PFX") : "snap";
  { extern unsigned d72_wr_lo, d72_wr_hi; char *e = getenv ("D72_WATCHR");
    if (e) { d72_wr_lo = strtoul (e, &e, 16); d72_wr_hi = *e == '-' ? strtoul (e + 1, 0, 16) : d72_wr_lo; } }
  { extern void wtrace_init (const char *); if (getenv ("D72_WTRACE")) wtrace_init (getenv ("D72_WTRACE")); }
  { extern unsigned d72_watch; if (getenv ("D72_WATCH")) d72_watch = strtoul (getenv ("D72_WATCH"), 0, 16); }
  unsigned long long total = (unsigned long long) (minsn * 1e6), i;
  static unsigned hist[0x100000 >> 4];
  static unsigned ring[256], rsp[256]; unsigned ri = 0;
  unsigned long long next_poll = 0;                    /* every 0.5 ms, without a division per instruction */
  for (i = 0; i < total; i++)
    {
      /* wake from STOP before the interrupt is dispatched: dispatching first took the request away and the CPU never woke */
      if (cpu_stopped)
        { int vec, ic; if ((get_reg (flags) & FLAGBIT_I) && hw_irq_pending (&vec, &ic) > ((get_reg (flags) >> 12) & 7))
            { cpu_stopped = 0; extern unsigned long long hw_cycles; fprintf (stderr, "stop mode: wake by IC 0x%02x t=%llums\n", ic, hw_cycles / 3 / 7373); }
          else { extern unsigned long long hw_cycles; hw_cycles += CYC_PER_INSN;   /* time runs for the script, timers do not */
                 if (live_on && i >= next_poll) { next_poll = i + INSN_PER_MS; extern void live_idle (unsigned long long); live_idle (i); }
                 if (scr && i >= scr_next) script_step (i); if (stop_req) break; if (next_poll <= i) next_poll = i + 1; continue; } }
      if ((i & 7) == 0 && (get_reg (flags) & FLAGBIT_I))
        {
          int vec, ic, lvl = hw_irq_pending (&vec, &ic);
          if (lvl > ((get_reg (flags) >> 12) & 7))
            trigger_peripheral_interrupt (vec, ic);
        }
      unsigned cpc = get_reg (pc) & 0xfffff;
      if (cpc >= STUB_FIXED && cpc < STUB_FIXED + 36)
        {
          fprintf (stderr, "fixed vector %s taken at insn %llu (stacked pc=%05lx)\n",
                   fixed_names[(cpc - STUB_FIXED) / 4], i, mem_get_psi (get_reg (sp)) & 0xfffff);
          break;
        }
      for (int b = 0; b < nbp; b++) if (cpc == bp[b] && bpc[b]++ < bpmax)
        fprintf (stderr, "BP %05x insn=%llu r0=%04x r1=%04x r2=%04x r3=%04x a0=%04x a1=%04x sp=%04x fb=%04x ret=%05lx\n", cpc, i,
                 get_reg (r0), get_reg (r1), get_reg (r2), get_reg (r3), get_reg (a0), get_reg (a1), get_reg (sp), get_reg (fb),
                 mem_get_psi (get_reg (sp)) & 0xfffff),
        ({ char *e = getenv ("D72_BPDUMP"); unsigned ad, ln;          /* D72_BPDUMP=addr:len dumped at each BP hit */
           if (e && sscanf (e, "%x:%x", &ad, &ln) == 2) { fprintf (stderr, "BPDUMP %05x:", ad);
             for (unsigned k = 0; k < ln; k++) fprintf (stderr, " %02x", d72_mem[(ad + k) & 0xfffff]); fprintf (stderr, "\n"); } 0; });
      if (cpc == 0x8c6d5) { extern int ee_dbg; ee_dbg = 40; }
      hist[cpc >> 4]++;
      rsp[ri & 255] = get_reg (sp) | (get_reg (flags) & 0x80) << 9; ring[ri++ & 255] = cpc;
      m32c_opcode_pc = cpc;
      step_result = 0;
      int rc = decode_opcode ();
      if (rc != 0 && !M32C_STEPPED (rc)) { fprintf (stderr, "stop rc=%d pc=%05x\n", rc, cpc); break; }
      hw_tick (CYC_PER_INSN);
      if (audio_on) audio_poll ();
      { extern int sw_reset_req; extern void hw_soft_reset (void);
        if (sw_reset_req) { fprintf (stderr, "software reset (PM03) at insn %llu pc=%05x\n", i, cpc); hw_soft_reset (); standin_boot (); } }
      if (scr && i >= scr_next) script_step (i);
      if (enc_pending && (i % (INSN_PER_MS * 4)) == 0) encoder_step ();
      if (i == next_poll) { next_poll += INSN_PER_MS / 2; extern void uart_rx_tick (void); uart_rx_tick (); if (pc_lfd >= 0) pcport_poll (); tnc_poll (i); if (live_on) live_poll (i); { extern void rfmcu_poll (unsigned long long); rfmcu_poll (i); } }
      if (stop_req) { fprintf (stderr, "stop: terminated\n"); i = total; break; }
      if (snap_every && i && (i % snap_every) == 0)
        { char nm[512]; snprintf (nm, sizeof nm, "%s_%03llu.png", snap_pfx, i / snap_every); lcd_png (nm, 3); }
      if (verbose_pc && (i % 5000000) == 0) fprintf (stderr, "%llu pc=%05x\n", i, cpc);
    }
  if (i < total) { fprintf (stderr, "last pcs:"); for (int k = 0; k < 256; k++) fprintf (stderr, "%s%05x/%05x", k % 8 ? " " : "\n ", ring[(ri + k) & 255], rsp[(ri + k) & 255]); fprintf (stderr, "\n"); }
  fprintf (stderr, "ran %llu insns, pc=%05x sp=%04x flg=%04x\n", i, get_reg (pc), get_reg (sp), get_reg (flags));
  /* hottest 16-byte PC buckets */
  for (int k = 0; k < 12; k++)
    {
      unsigned best = 0, bi = 0;
      for (unsigned j = 0; j < (0x100000 >> 4); j++) if (hist[j] > best) { best = hist[j]; bi = j; }
      if (!best) break;
      fprintf (stderr, "  hot %05x  %u\n", bi << 4, best); hist[bi] = 0;
    }
  if (getenv ("D72_DUMP"))           /* D72_DUMP=addr:len,... hex dump of RAM at the end */
    for (char *t = strtok (strdup (getenv ("D72_DUMP")), ","); t; t = strtok (0, ","))
      { unsigned ad, ln = 16; sscanf (t, "%x:%x", &ad, &ln);
        for (unsigned k = 0; k < ln; k++)
          { if (k % 16 == 0) fprintf (stderr, "%sDUMP %05x:", k ? "\n" : "", ad + k);
            fprintf (stderr, " %02x", d72_mem[(ad + k) & 0xfffff]); }
        fprintf (stderr, "\n"); }
  if (rep) { FILE *r = fopen (rep, "w"); hw_report (r); fclose (r); }
  if (png) lcd_png (png, 4);
  if (getenv ("D72_LCDTXT")) { FILE *t = fopen (getenv ("D72_LCDTXT"), "w"); lcd_dump_text (t); fclose (t); }
  { extern unsigned long ee_reads, ee_writes; fprintf (stderr, "eeprom: %lu reads %lu writes\n", ee_reads, ee_writes); }
  tnc_report (); { extern void rtc_report (void); rtc_report (); } { extern void hw_dbg_timers (void); hw_dbg_timers (); }
  ee_save (eep); audio_close ();
  return 0;
}
#endif /* D72_WEB */
