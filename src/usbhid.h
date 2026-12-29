#include <stdint.h>
/* boot-protocol report handling shared by the EHCI and xHCI drivers */
typedef struct { uint8_t prev[8]; uint32_t repeat_at; int held; } HidKeys;
void usb_hid_report(int kind, HidKeys *k, const uint8_t *r, int n);
void usb_hid_repeat(HidKeys *k);
