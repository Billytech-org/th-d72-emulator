#ifndef D72HW_H
#define D72HW_H
extern unsigned char d72_mem[0x100000];
unsigned char hw_read (unsigned a);
void hw_write (unsigned a, unsigned char v);
void hw_rom_write (unsigned a, unsigned char v);
void hw_init (void);
void hw_tick (int cycles);           /* advance peripherals */
int  hw_irq_pending (int *vector, int *icaddr);
void hw_report (FILE *f);
void hw_set_log (FILE *f);
void lcd_png (const char *path, int scale);
void key_press (int code, int down);
extern unsigned long long hw_cycles;
unsigned char d72_mem_sfr (unsigned a);
void lcd_dump_text (FILE *f);
extern FILE *lcd_log;
#endif
