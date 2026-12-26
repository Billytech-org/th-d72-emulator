/* tnc.c -- stand-in for the TH-D72's external TNC chip on UART5. Our own code.
   What the firmware expects (docs/GPS_APRS.md): after U5 is opened and the chip reset (P7.5) it
   waits for the banner "Release x x x <ver>" (5th token = version, N55) + "Checksum $hhhh", then programs the chip with
   TNC2-style text commands (MY, U, HB, ...). For a beacon it sends `MY call`, `U dest v path`,
   `k` (converse), one info line, and three Ctrl-C.
   This model: command mode collects CR lines and keeps MY / U (unproto dest + digipeaters);
   `k`/`CONV` enters converse mode where each CR-terminated line becomes one AX.25 UI frame
   (ctrl 0x03, PID 0xF0). Frames go to a KISS file (D72_KISS=file, appended) and to a TCP KISS
   port (D72_KISSPORT=port, one client). Frames from the KISS client, or injected by the script
   (`rxhex HEX` = raw AX.25 frame without FCS), are handed to the radio as TNC2 monitor lines
   "SRC>DEST,DIGI*:info" on U5 RX (format chosen to match the firmware's parser, see
   docs/GPS_APRS.md "Receive path"). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <ctype.h>
#include <sys/socket.h>
#include <netinet/in.h>

void uart_feed (int u, unsigned char c);
#define INSN_PER_MS 7373ULL

int tnc_reset_seen;
static unsigned long long tnc_due;
static int tnc_on = 1;
static FILE *kissf;
static int k_lfd = -1, k_cfd = -1;
static char my[16] = "NOCALL", dest[16] = "APK003", digis[8][16]; static int ndigi;
static int conv;                       /* 0 = command mode, 1 = converse */
static char line[512]; static int ll;
static unsigned long frames_tx, frames_rx;
int tnc_rxfmt;
static unsigned long long tnc_now, ptt_off_at;  /* PTT model: P11.1 low while the chip transmits (fw 0xD6B2C -> 0x6219) */
static int txd = 34;                           /* TXDELAY in 10 ms units (TNC2 'TX n') */
static void sky_heard (const char *info, int n);
static char sky_trp[16]; static int sky_on;                         /* D72_TNCFMT: 0 = TNC2 one line (default), 1 = header line + info line */

/* ---- AX.25 address field: 6 chars shifted left, SSID byte 0b0CRRSSSx ---- */
static int put_call (unsigned char *p, const char *call, int last, int hbit)
{
  char c[16]; int ssid = 0; strncpy (c, call, 15); c[15] = 0;
  char *d = strchr (c, '-'); if (d) { *d = 0; ssid = atoi (d + 1); }
  int star = strchr (c, '*') != 0; if (star) *strchr (c, '*') = 0;
  for (int i = 0; i < 6; i++) p[i] = (i < (int) strlen (c) ? toupper ((unsigned char) c[i]) : ' ') << 1;
  p[6] = 0x60 | (ssid & 15) << 1 | (last ? 1 : 0) | ((hbit || star) ? 0x80 : 0);
  return 7;
}
static int build_ui (unsigned char *f, const char *info, int n)
{
  int k = 0;
  k += put_call (f + k, dest, 0, 1);               /* command frame: dest C bit set, src C bit clear */
  k += put_call (f + k, my, ndigi == 0, 0); f[13] &= 0x7f;
  for (int i = 0; i < ndigi; i++) k += put_call (f + k, digis[i], i == ndigi - 1, 0);
  f[k++] = 0x03; f[k++] = 0xf0;
  memcpy (f + k, info, n); return k + n;
}
extern int audio_on; int audio_send (const unsigned char *f, int n, int txd_ms);   /* emu/audio.c: real AFSK on the air */
static void kiss_out (const unsigned char *f, int n)
{
  audio_send (f, n, txd * 10);
  unsigned char o[1200]; int k = 0;
  o[k++] = 0xc0; o[k++] = 0x00;
  for (int i = 0; i < n; i++)
    if (f[i] == 0xc0) { o[k++] = 0xdb; o[k++] = 0xdc; }
    else if (f[i] == 0xdb) { o[k++] = 0xdb; o[k++] = 0xdd; }
    else o[k++] = f[i];
  o[k++] = 0xc0;
  if (kissf) { fwrite (o, 1, k, kissf); fflush (kissf); }
  if (k_cfd >= 0 && send (k_cfd, o, k, MSG_NOSIGNAL) < 0) { close (k_cfd); k_cfd = -1; }
}
/* N39: TNC2 KISS mode. The M16C never sends KISS itself (no `KISS` string in V1.07); a PC in PACKET mode
   (PC port passed straight to the chip) sends `KISS ON` + `RESTART` (In-Depth Manual 5.1.3). Then the chip
   takes KISS frames from the host (cmd 0 = data, 1 = TXDELAY) and hands received frames back KISS-framed;
   C0 FF C0 leaves KISS. No digipeating in KISS (the host does that). */
