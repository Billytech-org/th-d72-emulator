/* audio.c -- audio in and out for the TH-D72 emulator. Our own code. docs/AUDIO.md.
   Time base: hw_cycles / 11.0592 MHz (f1, E16) = the radio's own time, so tones, packets and beeps have their true pitch;
   one nominal emulator ms is 2 ms of radio time.
   In   audio:BAND:FILE   discriminator audio ("what the FM detector puts out") of band A/B. While it plays the band has a
                          carrier: RSSI up, noise down on the A/D inputs, so the firmware opens its own squelch.
        mic:FILE          microphone audio (TX audio, and the VOX level on AN6).
   Out  D72_SPKWAV        what the loudspeaker plays, 16 kHz: gated by the FIRMWARE's own pins - P2.7 / P2.5 = band A / B audio
                          path, P2.1 low = speaker mute released, DAC ch 2 / 3 = band A / B level - plus the key beeper (TA1).
        D72_TXWAV         what goes on the air, 48 kHz, only while transmitting: packets from the TNC chip model, mic voice,
                          CTCSS/DCS/DTMF from D/A1 and the tone burst from D/A0. Feed it to another run's audio: step.
   The audio also reaches the firmware's software CTCSS/DCS decoder (AN0/AN1, low-passed) and the AFSK modem in afsk.c, which
   listens to the data band. Filter shapes and gains are ours (INFERRED); the pins and DAC channels were measured. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "d72hw.h"
#include "afsk.h"
#include "wav.h"
#define F1 11059200.0
extern unsigned ad_val[32]; extern unsigned char port_in[16];
extern int live_on; int live_rx (double *x, int *carrier); void live_spk (double x);                /* emu/live.c */
void audio_vol (double v) { extern double audio_volume; audio_volume = v; }
int audio_on; double audio_an[2];                      /* counts added to AN0/AN1 */
static struct wavsrc src[3]; static double gain[3] = { 1, 1, 1 }; static int carrier[2]; static unsigned save_ad[2][2];
static FILE *spk, *txw; static double next = 0; static unsigned long long nsamp; double audio_volume = 1;
#define vol audio_volume
static int databand, chip_tx, gap; static double lpa[2][2], de[2], hp[2], hpx[2], sp1, sp2, beep_ph, env; static int dec3;
static unsigned char dac[16]; static int dacw = -1, dacn;
static struct { unsigned char f[400]; int n; } q[16]; static int qh, qt; static int txd_ms = 300; static double hold;
static unsigned rng = 12345;
static double noise (void) { rng = rng * 1664525u + 1013904223u; return (int) rng / 2147483648.0; }
void tnc_rx_frame (const unsigned char *f, int n);
double audio_time (void) { return hw_cycles / F1; }
static void got (const unsigned char *f, int n) { extern int tnc_open; int up = tnc_open && d72_mem_sfr (0x288) == 5; fprintf (stderr, "tnc: AFSK frame %d bytes @%.2f s radio time%s\n", n, audio_time (), up ? "" : " (TNC off, dropped)"); if (up) tnc_rx_frame (f, n); }
void audio_init (void)
{
  if (getenv ("D72_SPKWAV")) { spk = wav_create (getenv ("D72_SPKWAV"), 16000); audio_on = 1; }
  if (getenv ("D72_TXWAV")) { txw = wav_create (getenv ("D72_TXWAV"), 48000); audio_on = 1; }
  if (getenv ("D72_AUDIO")) audio_on = 1;
  if (getenv ("D72_VOL")) vol = atof (getenv ("D72_VOL"));
  afsk_rx_init (got);
}
static void set_carrier (int b, int on)                /* A: AN4 RSSI, AN5 noise; B: AN3 RSSI, AN2 noise */
{
  int r = b ? 3 : 4, n = b ? 2 : 5; if (on == carrier[b]) return; carrier[b] = on;
  if (on) { save_ad[b][0] = ad_val[r]; save_ad[b][1] = ad_val[n]; ad_val[r] = 0x300; ad_val[n] = 0; }
  else { ad_val[r] = save_ad[b][0]; ad_val[n] = save_ad[b][1]; }
}
/* spec = FILE[@START[+LEN]] in radio seconds */
int audio_play (int ch, const char *spec, double g)
{
  char p[512]; strncpy (p, spec, 511); p[511] = 0; double st = 0, ln = 0; char *a = strrchr (p, '@');
  if (a) { *a = 0; st = strtod (a + 1, &a); if (*a == '+') ln = atof (a + 1); }
  if (src[ch].f) { fclose (src[ch].f); src[ch].f = 0; }
  if (!strcmp (p, "off")) { if (ch < 2) set_carrier (ch, 0); return 1; }
  if (!wav_open (&src[ch], p, st, ln)) { fprintf (stderr, "script: cannot read audio %s (16-bit PCM WAV needed)\n", p); return 0; }
  gain[ch] = g > 0 ? g : 1; audio_on = 1; if (ch < 2) set_carrier (ch, 1);
  fprintf (stderr, "script: audio %s <- %s @%.2f s radio time\n", ch == 2 ? "mic" : ch ? "B" : "A", spec, audio_time ()); return 1;
}
void audio_dac (unsigned char p14, unsigned char p9)   /* 12-bit words: P14.0 /LD, P14.1 data, P9.0 clock (E12) */
{
  static int ck = 1, ld = 1; int c = p9 & 1, l = p14 & 1;
  if (ld && !l) { dacw = 0; dacn = 0; }
  if (!ld && !l && !ck && c) { dacw = dacw << 1 | (p14 >> 1 & 1); dacn++; }
  if (!ld && l && dacn == 12) dac[dacw >> 8 & 15] = dacw;
  ck = c; ld = l;
}
void audio_databand (int b) { databand = b; }
/* a frame from the TNC chip: queued, sent when the channel is clear. Returns 0 when audio is off (caller models PTT time). */
int audio_send (const unsigned char *f, int n, int txd)
{
  if (!audio_on) return 0;
  if (n > 398 || ((qh + 1) & 15) == qt) { fprintf (stderr, "tnc: AFSK queue full, frame dropped\n"); return 1; }
  memcpy (q[qh].f, f, n); q[qh].n = n; qh = (qh + 1) & 15; txd_ms = txd; return 1;
}
static void sample (void)
{
  double rx[2], x, tx = 0, mic = 0; unsigned char p2 = d72_mem_sfr (0x3e4), pd2 = d72_mem_sfr (0x3e6);
  for (int b = 0; b < 2; b++)
    { int lv; if (b == 0 && live_on && !src[0].f && live_rx (&x, &lv)) { rx[0] = x; if (lv != carrier[0]) set_carrier (0, lv); }
      else if (src[b].f && wav_next (&src[b], 48000, &x)) rx[b] = x * gain[b];
      else { if (carrier[b] && !src[b].f) { set_carrier (b, 0); fprintf (stderr, "script: audio %s ended @%.2f s radio time\n", b ? "B" : "A", audio_time ()); }
             rx[b] = 0.35 * noise (); }                 /* no carrier: discriminator noise */
      lpa[b][0] += ((carrier[b] ? rx[b] : 0) - lpa[b][0]) * 0.035; lpa[b][1] += (lpa[b][0] - lpa[b][1]) * 0.035;   /* two poles near 270 Hz */
      audio_an[b] = lpa[b][1] * 800; }
  if (src[2].f) { if (wav_next (&src[2], 48000, &x)) mic = x * gain[2]; }
  int webmic = 0;
#ifdef D72_WEB
  { extern int web_mic (double *); if (!src[2].f && web_mic (&x)) { mic = x; webmic = 1; } }   /* microphone / line from the page */
#endif
  { static int had; env = fabs (mic) > env ? fabs (mic) : env * 0.9998; if (src[2].f || webmic || had) { had = src[2].f != 0 || webmic; ad_val[6] = had ? (unsigned) (env * 1023) & 1023 : 0; } }
  /* TNC chip */
  if (!chip_tx && qh != qt)
    { if (afsk_dcd ()) hold = 0.05; else if (hold > 0) hold -= 1 / 48000.0;
      else if (afsk_tx_start (q[qt].f, q[qt].n, txd_ms))
        { chip_tx = 1; port_in[11] &= ~0x02; fprintf (stderr, "tnc: AFSK TX start, %d bytes @%.2f s radio time\n", q[qt].n, audio_time ()); qt = (qt + 1) & 15; } }
  int voice = !chip_tx && (d72_mem_sfr (0x3f0) & 0x40) && (d72_mem_sfr (0x3f2) & 0x40);     /* P8.6 = TX path (measured at PTT) */
  if (chip_tx)
    { if (!afsk_tx_sample (&tx)) { chip_tx = 0; hold = 0.2; port_in[11] |= 0x02; fprintf (stderr, "tnc: AFSK TX end @%.2f s radio time\n", audio_time ()); } }
  else afsk_rx_sample (rx[databand]);
  if (voice)
    { static int l0 = -1, l1 = -1; static double dc0, dc1; double a = d72_mem_sfr (0x3d8) / 128.0 - 1, b = d72_mem_sfr (0x3da) / 128.0 - 1;
      if (gap <= 0) { dc0 = a; dc1 = b; } dc0 += (a - dc0) * 0.0005; dc1 += (b - dc1) * 0.0005; (void) l0; (void) l1;
      tx = mic * 0.6 + (a - dc0) * 0.5 + (b - dc1) * 1.0; }
  if (chip_tx || voice) gap = 9600; else if (gap > 0) gap--;
  if (txw && gap > 0) wav_put (txw, tx);
  /* loudspeaker */
  double s = 0; static const int path[2] = { 0x80, 0x20 };
  for (int b = 0; b < 2; b++)
    { de[b] += (rx[b] - de[b]) * 0.0385;                /* 300 Hz de-emphasis, then a 200 Hz high-pass */
      hp[b] = 0.974 * (hp[b] + de[b] - hpx[b]); hpx[b] = de[b];
      if (p2 & pd2 & path[b]) s += hp[b] * 3 * dac[2 + b] / 120.0; }
  if ((d72_mem_sfr (0x320) & 2) && (d72_mem_sfr (0x337) & 7) == 4)      /* TA1 running, timer mode + pulse output */
    { extern unsigned hw_ta_reload (int); double hz = F1 / 2 / (hw_ta_reload (1) + 1);
      beep_ph += hz / 48000; beep_ph -= floor (beep_ph); if (hz < 8000) s += (beep_ph < 0.5 ? 0.2 : -0.2) / (vol > 0.01 ? vol : 1); }
  if (!(pd2 & 2) || (p2 & 2)) s = 0;                    /* P2.1 high = muted */
  sp1 += (s * vol - sp1) * 0.4; sp2 += (sp1 - sp2) * 0.4;
  if (++dec3 == 3) { dec3 = 0; double o = sp2 > 1 ? 1 : sp2 < -1 ? -1 : sp2; if (spk) wav_put (spk, o); if (live_on) live_spk (o); }
  nsamp++;
}
void audio_poll (void) { if (!audio_on) return; while (hw_cycles >= next) { if (next + F1 < hw_cycles) next = hw_cycles; next += F1 / 48000; sample (); } }
void audio_close (void) { if (spk) wav_close (spk); if (txw) wav_close (txw); }
