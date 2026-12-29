#ifndef PCI_H
#define PCI_H
#include <stdint.h>
typedef struct { uint8_t bus, slot, fn, cls, sub, prog; uint16_t vendor, device; } PciDev;
extern PciDev pci_dev[128];
extern int pci_count;
void pci_scan(void);
uint32_t pci_read(const PciDev *d, int off);
void pci_write(const PciDev *d, int off, uint32_t v);
PciDev *pci_find_class(int cls, int sub);
PciDev *pci_find_id(uint16_t vendor, uint16_t device);
volatile uint8_t *pci_mmio(PciDev *d, int bar);   /* enables memory + bus master; 0 if unusable */
void udelay(int us);
/* one line per driver, shown in the Devices app */
extern char net_status[64], disk_status[64], audio_status[64], usb_status[64], wifi_status[64];
#endif
