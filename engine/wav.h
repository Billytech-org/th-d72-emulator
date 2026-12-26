/* wav.h -- minimal WAV in (PCM 16 bit, any rate/channels, first channel used, linear interpolation) and out (mono s16). Our own code. */
#ifndef WAV_H
#define WAV_H
#include <stdio.h>
#include <string.h>
struct wavsrc { FILE *f; int rate, ch; long left; double pos; double a, b; int primed; short buf[8192]; int bn, bi; };
static unsigned wv_u32 (const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned) p[3] << 24; }
static int wav_open (struct wavsrc *w, const char *path, double start, double len)
{
  unsigned char h[40]; memset (w, 0, sizeof *w); w->f = fopen (path, "rb"); if (!w->f) return 0;
  int bits = 0, fmt = 0;
  if (fread (h, 1, 12, w->f) != 12 || memcmp (h, "RIFF", 4) || memcmp (h + 8, "WAVE", 4)) goto bad;
  while (fread (h, 1, 8, w->f) == 8)
    { unsigned n = wv_u32 (h + 4);
      if (!memcmp (h, "fmt ", 4)) { if (n < 16 || fread (h, 1, 16, w->f) != 16) goto bad; fmt = h[0] | h[1] << 8; w->ch = h[2]; w->rate = wv_u32 (h + 4); bits = h[14]; fseek (w->f, (n - 16 + 1) & ~1, SEEK_CUR); }
      else if (!memcmp (h, "data", 4))
        { if ((fmt != 1 && fmt != 0xfffe) || bits != 16 || !w->ch || !w->rate) goto bad;
          w->left = n / 2 / w->ch; long s = (long) (start * w->rate); if (s > w->left) s = w->left;
          fseek (w->f, s * 2 * w->ch, SEEK_CUR); w->left -= s; if (len > 0 && w->left > len * w->rate) w->left = (long) (len * w->rate); return 1; }
      else fseek (w->f, (n + 1) & ~1, SEEK_CUR); }
bad: fclose (w->f); w->f = 0; return 0;
}
static int wav_raw (struct wavsrc *w, double *x)
{
  if (w->left <= 0) return 0;
  if (w->bi + w->ch > w->bn) { int want = (int) (sizeof w->buf / 2 / w->ch) * w->ch; w->bn = fread (w->buf, 2, want, w->f); w->bi = 0; if (w->bn < w->ch) { w->left = 0; return 0; } }
  *x = w->buf[w->bi] / 32768.0; w->bi += w->ch; w->left--; return 1;
}
static int wav_next (struct wavsrc *w, int rate, double *x)
{
  if (!w->f) return 0;
  if (!w->primed) { if (!wav_raw (w, &w->a) || !wav_raw (w, &w->b)) return 0; w->primed = 1; }
  *x = w->a + (w->b - w->a) * w->pos; w->pos += (double) w->rate / rate;
  while (w->pos >= 1) { w->pos -= 1; w->a = w->b; if (!wav_raw (w, &w->b)) { fclose (w->f); w->f = 0; return 0; } }
  return 1;
}
static void wv_hdr (FILE *o, int rate, unsigned bytes)
{ unsigned char h[44] = "RIFF\0\0\0\0WAVEfmt \20\0\0\0\1\0\1\0"; unsigned v[5] = { bytes + 36, (unsigned) rate, (unsigned) rate * 2, 0x00100002, bytes }; int at[5] = { 4, 24, 28, 32, 40 };
  memcpy (h + 36, "data", 4); for (int i = 0; i < 5; i++) for (int k = 0; k < 4; k++) h[at[i] + k] = v[i] >> 8 * k; fseek (o, 0, SEEK_SET); fwrite (h, 1, 44, o); }
static int wv_rate_of[64];
static FILE *wav_create (const char *p, int rate) { FILE *o = fopen (p, "wb+"); if (o) { wv_rate_of[fileno (o) & 63] = rate; wv_hdr (o, rate, 0); } return o; }
static void wav_put (FILE *o, double x) { int v = (int) (x * 32767); if (v > 32767) v = 32767; if (v < -32768) v = -32768; fputc (v & 255, o); fputc (v >> 8 & 255, o); }
static void wav_close (FILE *o) { fseek (o, 0, SEEK_END); long n = ftell (o) - 44; wv_hdr (o, wv_rate_of[fileno (o) & 63], n); fclose (o); }
#endif