static int kiss_armed, kiss_mode; static unsigned char hk[1200]; static int hkn, hkesc;
static void key_ptt (int bytes)
{ if (audio_on) return;                          /* audio.c keys P11.1 for exactly as long as the packet lasts */
  extern unsigned char port_in[]; port_in[11] &= ~0x02;
  unsigned ms = txd * 10 + (unsigned) (bytes + 4) * 8 * 1000 / 1200;
  ptt_off_at = tnc_now + (unsigned long long) ms * INSN_PER_MS; }
static void host_kiss (unsigned char c)
{
  if (c == 0xc0)
    { if (hkn == 1 && hk[0] == 0xff) { kiss_mode = kiss_armed = 0; fprintf (stderr, "tnc: KISS off (C0 FF C0) @%llu ms\n", tnc_now / INSN_PER_MS); }
      else if (hkn > 15 && (hk[0] & 0x0f) == 0)
        { kiss_out (hk + 1, hkn - 1); frames_tx++; key_ptt (hkn - 1);
          fprintf (stderr, "tnc: KISS TX %d bytes from host @%llu ms\n", hkn - 1, tnc_now / INSN_PER_MS); }
      else if (hkn == 2 && (hk[0] & 0x0f) == 1) { txd = hk[1]; fprintf (stderr, "tnc: KISS TXDELAY %d\n", txd); }
      hkn = 0; hkesc = 0; return; }
  if (c == 0xdb) { hkesc = 1; return; }
  if (hkesc) { c = c == 0xdc ? 0xc0 : c == 0xdd ? 0xdb : c; hkesc = 0; }
  if (hkn < (int) sizeof hk) hk[hkn++] = c;
}
static void send_frame (const char *info, int n)
{
  unsigned char f[600]; int k = build_ui (f, info, n);
  kiss_out (f, k); frames_tx++;
  key_ptt (k);                                                         /* key the transmitter: TXDELAY + frame at 1200 bps */
  if (!strcasecmp (dest, "SC2")) sky_heard (info, n);
  fprintf (stderr, "tnc: TX UI %s>%s%s%s (%d info bytes) @%llu ms\n", my, dest, ndigi ? "," : "", ndigi ? digis[0] : "", n, tnc_now / INSN_PER_MS);
}

/* N26: digipeater settings the firmware programs into the chip (0xD5A78-0xD5D40, APRS block *0x629A):
   DIG ON|OF (+0x271, 3K0), UI ON|OF <aliases|%> (+0x275/+0x276, 3M0/3M1), UIC <s> (+0x273), UIF <alias>,ID|NOID|FIRST
   or % (+0x2A7/+0x2A8/+0x2AE, 3N0-3N2), UIT <alias> or % (+0x2A0/+0x2A1, 3O0/3O1). Our generic TNC2-style model. */
