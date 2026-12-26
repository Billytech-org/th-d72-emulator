/* rfmcu.c -- minimal stand-in for the RF/power-side MCU on UART0 (E16). Our own code.
   E13 found the main CPU sends `01`/`02` + LE32 Hz + cfg (band A/B RX frequency) and, at PTT,
   `03`/`04` + LE32 Hz + cfg (band A/B TX frequency, seen: `04 00 44 95 08 14`). The band
   sequencer (0x5D7A[band], table 0x6DC96) then sits in state 13 for 12 ms waiting for the partner's
   `03`/`04` + 1 status byte (handler 0xC6B0C; table 0x740AB holds the TOTAL packet length,
   type byte included, and a stray byte of an unknown type shifts the parser by one): code 6 moves it to 14 (TX proceeds), any other code
   aborts with beep 38; no answer = abort when the 12 ms timer runs out. This model answers each
   TX-frequency packet with `<type> 06` after 0.5 ms (3 bytes at ~55 kbaud).
   It also answers the `0E` ID request with `0E` + 8 bytes; the handler 0xD4F10 keeps them at
   0x619C, and the 8th (0x61A3, read by 0xD5018) is a market letter: without an answer it stays 'J'
   (init 0xD4D71) and the TX band check 0xD8E84 uses the J limits (144-146 / 430-440 MHz, upper
   bound exclusive), so a K unit could not transmit on 440.000. We answer "EMU-RF0" + the letter of
   the emulated straps (`JJEMEMEEKMKKMMXM`[code & 15]). The other bytes are placeholders.
   D72_RFMCU=0 turns it off.
   N27: D72_SIG=BAND:HZ:ADIDX:VAL[,...] = a signal on one frequency: while the band's last RX-frequency
   packet (01 = A, 02 = B) holds HZ, AD input ADIDX reads VAL (e.g. 0:162550000:5:0 = band A squelch open
   on WX 1 only); on any other frequency it reads the value it had before. Our model, not Kenwood's. */
