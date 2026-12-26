/* afsk.c -- 1200 baud AFSK (mark 1200 Hz, space 2200 Hz) modem and HDLC framer. Our own code, written from the Bell 202
   tone plan and the AX.25 2.2 spec (flags, bit stuffing, NRZI, CRC-16/X.25); no third-party modem code read or used.
   Receive: 48 kHz -> band-pass -> 12 kHz, quadrature correlators one bit long for each tone, then NSL slicers that weigh
   mark against space differently (discriminator audio, de-emphasised audio and off-frequency transmitters all tilt the
   two tones), each with its own bit clock and HDLC receiver. The same frame from several slicers counts once.
   This is a good modem, NOT a model of how well Kenwood's TNC chip hears: decode counts are ours, not the radio's. */
#include <string.h>
#include <math.h>
#include "afsk.h"
static int baud = 1200;
#define FS12 12000
#define NSL 9
#define BPN 97
#define WIN 11
#define MAXF 400
static void (*on_frame) (const unsigned char *, int);
static double bp[BPN], hist[BPN]; static int hp, dec;
static double ci[2][WIN], cq[2][WIN], win[WIN]; static int wp;
static double pk[2];                                   /* slow level trackers, mark / space */
struct rx { double g, lp, prev, ph; int last, ones, bitn, in; unsigned char cur, f[MAXF]; int n; int good; double q; };
static struct rx rx[NSL];
static unsigned long now12; static struct { unsigned h; unsigned long t; } seen[16]; static int si;
static int dcd_cnt;

static unsigned crc (const unsigned char *f, int n)
{ unsigned c = 0xffff; for (int i = 0; i < n; i++) { c ^= f[i]; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0x8408 : c >> 1; } return c ^ 0xffff; }