static int dig_on, ui_on, uic = 28, uif_mode; static char ui_alias[64], uif_alias[16], uit_alias[16];
static unsigned dup_hash[8]; static unsigned long long dup_at[8]; static int dup_i;
static void digi_cmd (const char *w, const char *arg)
{
  char a[64]; strncpy (a, arg, 63); a[63] = 0; for (char *c = a; *c; c++) *c = toupper ((unsigned char) *c);
  if (!strcmp (w, "DIG")) dig_on = !strncmp (a, "ON", 2);
  else if (!strcmp (w, "UI")) { ui_on = !strncmp (a, "ON", 2); char *t = strchr (a, ' '); strcpy (ui_alias, t && t[1] != '%' ? t + 1 : ""); }
  else if (!strcmp (w, "UIC")) uic = atoi (a);
  else if (!strcmp (w, "UIF")) { uif_alias[0] = 0; uif_mode = 0; if (a[0] != '%') { char *c = strchr (a, ','); if (c) { *c = 0; uif_mode = !strcmp (c + 1, "NOID") ? 1 : !strcmp (c + 1, "FIRST") ? 2 : 0; } strncpy (uif_alias, a, 15); } }
  else if (!strcmp (w, "UIT")) { uit_alias[0] = 0; if (a[0] != '%') strncpy (uit_alias, a, 15); }
  fprintf (stderr, "tnc: digi DIG %d UI %d '%s' UIC %d UIF '%s' mode %d UIT '%s'\n", dig_on, ui_on, ui_alias, uic, uif_alias, uif_mode, uit_alias);
}

static void command (char *s)
{
  while (*s == ' ') s++;
  char w[16] = { 0 }; int i = 0;
  while (s[i] && s[i] != ' ' && i < 15) { w[i] = toupper ((unsigned char) s[i]); i++; }
  char *arg = s + i; while (*arg == ' ') arg++;
  if (!strcmp (w, "MY") && *arg) { strncpy (my, arg, 15); my[15] = 0; char *e = strchr (my, ' '); if (e) *e = 0; }
  else if (!strcmp (w, "U") || !strcmp (w, "UNPROTO"))
    { /* U DEST [V|VIA] D1[,D2 ...] */
      char buf[256]; strncpy (buf, arg, 255); buf[255] = 0; ndigi = 0;
      char *t = strtok (buf, " ,");
      if (t) { strncpy (dest, t, 15); dest[15] = 0; }
      while ((t = strtok (0, " ,")))
        { if (!strcasecmp (t, "v") || !strcasecmp (t, "via")) continue;
          if (ndigi < 8) { strncpy (digis[ndigi], t, 15); digis[ndigi][15] = 0; ndigi++; } }
    }
  else if (!strcmp (w, "DIG") || !strcmp (w, "UI") || !strcmp (w, "UIC") || !strcmp (w, "UIF") || !strcmp (w, "UIT")) digi_cmd (w, arg);
  else if (!strcmp (w, "HB")) { extern void afsk_baud (int); if (atoi (arg) > 0) { afsk_baud (atoi (arg)); fprintf (stderr, "tnc: %d baud\n", atoi (arg)); } }   /* menu 311 Data Speed */
  else if (!strcmp (w, "TX") || !strcmp (w, "TXDELAY")) { if (*arg) txd = atoi (arg); }
  else if (!strcmp (w, "K") || !strcmp (w, "CONV") || !strcmp (w, "CONVERSE")) conv = 1;
  else if (!strcmp (w, "KISS")) kiss_armed = !strncasecmp (arg, "ON", 2);
  else if (!strcmp (w, "RESTART") && kiss_armed) { kiss_mode = 1; hkn = 0; fprintf (stderr, "tnc: KISS mode on @%llu ms\n", tnc_now / INSN_PER_MS); }
  else if (!strcmp (w, "GPSS"))
    { /* N16: the radio's waypoint output (menus 332/340-342) = "GPSS <sentence>", text the chip sends out of
         its GPS/COM jack. Logged; D72_COMOUT=file collects the sentences. */
      static FILE *com; if (!com && getenv ("D72_COMOUT")) com = fopen (getenv ("D72_COMOUT"), "w");
      fprintf (stderr, "tnc: COM out %s @%llu ms\n", arg, tnc_now / INSN_PER_MS);
      if (com) { fprintf (com, "%s\n", arg); fflush (com); }
    }
}

/* byte from the M16C (U5 TX) */
void tnc_from_cpu (unsigned char c)
{
  if (kiss_mode) { host_kiss (c); return; }
  if (c == 0x03) { conv = 0; ll = 0; return; }            /* Ctrl-C: back to command mode */
  if (c == '\n') return;
  if (c == '\r')
    {
      line[ll] = 0;
      { static int lg = -1; if (lg < 0) lg = getenv ("D72_TNCLINES") != 0;   /* N39: log every line the M16C sends the chip (D72_TNCLOG = U5 byte file) */
        if (lg && ll) fprintf (stderr, "tnc: %s %s @%llu ms\n", conv ? "conv" : "cmd ", line, tnc_now / INSN_PER_MS); }
      if (conv) { if (ll) send_frame (line, ll); }
      else if (ll) command (line);
      ll = 0; return;
    }
  if (ll < (int) sizeof line - 1) line[ll++] = c;
}

