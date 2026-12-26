/* bootprog.c -- stand-in for the boot block's serial-update receiver (our own code, N5).
   Kenwood's boot code (0xF0000-0xFFFFF) is not in the updater, so this is a HOST-SIDE model of the radio
   end of the protocol that the V1.07 updater speaks (decoded from its .NET code, docs/BOOT_UPDATER.md).
   Entry: D72_PROG=tcpport means "[PTT]+[1 MARK] held at power-on". The emulator then serves ONE update
   session on 127.0.0.1:tcpport BEFORE the CPU starts, writes the received bytes into flash at SA, and
   afterwards boots normally (so the freshly written image runs). D72_PROG_BLANK=1 erases 0x40000-0xEFFFF
   first (blank radio). Radio-side details the updater does not fix are marked INFERRED in the doc.

   Wire format (PC -> radio, after CT every byte XOR key; radio -> PC never XORed):
     CR                       -> ACK                 (sync, updater retries 3x)
     "ID" CR                  -> 16 bytes + CR       (model "TH-D72M" + FF pad to 8, then 8 seed bytes)
     "CT" hh CR               -> ACK                 key = ((256 - sum(seed) % 256) ^ hh) & 0xFF
     "FM" model CR, "SA" hex6 CR, "FS" hex6 CR, "BS" dec CR, "BR" dec CR -> ACK each
     "VC" CR                  -> "VC" version CR
     "FV" version CR, "EA" CR -> ACK   (EA = erase, up to 30 s)
     "TS" CR                  -> ACK, then FS bytes in BS-byte blocks, ACK after each block
     "CS" 8 hex CR            -> ACK if the byte sum of the data, masked to 16 bits (the updater's mode 0, N12), matches, else NAK */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include "d72hw.h"

#define ACK 0x06
#define NAK 0x15
static int fd = -1;
static unsigned char key;

static int rd (void)
{
  unsigned char c;
  if (recv (fd, &c, 1, MSG_WAITALL) != 1) return -1;
  return c ^ key;
}
static void wr (const void *p, int n) { send (fd, p, n, MSG_NOSIGNAL); }
static void wb (unsigned char c) { wr (&c, 1); }

static int line (char *b, int max)
{
  int n = 0, c;
  while ((c = rd ()) >= 0)
    {
      if (c == 13) { b[n] = 0; return n; }
      if (n < max - 1) b[n++] = c;
    }
  return -1;
}

static void area (unsigned a, char *out)   /* NUL/FF-terminated string of <=16 bytes from flash */
{
  int i;
  for (i = 0; i < 16; i++) { unsigned char c = d72_mem[a + i]; if (c == 0 || c == 0xff) break; out[i] = c; }
  out[i] = 0;
}

int bootprog_session (int port)
{
  struct sockaddr_in sa = { 0 }; int one = 1, lfd = socket (AF_INET, SOCK_STREAM, 0);
  setsockopt (lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sa.sin_family = AF_INET; sa.sin_port = htons (port); sa.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
  if (bind (lfd, (struct sockaddr *) &sa, sizeof sa) || listen (lfd, 1)) { perror ("bootprog"); return -1; }
  if (getenv ("D72_PROG_BLANK")) memset (d72_mem + 0x40000, 0xff, 0xB0000);
  fprintf (stderr, "bootprog: PROG (PTT+MARK at power-on), update receiver on 127.0.0.1:%d\n", port);
  fd = accept (lfd, 0, 0); close (lfd);
  if (fd < 0) return -1;
  unsigned char seed[8]; unsigned s = 0;
  for (int i = 0; i < 8; i++) { seed[i] = (rand () & 0xff); s += seed[i]; }
  if ((s & 0xff) == 0) { seed[0]++; s++; }            /* the updater's key byte would overflow */
  unsigned l = (256 - s % 256) & 0xff, sa_ = 0x40000, fs = 0, bs = 1024, sum = 0, got = 0;
  int ok = 0; char b[64];
  key = 0;
  for (;;)
    {
      int n = line (b, sizeof b);
      if (n < 0) break;
      if (n == 0) { wb (ACK); continue; }                                   /* sync CR */
      if (!strcmp (b, "ID"))
        {
          unsigned char r[17]; memset (r, 0xff, 8); memcpy (r, "TH-D72M", 7); memcpy (r + 8, seed, 8); r[16] = 13;
          wr (r, 17); continue;
        }
      if (!strncmp (b, "CT", 2)) { unsigned x = strtoul (b + 2, 0, 16); wb (ACK); key = (l ^ x) & 0xff;
                                   fprintf (stderr, "bootprog: CT %02x -> key %02x\n", x, key); continue; }
      if (!strncmp (b, "FM", 2)) { char m[17]; area (0xEFFF0, m);
                                   int same = d72_mem[0xEFFF0] == 0xff || !strcmp (m, b + 2);
                                   fprintf (stderr, "bootprog: FM '%s' (radio '%s') %s\n", b + 2, m, same ? "ok" : "NAK");
                                   wb (same ? ACK : NAK); continue; }
      if (!strncmp (b, "SA", 2)) { sa_ = strtoul (b + 2, 0, 16); wb (ACK); continue; }
      if (!strncmp (b, "FS", 2)) { fs = strtoul (b + 2, 0, 16); wb (ACK); continue; }
      if (!strncmp (b, "BS", 2)) { bs = strtoul (b + 2, 0, 10); wb (ACK); continue; }
      if (!strncmp (b, "BR", 2)) { wb (ACK); fprintf (stderr, "bootprog: BR %s (line speed is moot on TCP)\n", b + 2); continue; }
      if (!strcmp (b, "VC")) { char v[40], o[48]; area (0xEFF00, v);
                               int k = snprintf (o, sizeof o, "VC%s\r", v); wr (o, k); continue; }
      if (!strncmp (b, "FV", 2)) { wb (ACK); continue; }
      if (!strcmp (b, "EA") || !strncmp (b, "EB", 2))
        { if (sa_ >= 0x40000 && sa_ + fs <= 0xF0000) memset (d72_mem + sa_, 0xff, fs);
          fprintf (stderr, "bootprog: %s erase %05x+%x\n", b, sa_, fs); wb (ACK); continue; }
      if (!strcmp (b, "TS"))
        {
          wb (ACK);
          if (sa_ < 0x40000 || sa_ + fs > 0xF0000 || !bs) break;
          for (got = 0; got < fs; )
            {
              unsigned k = fs - got < bs ? fs - got : bs;
              for (unsigned i = 0; i < k; i++) { int c = rd (); if (c < 0) goto out; d72_mem[sa_ + got + i] = c; sum += c; }
              got += k; wb (ACK);
            }
          fprintf (stderr, "bootprog: %u bytes written at %05x, sum %08x\n", got, sa_, sum);
          continue;
        }
      if (!strncmp (b, "CS", 2)) { unsigned c = strtoul (b + 2, 0, 16); ok = got == fs && c == (sum & 0xffff);
                                   fprintf (stderr, "bootprog: CS %08x %s\n", c, ok ? "match" : "MISMATCH"); wb (ok ? ACK : NAK); break; }
      fprintf (stderr, "bootprog: unknown '%s' -> NAK\n", b); wb (NAK);
    }
out:
  close (fd); fd = -1;
  fprintf (stderr, "bootprog: session end, %s\n", ok ? "update OK" : "update FAILED");
  return ok ? 0 : -1;
}