#include <stdio.h>
#include <stdlib.h>
void uart_feed (int u, unsigned char c);
#define INSN_PER_MS 7373ULL
static int on = 1, need, typ; static unsigned long long due; static int due_typ; static unsigned long ntx; static unsigned long long id_due, b_due;
static void sig_init_n27 (void);
void rfmcu_init (void) { if (getenv ("D72_RFMCU") && atoi (getenv ("D72_RFMCU")) == 0) on = 0; sig_init_n27 (); }
static struct { int band, idx; unsigned hz, val, saved; int on; } sig[4]; static int nsig; static unsigned char pk[8]; static int pkn;
static void sig_init_n27 (void)
{
  char *e = getenv ("D72_SIG"); if (!e) return;
  while (*e && nsig < 4) { sig[nsig].band = strtol (e, &e, 0); if (*e == ':') e++; sig[nsig].hz = strtoul (e, &e, 0); if (*e == ':') e++;
    sig[nsig].idx = strtol (e, &e, 0); if (*e == ':') e++; sig[nsig].val = strtoul (e, &e, 0); nsig++; if (*e == ',') e++; else break; }
}
static void sig_tune (int band, unsigned hz)
{
  extern unsigned ad_val[32];
  for (int i = 0; i < nsig; i++) if (sig[i].band == band)
    { int hit = hz == sig[i].hz;
      if (hit && !sig[i].on) { sig[i].saved = ad_val[sig[i].idx]; ad_val[sig[i].idx] = sig[i].val; sig[i].on = 1; }
      else if (!hit && sig[i].on) { ad_val[sig[i].idx] = sig[i].saved; sig[i].on = 0; }
      if (getenv ("D72_SIGLOG")) { extern unsigned long long hw_cycles; fprintf (stderr, "sig: band %d tuned %u -> AN%d %s t=%llums\n", band, hz, sig[i].idx, hit ? "signal" : "none", hw_cycles / 3 / 7373); } }
}
static int plen (int t)
{
  switch (t) { case 1: case 2: case 3: case 4: return 5; case 5: return 2; case 6: case 0x0f: case 0x10: return 1;
               case 0x0b: case 0x0e: return 0; default: return -1; }
}
void rfmcu_from_cpu (unsigned char c, unsigned long long now)
{
  if (!on) return;
  if (need > 0) { if (pkn < 8) pk[pkn++] = c;
                  if (need == 1 && (typ == 1 || typ == 2) && pkn >= 4) sig_tune (typ - 1, pk[0] | pk[1] << 8 | pk[2] << 16 | (unsigned) pk[3] << 24);
                  if (need == 1 && getenv ("D72_RFPKT"))      /* N126: log every complete CPU -> RF-MCU packet */
                    { fprintf (stderr, "rfmcu pkt: %02x", typ); for (int i = 0; i < pkn; i++) fprintf (stderr, " %02x", pk[i]);
                      fprintf (stderr, " t=%llums\n", now / INSN_PER_MS); }
                  if (--need == 0 && (typ == 3 || typ == 4)) { due = now + INSN_PER_MS / 2; due_typ = typ; } return; }
  int l = plen (c); if (l < 0) return;               /* 00 / FF wake bytes and unknown types: skip */
  typ = c; need = l; pkn = 0;
  if (c == 0x0e) id_due = now + 2 * INSN_PER_MS;
  /* N111: `0B` = the main CPU asks for one measurement at TX start (0xC8CD6); the reply `0B vv` goes through handler
     0xD4F06 -> 0xC8CF2 to 0x5DA5, and after 5 s of TX vv > 0x825F (0x8C) folds the power back (0xC8D0C). Answered
     only when D72_RF0B=vv is set (default: no reply, as before). Meaning of vv not known (INFERRED: PA temperature). */
  if (c == 0x0b && getenv ("D72_RF0B")) b_due = now + INSN_PER_MS;
}
void rfmcu_poll (unsigned long long now)
{
  if (on && id_due && now >= id_due)
    { extern int dest_straps; const char *id = "EMU-RF0";
      /* N9: the letter matters only as 'J' (TX limits 0xD8EBD: J column) and 'M' (SKY top menu 0xAD4CB); all other
         letters take the TX limits from the strap nibble. Decision: a strap set with bit 4 ("Sky Command fitted")
         and a non-J nibble answers 'M', so the fitted feature is reachable (INFERRED). D72_RFLETTER overrides. */
      int n = dest_straps & 15; char L = n < 2 ? 'J' : (0xB228 >> n & 1) ? 'M' : 'K';   /* market letter per strap nibble (only J and M matter, N9) */
      if (L != 'J' && (dest_straps & 0x10)) L = 'M';
      if (getenv ("D72_RFLETTER")) L = getenv ("D72_RFLETTER")[0];
      uart_feed (0, 0x0e); for (int i = 0; i < 7; i++) uart_feed (0, id[i]);
      uart_feed (0, L); id_due = 0;
      fprintf (stderr, "rfmcu: ID reply, market letter %c\n", L); }
  if (on && b_due && now >= b_due)
    { int v = strtol (getenv ("D72_RF0B"), 0, 0) & 0xff; uart_feed (0, 0x0b); uart_feed (0, v); b_due = 0;
      fprintf (stderr, "rfmcu: 0B reply %02x\n", v); }
  if (due && now >= due)
    { uart_feed (0, due_typ); uart_feed (0, 6); due = 0; ntx++;
      /* N45: the reply type picks the sequencer 0x5D7A[type-3] (0xD4EE0/0xD4EEE -> 0xC6B0C); the main CPU always sends
         type 04 (templates 0x706A0) and TX always runs on sequencer 1, for band A and band B alike. */
      fprintf (stderr, "rfmcu: TX ack %02x 06 (sequencer %d)\n", due_typ, due_typ - 3); }
}