/* U5 RX towards the M16C: the UART model holds 255 bytes, a busy channel delivers more, so lines wait here. */
static unsigned char oq[32768]; static int oqh, oqt; int uart_rx_space (int u);
static void u5_pump (void) { while (oqh != oqt && uart_rx_space (5) > 8) { uart_feed (5, oq[oqt]); oqt = (oqt + 1) & 32767; } }
static void u5_put (unsigned char c) { int nx = (oqh + 1) & 32767; if (nx != oqt) { oq[oqh] = c; oqh = nx; } u5_pump (); }
/* D72_GRAB=DIR: an LCD screenshot after every packet handed to the radio (D72_GRABMS radio ms later, default 900). */
void lcd_png (const char *path, int scale);
static struct { unsigned long long at; char nm[40]; } grab[64]; static int gh, gt, gn;
static void grab_later (const char *call)
{ if (!getenv ("D72_GRAB") || ((gh + 1) & 63) == gt) return; int ms = getenv ("D72_GRABMS") ? atoi (getenv ("D72_GRABMS")) : 900;
  char c[16]; int k = 0; for (; call[k] && k < 12; k++) c[k] = isalnum ((unsigned char) call[k]) || call[k] == '-' ? call[k] : '_'; c[k] = 0;
  grab[gh].at = tnc_now + (unsigned long long) ms * INSN_PER_MS / 2; snprintf (grab[gh].nm, 40, "%04d_%s.png", ++gn, c); gh = (gh + 1) & 63; }
static void grab_poll (void) { while (gh != gt && tnc_now >= grab[gt].at) { char p[600]; snprintf (p, sizeof p, "%s/%s", getenv ("D72_GRAB"), grab[gt].nm); lcd_png (p, 4); gt = (gt + 1) & 63; } }
int tnc_open;                                       /* banner sent since the last U5 open: the chip is running */
/* ---- receive: AX.25 frame (no FCS) -> TNC2 monitor text on U5 RX ---- */
static int get_call (const unsigned char *p, char *o)
{
  int k = 0;
  for (int i = 0; i < 6; i++) { char ch = p[i] >> 1; if (ch != ' ') o[k++] = ch; }
  int ssid = (p[6] >> 1) & 15; if (ssid) k += sprintf (o + k, "-%d", ssid);
  o[k] = 0; return p[6] & 1;
}
/* N26 digipeat model: the next unused hop (first digi without H bit) is checked against MY (DIG), the UI aliases
   (UIdigi: replaced by MY*), the UIflood alias (WIDEn-N style: SSID - 1, ID/FIRST insert MY* in front, NOID not) and
   the UItrace alias (MY* inserted, SSID - 1). Duplicates (same frame within UIC s) are dropped. Output = KISS + PTT. */
