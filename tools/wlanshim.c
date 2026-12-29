#include <stdint.h>
volatile uint32_t ticks;
int ath_rssi = 40;
void (*h_tx)(const uint8_t *, int); int (*h_rx)(uint8_t *, int); int h_chan, h_up, h_aid;
int ath_attach(uint8_t *m) { static const uint8_t me[6] = { 2, 0x11, 0x22, 0x33, 0x44, 0x55 }; for (int i = 0; i < 6; i++) m[i] = me[i]; return 1; }
int ath_set_channel(int c) { h_chan = c; return 1; }
void ath_set_bss(const uint8_t *b, int aid) { (void)b; h_aid = aid; }
int ath_tx(const uint8_t *f, int n, int mgmt) { (void)mgmt; h_tx(f, n); return 1; }
int ath_rx(uint8_t *b, int cap) { return h_rx(b, cap); }
void wifi_connected(void) { h_up++; }
void rtc_read(void *t) { int *p = t; for (int i = 0; i < 6; i++) p[i] = i + 1; }
