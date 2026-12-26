/* eeprom.c -- SPI memories on the P12 bit-banged bus (mode 0, MSB first). Our own code.
   P12: bit3=SCK, bit2=SI (MOSI), bit1=SO (MISO), bit0=/CS0, bit4=/CS1.
   dev 0 (/CS0): serial EEPROM, 16-bit address, 128-byte page (25xx512-class, 64 KB) -- fw 0x95888..
   dev 1 (/CS1): serial flash, 24-bit address, 256-byte page (25-series, size INFERRED 1 MB) -- fw 0x95ad4..
   Commands: 03 READ, 0B FAST READ, 02 WRITE/PP, 06 WREN, 04 WRDI, 05 RDSR, 01 WRSR, 9F RDID,
   20/D8/C7 erase (flash). WIP is always 0 (writes are instant). Contents persist (ee_load/save). */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "d72hw.h"
extern int m32c_opcode_pc;

struct spidev {
  const char *name; unsigned size, abytes, page; unsigned char *mem;
  int sel, nbit, inbyte, phase, cmd, wel, outbyte, outbit, na; unsigned addr;
  unsigned long rd, wr;
};
static struct spidev dev[2] = {
  { "eeprom", 0x10000, 2, 128 },
  { "sflash", 0x100000, 3, 256 },
};
static const int csbit[2] = { 0, 4 };
static int sck, unk;
extern unsigned char port_in[16];
unsigned long ee_reads, ee_writes;

static void load1 (struct spidev *d, const char *p)
{
  d->mem = malloc (d->size); memset (d->mem, 0xff, d->size);
  FILE *f = p ? fopen (p, "rb") : 0;
  if (f) { fread (d->mem, 1, d->size, f); fclose (f); }
}
static void save1 (struct spidev *d, const char *p)
{
  FILE *f = p ? fopen (p, "wb") : 0;
  if (f) { fwrite (d->mem, 1, d->size, f); fclose (f); }
}
static char *suffix (const char *p, const char *s)
{ if (!p) return 0; char *r = malloc (strlen (p) + 16); sprintf (r, "%s%s", p, s); return r; }
void ee_load (const char *p)
{
  load1 (&dev[0], p); load1 (&dev[1], suffix (p, ".sflash"));
  const char *sn = getenv ("D72_SERIAL");   /* N49: 8+3-char serial at sflash 0x1FF00 (CAT AE, power-on [1] OOOO) */
  if (sn) for (int i = 0; i < 11; i++) dev[1].mem[0x1FF00 + i] = sn[i] ? (unsigned char) sn[i] : 0xff;
}
void ee_save (const char *p) { for (int i = 0; i < 2; i++) fprintf (stderr, "spi %s: %lu rd %lu wr\n", dev[i].name, dev[i].rd, dev[i].wr); save1 (&dev[0], p); save1 (&dev[1], suffix (p, ".sflash")); }
unsigned char *ee_mem (int i) { return dev[i].mem; }

static void so (int b) { port_in[12] = (port_in[12] & ~2) | (b ? 2 : 0); }

int ee_dbg;
static void got_byte (struct spidev *d, int b)
{
  if (ee_dbg > 0 && d == &dev[0]) { fprintf (stderr, " [%d:%02x]", d->phase, b); ee_dbg--; }
  if (d->phase == 0)
    {
      d->cmd = b; d->na = 0; d->addr = 0;
      switch (b)
        {
        case 0x06: d->wel = 1; d->phase = 8; break;
        case 0x04: d->wel = 0; d->phase = 8; break;
        case 0x05: d->outbyte = d->wel ? 2 : 0; d->phase = 9; break;
        case 0x9f: d->outbyte = 0x1f; d->phase = 10; d->na = 0; break;   /* fake JEDEC id */
        case 0x03: case 0x0b: case 0x02: case 0x20: case 0xd8: d->phase = 1; break;
        case 0xc7: case 0x60: if (d->wel) memset (d->mem, 0xff, d->size); d->wel = 0; d->phase = 8; break;
        default: d->phase = 8; if (unk++ < 10) fprintf (stderr, "spi %s: unknown cmd %02x\n", d->name, b); break;
        }
      return;
    }
  if (d->phase == 1)
    {
      d->addr = (d->addr << 8) | b;
      if (++d->na < (int) d->abytes) return;
      d->addr %= d->size;
      if (d->cmd == 0x03) { d->phase = 3; d->outbyte = d->mem[d->addr]; d->rd++; }
      else if (d->cmd == 0x0b) d->phase = 2;            /* dummy byte */
      else if (d->cmd == 0x02) d->phase = 4;
      else                                               /* erase sector/block */
        {
          unsigned sz = d->cmd == 0x20 ? 4096 : 65536;
          if (d->wel) memset (d->mem + (d->addr & ~(sz - 1)), 0xff, sz);
          d->wel = 0; d->phase = 8;
        }
      return;
    }
  if (d->phase == 2) { d->phase = 3; d->outbyte = d->mem[d->addr]; d->rd++; return; }
  if (d->phase == 4)
    {
      if (d == &dev[0] && (d->addr == 0xffff || d->addr == 0)) { fprintf (stderr, "ee wr %04x=%02x wel=%d pc=%05x\n", d->addr, b, d->wel, m32c_opcode_pc); if (b == 0x27) ee_dbg = 0; }
      if (d->wel && d == &dev[0])
        {
          static int init; static FILE *wl;     /* D72_EEWLOG=file: every EEPROM byte write (N22) */
          if (!init) { init = 1; if (getenv ("D72_EEWLOG")) wl = fopen (getenv ("D72_EEWLOG"), "w"); }
          if (wl) { fprintf (wl, "%04x %02x->%02x pc=%05x\n", d->addr, d->mem[d->addr], b, m32c_opcode_pc); fflush (wl); }
        }
      if (d->wel) { d->mem[d->addr] = (d == &dev[0]) ? b : (d->mem[d->addr] & b); d->wr++; }
      d->addr = (d->addr & ~(d->page - 1)) | ((d->addr + 1) & (d->page - 1));
    }
}

void ee_port (unsigned char p12)
{
  int nsck = (p12 >> 3) & 1, si = (p12 >> 2) & 1;
  for (int i = 0; i < 2; i++)
    {
      struct spidev *d = &dev[i];
      int sel = !((p12 >> csbit[i]) & 1);
      if (sel && !d->sel) { d->sel = 1; d->nbit = 0; d->inbyte = 0; d->phase = 0; d->outbit = 0; }
      if (!sel && d->sel) { d->sel = 0; if (d->phase == 4) d->wel = 0; so (1); }
      if (!d->sel) continue;
      if (nsck && !sck)
        {
          d->inbyte = (d->inbyte << 1) | si;
          if (++d->nbit == 8) { got_byte (d, d->inbyte & 0xff); d->nbit = 0; d->inbyte = 0; }
        }
      else if (!nsck && sck && (d->phase == 3 || d->phase == 9 || d->phase == 10))
        {
          so ((d->outbyte >> (7 - d->outbit)) & 1);
          if (++d->outbit == 8)
            {
              d->outbit = 0;
              if (d->phase == 3) { d->addr = (d->addr + 1) % d->size; d->outbyte = d->mem[d->addr]; d->rd++; }
              else if (d->phase == 10) d->outbyte = (++d->na == 1) ? 0x47 : 0x00;
            }
        }
    }
  sck = nsck;
  ee_reads = dev[0].rd + dev[1].rd; ee_writes = dev[0].wr + dev[1].wr;
}