void afsk_rx_init (void (*fr) (const unsigned char *, int))
{
  on_frame = fr; double s1 = 0;
  for (int i = 0; i < BPN; i++)                        /* Hamming-windowed sinc band-pass 850-2600 Hz */
    { double t = i - (BPN - 1) / 2.0, a = 2 * 2600.0 / AFSK_FS, b = 2 * 850.0 / AFSK_FS;
      double s = t == 0 ? a - b : (sin (M_PI * a * t) - sin (M_PI * b * t)) / (M_PI * t);
      bp[i] = s * (0.54 - 0.46 * cos (2 * M_PI * i / (BPN - 1))); }
  (void) s1;
  for (int k = 0; k < 2; k++) for (int i = 0; i < WIN; i++)
    { double w = 2 * M_PI * (k ? 2200.0 : 1200.0) * i / FS12, h = 0.6 - 0.4 * cos (2 * M_PI * (i + 0.5) / WIN); ci[k][i] = cos (w) * h; cq[k][i] = sin (w) * h; }
  memset (rx, 0, sizeof rx);
  for (int i = 0; i < NSL; i++) rx[i].g = pow (10, (-9.0 + 18.0 * i / (NSL - 1)) / 20);
}
static void frame_done (struct rx *r)
{
  int n = r->n;
  if (r->bitn != 7 || n < 17 || n > MAXF) return;      /* the closing flag's first 7 bits are in cur; octets must be whole */
  if (crc (r->f, n - 2) != (r->f[n - 2] | r->f[n - 1] << 8)) return;
  for (int i = 0; i < 14; i++) { if (r->f[i] & 1 && i != 13) return; int c = r->f[i] >> 1; if (i % 7 != 6 && !(c == ' ' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z'))) return; }
  unsigned h = 2166136261u; for (int i = 0; i < n; i++) h = (h ^ r->f[i]) * 16777619u;
  for (int i = 0; i < 16; i++) if (seen[i].h == h && seen[i].t && now12 - seen[i].t < FS12 / 20) { seen[i].t = now12; return; }
  seen[si].h = h; seen[si].t = now12; si = (si + 1) & 15;
  if (on_frame) on_frame (r->f, n - 2);
}
static void bit (struct rx *r, int lvl)
{
  int b = lvl == r->last; r->last = lvl;               /* NRZI: no change = 1 */
  if (b)
    { if (++r->ones >= 7) { r->in = 0; return; } }     /* abort / idle noise */
  else
    {
      if (r->ones == 6) { if (r->in) frame_done (r); r->in = 1; r->n = 0; r->bitn = 0; r->cur = 0; r->ones = 0; if (r->good < 40) r->good += 8; return; }
      if (r->ones == 5) { r->ones = 0; return; }       /* stuffed zero */
      r->ones = 0;
    }
  if (!r->in) return;
  r->cur = r->cur >> 1 | b << 7;
  if (++r->bitn == 8) { r->bitn = 0; if (r->n < MAXF) r->f[r->n++] = r->cur; else r->in = 0; }
}
/* 9600 baud: scrambled (1 + x^12 + x^17, G3RUH) NRZI FSK straight on the discriminator; 5 samples per bit at 48 kHz */
#define LP9 25
static double lp9[LP9], h9[LP9]; static int hp9; static struct rx r9; static unsigned ds, ss; static double dc9, p9;
void afsk_baud (int b)
{
  if (b != 1200 && b != 9600) return; baud = b; memset (&r9, 0, sizeof r9); double s = 0;
  for (int i = 0; i < LP9; i++) { double t = i - (LP9 - 1) / 2.0, a = 2 * 5600.0 / AFSK_FS; lp9[i] = (t == 0 ? a : sin (M_PI * a * t) / (M_PI * t)) * (0.54 - 0.46 * cos (2 * M_PI * i / (LP9 - 1))); s += lp9[i]; }
  for (int i = 0; i < LP9; i++) lp9[i] /= s;
}
static void step9 (double x)
{
  struct rx *r = &r9; static int d4; if (++d4 == 4) { d4 = 0; now12++; }
  h9[hp9] = x; hp9 = (hp9 + 1) % LP9; double y = 0; for (int i = 0, p = hp9; i < LP9; i++, p = p + 1 == LP9 ? 0 : p + 1) y += h9[p] * lp9[i];
  dc9 += (y - dc9) * 0.001; double d = y - dc9, st = 9600.0 / AFSK_FS;
  r->ph += st;
  if ((d > 0) != (r->prev > 0))
    { double frac = r->prev / (r->prev - d), e = r->ph - (1 - frac) * st; if (e > 0.5) e -= 1;
      r->q += ((fabs (e) < 0.15 ? 1 : 0) - r->q) * 0.03; r->ph -= e * (r->in && r->n > 2 ? 0.06 : 0.15); }
  if (r->ph >= 1) r->ph -= 1;
  double p0 = r->ph - st; if (p0 < 0.5 && r->ph >= 0.5)
    { double f = (0.5 - p0) / st, v = r->prev + (d - r->prev) * f; int s = v > 0, o = (s ^ ds >> 11 ^ ds >> 16) & 1; ds = ds << 1 | s; bit (r, o); }
  r->prev = d; if (r->q > 0.75) dcd_cnt = AFSK_FS / 50; else if (dcd_cnt) dcd_cnt--;
}
static void step12 (double x)
{
  now12++; win[wp] = x; wp = (wp + 1) % WIN;
  double m[2];
  for (int k = 0; k < 2; k++)
    { double i = 0, q = 0; for (int j = 0, p = wp; j < WIN; j++, p = p + 1 == WIN ? 0 : p + 1) { i += win[p] * ci[k][j]; q += win[p] * cq[k][j]; }
      m[k] = sqrt (i * i + q * q); }
  int any = 0;
  for (int s = 0; s < NSL; s++)
    {
      struct rx *r = &rx[s];
      double d = m[0] - m[1] * r->g; r->lp += (d - r->lp) * 0.75; d = r->lp;
      r->ph += 1200.0 / FS12;
      if ((d > 0) != (r->prev > 0))                    /* transition: should fall on phase 0 (sampling at 0.5) */
        { double frac = r->prev / (r->prev - d), e = r->ph - (1 - frac) * 1200.0 / FS12; if (e > 0.5) e -= 1;
          r->q += ((fabs (e) < 0.15 ? 1 : 0) - r->q) * 0.06;
          r->ph -= e * (r->in && r->n > 2 ? 0.22 : 0.40); }
      r->prev = d;
      if (r->ph >= 1) r->ph -= 1;
      double p0 = r->ph - 1200.0 / FS12; if (p0 < 0.5 && r->ph >= 0.5) bit (r, d > 0);
      if (r->q > 0.80) any = 1;
    }
  if (any) dcd_cnt = FS12 / 50; else if (dcd_cnt) dcd_cnt--;
}
void afsk_rx_sample (double x)
{
  if (baud == 9600) { step9 (x); return; }
  hist[hp] = x; hp = (hp + 1) % BPN;
  if (++dec < AFSK_FS / FS12) return; dec = 0;
  double y = 0; for (int i = 0, p = hp; i < BPN; i++, p = p + 1 == BPN ? 0 : p + 1) y += hist[p] * bp[i];
  step12 (y);
}
int afsk_dcd (void) { return dcd_cnt > 0; }

/* ---- transmit: flags for TXDELAY, stuffed frame + FCS, 3 flags; phase-continuous tones ---- */
static unsigned char tb[MAXF * 10 + 8000]; static int tn, tp, tones; static double tph, tbit; 
static void tx_bit (int b) { static int lv; if (!tn) lv = 1; if (!b) lv ^= 1; if (tn < (int) sizeof tb) tb[tn++] = lv; }
static void tx_flag (void) { for (int i = 0; i < 8; i++) tx_bit (0x7e >> i & 1); }
int afsk_tx_start (const unsigned char *f, int n, int txd)
{
  if (tp < tn || n > MAXF - 2) return 0;
  tn = tp = tones = 0; tbit = 0;
  int fl = txd * (baud / 100) / 80; if (fl < 4) fl = 4; if (fl > 600) fl = 600;
  for (int i = 0; i < fl; i++) tx_flag ();
  unsigned c = crc (f, n);
  for (int i = 0; i < n + 2; i++)
    { int o = i < n ? f[i] : i == n ? c & 255 : c >> 8;
      for (int k = 0; k < 8; k++) { int b = o >> k & 1; tx_bit (b); if (b) { if (++tones == 5) { tx_bit (0); tones = 0; } } else tones = 0; } }
  for (int i = 0; i < 3; i++) tx_flag ();
  if (baud == 9600) for (int i = 0; i < tn; i++) { int o = (tb[i] ^ ss >> 11 ^ ss >> 16) & 1; ss = ss << 1 | o; tb[i] = o; }
  return 1;
}
int afsk_tx_sample (double *x)
{
  if (tp >= tn) return 0;
  if (baud == 9600)                                    /* raised-cosine pulses (roll-off 0.5) */
    { double y = 0; for (int k = -3; k <= 3; k++) { int i = tp + k; if (i < 0 || i >= tn) continue; double t = tbit - k, c = 1 - t * t;
        double g = fabs (t) < 1e-9 ? 1 : fabs (c) < 1e-6 ? sin (M_PI * t) / (M_PI * t) * M_PI / 4 : sin (M_PI * t) / (M_PI * t) * cos (M_PI * t / 2) / c; y += (tb[i] ? g : -g); }
      *x = 0.5 * y; tbit += 0.2; if (tbit > 0.999) { tbit = 0; tp++; } return 1; }
  tph += 2 * M_PI * (tb[tp] ? 1200.0 : 2200.0) / AFSK_FS; if (tph > 2 * M_PI) tph -= 2 * M_PI;
  *x = 0.6 * sin (tph);
  tbit += 1200.0 / AFSK_FS; if (tbit >= 1) { tbit -= 1; tp++; }
  return 1;
}
