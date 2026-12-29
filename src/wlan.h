#ifndef WLAN_H
#define WLAN_H
#include <stdint.h>
/* radio, provided by ath.c */
int  ath_attach(uint8_t mac[6]);
int  ath_set_channel(int chan);
void ath_set_bss(const uint8_t *bssid, int aid);
int  ath_tx(const uint8_t *frame, int len, int mgmt);
int  ath_rx(uint8_t *buf, int cap);              /* 802.11 frame without FCS, 0 = none */
extern int ath_rssi;

typedef struct { uint8_t bssid[6]; char ssid[33]; int chan, rssi, sec; } WifiNet;   /* sec: 0 open, 1 WPA2, 2 unsupported */
enum { W_OFF, W_IDLE, W_SCAN, W_AUTH, W_ASSOC, W_KEYS, W_UP };
extern WifiNet wifi_nets[24];
extern int wifi_count, wifi_state;
extern uint8_t wifi_mac[6];
extern const char *wifi_msg;
int  wifi_start(void);                           /* brings the card up on first use */
void wifi_scan(void);
void wifi_connect(int index, const char *password);
void wifi_disconnect(void);
void wifi_join(const char *ssid, const char *password);  /* scans, then connects by name */
void wifi_poll(void);
void wifi_send(const uint8_t *ether, int len);
int  wifi_recv(uint8_t *ether, int cap);
void wifi_connected(void);                       /* supplied by the network glue */
#endif