static void digipeat (const unsigned char *f, int n, int nd, int lastrep, char dg[][16])
{
  int h = lastrep + 1; if (h >= nd || !dig_on && !ui_on && !uif_alias[0] && !uit_alias[0]) return;
  char call[16]; strcpy (call, dg[h]); char base[16]; strcpy (base, call); char *dash = strchr (base, '-'); int ssid = dash ? atoi (dash + 1) : 0; if (dash) *dash = 0;
  int how = 0;                                          /* 1 replace by MY*, 2 decrement, 3 insert MY* + decrement */
  if (dig_on && !strcasecmp (call, my)) how = 1;
  else if (ui_on && ui_alias[0]) { char l[64]; strcpy (l, ui_alias); for (char *t = strtok (l, ","); t; t = strtok (0, ",")) if (!strcasecmp (t, call)) how = 1; }
  if (!how && uif_alias[0] && !strncasecmp (base, uif_alias, strlen (uif_alias)) && ssid > 0) how = uif_mode == 1 ? 2 : uif_mode == 2 && lastrep >= 0 ? 2 : 3;
  if (!how && uit_alias[0] && !strncasecmp (base, uit_alias, strlen (uit_alias)) && ssid > 0) how = 3;
  if (!how) return;
  unsigned hs = 2166136261u; for (int i = 0; i < 14; i++) hs = (hs ^ f[i]) * 16777619u;
  int p = 14 + 7 * nd; for (int i = p; i < n; i++) hs = (hs ^ f[i]) * 16777619u;
  for (int i = 0; i < 8; i++)
    if (dup_at[i] && dup_hash[i] == hs && tnc_now - dup_at[i] < (unsigned long long) uic * 1000 * INSN_PER_MS) { fprintf (stderr, "tnc: digi dup dropped (UIC %d s)\n", uic); return; }
  dup_hash[dup_i] = hs; dup_at[dup_i] = tnc_now; dup_i = (dup_i + 1) & 7;
  unsigned char o[700]; int k = 14; memcpy (o, f, 14); o[13] &= ~1;
  char path[8][16]; int ph[8], np = 0;
  for (int i = 0; i < nd; i++)
    { if (i == h)
        { if (how == 1) { strcpy (path[np], my); ph[np++] = 1; continue; }
          if (how == 3 && np < 8) { strcpy (path[np], my); ph[np++] = 1; }
          if (np < 8) { if (ssid - 1 > 0) sprintf (path[np], "%s-%d", base, ssid - 1); else strcpy (path[np], base); ph[np++] = ssid - 1 == 0; }
          continue; }
      if (np < 8) { strcpy (path[np], dg[i]); ph[np++] = (f[14 + 7 * i + 6] & 0x80) != 0; } }
  for (int i = 0; i < np; i++) k += put_call (o + k, path[i], i == np - 1, ph[i]);
  memcpy (o + k, f + p, n - p); k += n - p;
  kiss_out (o, k); frames_tx++;
  if (!audio_on) { extern unsigned char port_in[]; port_in[11] &= ~0x02;
    ptt_off_at = tnc_now + (unsigned long long) (txd * 10 + (unsigned) (k + 4) * 8 * 1000 / 1200) * INSN_PER_MS; }
  char t[300]; int q = 0; for (int i = 0; i < np; i++) q += sprintf (t + q, ",%s%s", path[i], ph[i] ? "*" : "");
  fprintf (stderr, "tnc: DIGI %s hop %s -> path%s @%llu ms\n", how == 1 ? "replace" : how == 2 ? "flood" : "trace/ID", call, t, tnc_now / INSN_PER_MS);
}
void tnc_rx_frame (const unsigned char *f, int n)
{
  char d[16], s[16], h[600]; int k = 0, p;
  if (n < 16) return;
  if (kiss_mode)
    { u5_put ( 0xc0); u5_put ( 0x00);
      for (int i = 0; i < n; i++)
        if (f[i] == 0xc0) { u5_put ( 0xdb); u5_put ( 0xdc); }
        else if (f[i] == 0xdb) { u5_put ( 0xdb); u5_put ( 0xdd); }
        else u5_put ( f[i]);
      u5_put ( 0xc0); frames_rx++;
      fprintf (stderr, "tnc: RX -> radio as KISS (%d bytes)\n", n); return; }
  get_call (f, d); int last = get_call (f + 7, s); p = 14;
  k += sprintf (h + k, "%s>%s", s, d);
  int lastrep = -1, nd = 0; char dg[8][16]; int hb[8];
  while (!last && p + 7 <= n && nd < 8) { last = get_call (f + p, dg[nd]); hb[nd] = f[p + 6] & 0x80; if (hb[nd]) lastrep = nd; nd++; p += 7; }
  for (int i = 0; i < nd; i++) k += sprintf (h + k, ",%s%s", dg[i], i == lastrep ? "*" : "");
  p += 2;                                             /* control + PID */
  if (tnc_rxfmt == 1) { k += sprintf (h + k, ":\r"); }
  else k += sprintf (h + k, ":");
  for (int i = p; i < n && k < (int) sizeof h - 2; i++) h[k++] = f[i];
  h[k++] = '\r'; h[k] = 0;
  for (int i = 0; i < k; i++) u5_put ( h[i]);
  frames_rx++; grab_later (s);
  digipeat (f, n, nd, lastrep, dg);
  fprintf (stderr, "tnc: RX -> radio: %.*s\n", k - 1, h);
}

