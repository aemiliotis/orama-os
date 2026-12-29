/* picks whichever supported network card is present */
#include "os.h"
#include "net.h"
#include "pci.h"
#include "wlan.h"
#include "nicmore.h"
int bcm_init(uint8_t *mac), bcm_recv(void *, int), bcm_link(void); void bcm_send(const void *, int);
int rtl_init(uint8_t *mac), rtl_recv(void *, int); void rtl_send(const void *, int);
static int kind, wireless;
/* once Wi-Fi is up, the network stack uses it instead of the cable */
void wifi_connected(void) {
    wireless = 1;
    memcpy(net.mac, wifi_mac, 6);
    net.present = 1;
    net_dhcp();
}
int nic_init(uint8_t mac[6]) {
    pci_scan();
    scopy(net_status, "no supported card", 64);
    if (bcm_init(mac)) kind = 1;
    else if (rtl_init(mac)) { kind = 2; scopy(net_status, "RTL8139: ready", 64); }
    else if (nicmore_init(mac)) kind = 3;
    return kind != 0;
}
void nic_send(const void *f, int n) { if (wireless) wifi_send(f, n); else if (kind == 1) bcm_send(f, n); else if (kind == 2) rtl_send(f, n); else if (kind == 3) nicmore_send(f, n); }
int nic_recv(void *f, int cap) { return wireless ? wifi_recv(f, cap) : kind == 1 ? bcm_recv(f, cap) : kind == 2 ? rtl_recv(f, cap) : kind == 3 ? nicmore_recv(f, cap) : 0; }
int nic_link(void) { return wireless ? wifi_state == W_UP : kind == 1 ? bcm_link() : kind == 3 ? nicmore_link() : kind == 2; }
