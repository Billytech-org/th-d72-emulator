/* live.c -- run the radio in real time with live audio and keys (tools/live.py is the user side). Our own code.
   D72_LIVE=PORT, all on 127.0.0.1, one client each:
     PORT    control: script lines (key/hold/release/pin/enc/audio/...), `vol X`, `lcd` -> "LCD <hex 120x48>" , `stat`
     PORT+1  receiver audio in for band A: raw s16le mono 48 kHz (discriminator audio, e.g. an SDR's FM output)
     PORT+2  loudspeaker out: raw s16le mono 16 kHz
   Squelch: like the radio's own circuit, from the noise above ~8 kHz in the incoming audio: hiss = no carrier. Band-limited
   sound (a file, a line input) has none, so it opens while it plays; digital silence closes it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <math.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
int live_on; static int lf[3] = { -1, -1, -1 }, cf[3] = { -1, -1, -1 };
static short rq[1 << 17]; static unsigned rh, rt; static int primed; static unsigned long long nout; static unsigned long under, slips;
static short sb[160]; static int sn; static char cl[1024]; static int cn; static double hf, amp, x1, x2; static int open_, hang; static unsigned char half; static int hasodd;
unsigned char d72_mem_sfr (unsigned a); extern unsigned char port_in[]; extern int cpu_stopped;
void script_line (char *line, unsigned long long now); void lcd_hex (char *o); extern int audio_on; void audio_vol (double);
static double wall (void) { struct timespec t; clock_gettime (CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
void live_init (void)
{
  char *e = getenv ("D72_LIVE"); if (!e) return;
  for (int i = 0; i < 3; i++)
    { struct sockaddr_in sa = { 0 }; int one = 1; lf[i] = socket (AF_INET, SOCK_STREAM, 0); setsockopt (lf[i], SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
      sa.sin_family = AF_INET; sa.sin_port = htons (atoi (e) + i); sa.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
      if (bind (lf[i], (struct sockaddr *) &sa, sizeof sa) || listen (lf[i], 1)) { perror ("live port"); exit (1); }
      fcntl (lf[i], F_SETFL, O_NONBLOCK); }
  live_on = audio_on = 1; fprintf (stderr, "live: control %d, receiver audio in %d, speaker out %d\n", atoi (e), atoi (e) + 1, atoi (e) + 2);
}
void live_poll (unsigned long long now);
static void drop (int i) { close (cf[i]); cf[i] = -1; if (i == 1) hasodd = 0; }
int live_rx (double *x, int *carrier)
{
  unsigned n = rh - rt;
  if (!primed) { if (n < 4800) { *carrier = 0; open_ = 0; return 0; } primed = 1; hang = 0; }          /* 100 ms cushion */
  if (!n) { primed = 0; under++; *carrier = 0; open_ = 0; return 0; }
  double v = rq[rt++ & 0x1ffff] / 32768.0, h = v - 2 * x1 + x2; x2 = x1; x1 = v;       /* second difference: strong above 8 kHz */
  hf += (fabs (h) - hf) * 0.0005; amp += (fabs (v) - amp) * 0.0005;
  int good = amp > 0.002 && hf < (open_ ? 0.9 : 0.7) * amp; if (good) { hang = 2400; } else if (hang) hang--;
  open_ = good || hang; *carrier = open_; *x = v; return 1;
}
void live_spk (double x)
{
  sb[sn++] = (short) (x * 32767); nout++;
  if (sn < 160) return; sn = 0;                        /* every 10 ms of radio time */
  if (cf[2] >= 0) { int r = send (cf[2], sb, sizeof sb, MSG_NOSIGNAL | MSG_DONTWAIT); if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK) drop (2); }
  static double t0; static unsigned long long n0; double now = wall (), due;
  if (!t0) { t0 = now; n0 = nout; }
  due = t0 + (nout - n0) / 16000.0;
  if (due > now) usleep ((due - now) * 1e6); else if (now - due > 0.25) { t0 = now; n0 = nout; slips++; }   /* host too slow: give the time up */
}
static void ctl (char *l, unsigned long long now)
{
  char o[1700];
  if (!strncmp (l, "lcd", 3)) { strcpy (o, "LCD "); lcd_hex (o + 4); strcat (o, "\n"); }
  else if (!strncmp (l, "stat", 4)) snprintf (o, sizeof o, "STAT open=%d queue=%u under=%lu slips=%lu radio=%.1f lamp=%d a=%d b=%d tx=%d off=%d\n", open_, rh - rt, under, slips, nout / 16000.0,
      d72_mem_sfr (0x3f8) >> 7, d72_mem_sfr (0x3e4) >> 7, d72_mem_sfr (0x3e4) >> 5 & 1,      /* P12.7 lamp, P2.7 / P2.5 band A / B audio on */
      !(port_in[11] & 2) ? 2 + (d72_mem_sfr (0x3f0) >> 7) : (d72_mem_sfr (0x3f0) >> 6 & 1), cpu_stopped);     /* 1 voice, 2/3 packet on A/B */
  else if (!strncmp (l, "vol ", 4)) { audio_vol (atof (l + 4)); return; }
  else { if (!strncmp (l, "key ", 4) || !strncmp (l, "wait", 4)) return; script_line (l, now); return; }      /* live keys: hold / release */
  if (cf[0] >= 0 && send (cf[0], o, strlen (o), MSG_NOSIGNAL) < 0) drop (0);
}
/* the radio is switched off (STOP mode): no audio clock runs, so wait here and keep the control port alive */
void live_idle (unsigned long long now) { live_poll (now); usleep (2000); }
void live_poll (unsigned long long now)
{
  for (int i = 0; i < 3; i++) if (cf[i] < 0 && (cf[i] = accept (lf[i], 0, 0)) >= 0)
    { int one = 1; fcntl (cf[i], F_SETFL, O_NONBLOCK); setsockopt (cf[i], IPPROTO_TCP, TCP_NODELAY, &one, sizeof one); }
  char b[8192]; int n;
  if (cf[0] >= 0)
    { n = recv (cf[0], b, sizeof b, 0); if (n == 0 || n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) { drop (0); cn = 0; }
      for (int i = 0; i < n; i++) if (b[i] == '\n') { cl[cn] = 0; if (cn) ctl (cl, now); cn = 0; } else if (cn < 1020) cl[cn++] = b[i]; }
  if (cf[1] >= 0 && rh - rt < 48000)                   /* up to 1 s waiting; TCP holds the rest back */
    { n = recv (cf[1], b, sizeof b, 0); if (n == 0 || n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) drop (1);
      for (int i = 0; i < n; i++) if (hasodd) { rq[rh++ & 0x1ffff] = (short) (half | (unsigned char) b[i] << 8); hasodd = 0; } else { half = b[i]; hasodd = 1; } }
}