/* KISS client -> radio */
static unsigned char kin[1200]; static int kn, kesc, kgot;
static void kiss_in (unsigned char c)
{
  if (c == 0xc0) { if (kgot && kn > 1 && (kin[0] & 0x0f) == 0) tnc_rx_frame (kin + 1, kn - 1); kn = 0; kgot = 1; kesc = 0; return; }
  if (c == 0xdb) { kesc = 1; return; }
  if (kesc) { c = c == 0xdc ? 0xc0 : c == 0xdd ? 0xdb : c; kesc = 0; }
  if (kn < (int) sizeof kin) kin[kn++] = c;
}

static int rig_ts2000;                 /* D72_RIG=2000: answer ID019 and the TS-2000 IF layout (E19) */
void tnc_init (void)
{
  if (getenv ("D72_TNC") && atoi (getenv ("D72_TNC")) == 0) tnc_on = 0;
  if (getenv ("D72_SKYTRP")) { sky_on = 1; strncpy (sky_trp, *getenv ("D72_SKYTRP") ? getenv ("D72_SKYTRP") : "N0CALL-1", 15);
                              fprintf (stderr, "tnc: Sky Command Transporter stand-in %s (HF rig simulated)\n", sky_trp); }
  if (getenv ("D72_RIG") && atoi (getenv ("D72_RIG")) == 2000) rig_ts2000 = 1;
  if (getenv ("D72_TNCFMT")) tnc_rxfmt = atoi (getenv ("D72_TNCFMT"));
  if (getenv ("D72_KISS")) kissf = fopen (getenv ("D72_KISS"), "ab");
  if (getenv ("D72_KISSPORT"))
    {
      struct sockaddr_in sa = { 0 }; int one = 1, port = atoi (getenv ("D72_KISSPORT"));
      k_lfd = socket (AF_INET, SOCK_STREAM, 0);
      setsockopt (k_lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
      sa.sin_family = AF_INET; sa.sin_port = htons (port); sa.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
      if (bind (k_lfd, (struct sockaddr *) &sa, sizeof sa) || listen (k_lfd, 1)) { perror ("kissport"); exit (1); }
      fcntl (k_lfd, F_SETFL, O_NONBLOCK);
      fprintf (stderr, "tnc: KISS on 127.0.0.1:%d\n", port);
    }
}

/* ---- Sky Command stand-in (E15): a Transporter with a Kenwood HF rig behind it ----
   D72_SKYTRP=CALL (default N0CALL-1) enables it. A UI frame to SC2 from the emulated radio (Commander)
   is "relayed" like the real Transporter does (SKYCOMMAND_RE.md): MO0/MO1 answered by the Transporter
   itself, everything else goes to a small simulated HF rig whose CAT answers come back as UI frames
   CALL>SC2 after the relay delay. Every command is logged on stderr as "sky: CMD -> REPLY". */
static long rig_fa = 14195000, rig_fb = 7100000; static int rig_md = 2, rig_ps = 1, rig_ft = 0, rig_fr = 0, rig_rt, rig_xt, rig_tx, rig_rit;
/* memory channels of the simulated rig (TS-480 style 00-99; E17): a few filled, the rest empty */
static long mem_f[100] = { 7074000, 14074000, 21074000, 28074000, 3573000, 10136000, 18100000, 24915000, 50313000, 14230000 };
static int mem_md[100] = { 2, 2, 2, 2, 2, 2, 2, 2, 2, 2 }, rig_mc = 0, rig_scan;
static char sky_q[2048]; static int sky_qn; static unsigned long long sky_due;
static void sky_reply (const char *r) { if (sky_qn + strlen (r) + 2 < sizeof sky_q) { strcpy (sky_q + sky_qn, r); sky_qn += strlen (r) + 1; } }
static long *rig_vfo (void) { return rig_fr == 2 ? &mem_f[rig_mc] : rig_fr ? &rig_fb : &rig_fa; }
static int *rig_mode (void) { return rig_fr == 2 ? &mem_md[rig_mc] : &rig_md; }
static void rig_cmd (const char *c)
{
  char r[96] = ""; int n = strlen (c);
  #define IS(x) (!strncmp (c, x, 2))
  if (!strcmp (c, "MO0") || !strcmp (c, "MO1")) snprintf (r, sizeof r, "%s;", c);      /* Transporter itself */
  else if (IS ("PS")) { if (n > 2) rig_ps = c[2] == '1'; else snprintf (r, sizeof r, "PS%d;", rig_ps); }
  else if (!rig_ps) ;                                                                   /* rig off: silent */
  else if (IS ("ID")) snprintf (r, sizeof r, "ID%03d;", rig_ts2000 ? 19 : 20);
  else if (IS ("AI")) ;
  else if (IS ("FA")) { if (n > 2) rig_fa = atol (c + 2); else snprintf (r, sizeof r, "FA%011ld;", rig_fa); }
  else if (IS ("FB")) { if (n > 2) rig_fb = atol (c + 2); else snprintf (r, sizeof r, "FB%011ld;", rig_fb); }
  else if (IS ("FR")) { if (n > 2) rig_fr = c[2] - '0'; else snprintf (r, sizeof r, "FR%d;", rig_fr); }
  else if (IS ("FT")) { if (n > 2) rig_ft = c[2] - '0'; else snprintf (r, sizeof r, "FT%d;", rig_ft); }
  else if (IS ("MD")) { if (n > 2) *rig_mode () = c[2] - '0'; else snprintf (r, sizeof r, "MD%d;", *rig_mode ()); }
  else if (IS ("RT")) { if (n > 2) rig_rt = c[2] == '1'; else snprintf (r, sizeof r, "RT%d;", rig_rt); }
  else if (IS ("XT")) { if (n > 2) rig_xt = c[2] == '1'; else snprintf (r, sizeof r, "XT%d;", rig_xt); }
  else if (IS ("RC")) rig_rit = 0;
  else if (IS ("RU")) rig_rit += n > 2 ? atoi (c + 2) : 10;
  else if (IS ("RD")) rig_rit -= n > 2 ? atoi (c + 2) : 10;
  else if (IS ("UP")) { if (rig_fr == 2) rig_mc = (rig_mc + 1) % 100; else *rig_vfo () += 1000; }  /* mic UP: next channel in memory mode */
  else if (IS ("DN")) { if (rig_fr == 2) rig_mc = (rig_mc + 99) % 100; else *rig_vfo () -= 1000; }
  else if (IS ("MC")) { if (n > 2) { int ch = atoi (c + 3); if (ch >= 0 && ch < 100) { rig_mc = ch; rig_fr = 2; } }   /* MC P1(bank 0) P2P2 */
                        else snprintf (r, sizeof r, "MC0%02d;", rig_mc); }
  else if (IS ("MR"))                                                                    /* MR P1 P2(space) P3P3: read channel */
    { int ch = n >= 6 ? atoi (c + 4) : rig_mc; if (ch < 0 || ch > 99) ch = 0;
      if (mem_f[ch]) snprintf (r, sizeof r, "MR%c %02d%011ld%d0000000000000000000;", n > 2 ? c[2] : '0', ch, mem_f[ch], mem_md[ch]);
      else snprintf (r, sizeof r, "MR%c %02d%011d0000000000000000000;", n > 2 ? c[2] : '0', ch, 0); }
  else if (IS ("TX")) rig_tx = 1;
  else if (IS ("RX")) rig_tx = 0;
  else if (IS ("BY")) snprintf (r, sizeof r, "BY0;");
  else if (IS ("IF")) ;
  else snprintf (r, sizeof r, "?;");
  if (IS ("IF") && n == 2 && rig_ts2000)          /* TS-2000 IF (manual B62-1223 p. E-125): P1 11, P2 4 (step), P3 6 (+/-99999), P4..P5,
                                                    P6P7 = 3-digit channel, P8.., P14 2, P15 = 38 characters, as the TS-480's (E19) */
    snprintf (r, sizeof r, "IF%011ld0000%c%05d%d%d%03d%d%d%d%d%d0000;", *rig_vfo (), rig_rit < 0 ? '-' : '+', abs (rig_rit), rig_rt, rig_xt,
              rig_mc, rig_tx, *rig_mode (), rig_fr, rig_scan, rig_ft != rig_fr && rig_fr < 2);
  else if (IS ("IF") && n == 2)                       /* TS-480 IF: P1 11, P2 5 spaces, P3 5 (+/-9990), P4 RIT, P5 XIT, P6 0, P7 mem ch 2, P8 TX, P9 mode, P10 FR, P11 scan, P12 split, P13 tone, P14 2, P15 */
    snprintf (r, sizeof r, "IF%011ld     %c%04d%d%d0%02d%d%d%d%d%d000 ;", *rig_vfo (), rig_rit < 0 ? '-' : '+', abs (rig_rit), rig_rt, rig_xt,
              rig_mc, rig_tx, *rig_mode (), rig_fr, rig_scan, rig_ft != rig_fr && rig_fr < 2);
  fprintf (stderr, "sky: %s -> %s\n", c, *r ? r : "(no answer)");
  if (*r) sky_reply (r);
  #undef IS
}
static void sky_heard (const char *info, int n)
{
  if (!sky_on) return;
  char b[512], *t; if (n > 511) n = 511; memcpy (b, info, n); b[n] = 0;
  for (t = strtok (b, ";\r"); t; t = strtok (0, ";\r")) if (*t) rig_cmd (t);
  if (sky_qn) sky_due = (ptt_off_at ? ptt_off_at : tnc_now + 500 * INSN_PER_MS) + 600 * INSN_PER_MS;            /* after our TX ends + relay/rig time */
}
static void sky_send (const char *payload)
{
  unsigned char f[200]; int k = 0;
  k += put_call (f + k, "SC2", 0, 1); k += put_call (f + k, sky_trp, 1, 0); f[13] &= 0x7f;
  f[k++] = 0x03; f[k++] = 0xf0; int n = strlen (payload); memcpy (f + k, payload, n);
  tnc_rx_frame (f, k + n);
}

void tnc_poll (unsigned long long now)
{
  tnc_now = now; u5_pump (); grab_poll ();
  if (ptt_off_at && now >= ptt_off_at) { extern unsigned char port_in[]; port_in[11] |= 0x02; ptt_off_at = 0; }
  if (sky_due && now >= sky_due && sky_qn)                         /* one reply frame per rig answer, 300 ms apart */
    { sky_send (sky_q); int l = strlen (sky_q) + 1; memmove (sky_q, sky_q + l, sky_qn - l); sky_qn -= l;
      sky_due = sky_qn ? now + 300 * INSN_PER_MS : 0; }
  if (tnc_reset_seen) { tnc_reset_seen = 0; tnc_due = now + 1500 * INSN_PER_MS; tnc_open = 0; oqh = oqt = 0; conv = 0; ll = 0; }
  if (tnc_due && now >= tnc_due && tnc_on)
    { /* N55: D72_TNCVER (4 chars, 5th token of the Release line = 0xD6960 reads token 4) / D72_TNCSUM (4 hex) change the banner; the firmware shows them as row 2 of
         power-on [ENT] (`TNC :<ver>`) and [1] OKOK (`TNC :<sum>`) */
      const char *v = getenv ("D72_TNCVER"), *k = getenv ("D72_TNCSUM"); char b[96];
      snprintf (b, sizeof b, "Release EMU TNC STANDIN %.4s\rChecksum $%.4s\r", v && *v ? v : "1.00", k && *k ? k : "0000");
      for (const char *c = b; *c; c++) uart_feed (5, *c);
      tnc_due = 0; tnc_open = 1; fprintf (stderr, "tnc: stand-in banner sent\n"); }
  if (k_lfd >= 0 && k_cfd < 0)
    { k_cfd = accept (k_lfd, 0, 0); if (k_cfd >= 0) { fcntl (k_cfd, F_SETFL, O_NONBLOCK); fprintf (stderr, "tnc: KISS client connected\n"); } }
  if (k_cfd >= 0)
    {
      unsigned char b[256]; int n = recv (k_cfd, b, sizeof b, 0);
      if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) { close (k_cfd); k_cfd = -1; fprintf (stderr, "tnc: KISS client gone\n"); }
      else for (int i = 0; i < n; i++) kiss_in (b[i]);
    }
}
void tnc_report (void) { if (frames_tx || frames_rx) fprintf (stderr, "tnc: %lu frames sent, %lu received\n", frames_tx, frames_rx); }
