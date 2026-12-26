/* afsk.h -- 1200 baud Bell 202 AFSK modem + HDLC for the TNC-chip model. Our own code. */
#ifndef AFSK_H
#define AFSK_H
#define AFSK_FS 48000
void afsk_rx_init (void (*frame) (const unsigned char *f, int n));   /* f = AX.25 frame without FCS */
void afsk_baud (int b);                                              /* 1200 (AFSK) or 9600 (G3RUH FSK), both directions */
void afsk_rx_sample (double x);                                       /* one 48 kHz sample, full scale +-1 */
int  afsk_dcd (void);
int  afsk_tx_start (const unsigned char *f, int n, int txdelay_ms);   /* 0 = busy */
int  afsk_tx_sample (double *x);                                      /* 0 = nothing on the air */
#endif
