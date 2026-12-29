#include "os.h"
#include "io.h"
#include "pci.h"

PciDev pci_dev[128];
int pci_count;
char net_status[64] = "not started", disk_status[64] = "not used yet", audio_status[64] = "PC speaker only";
char usb_status[64] = "USB: driver off";
char wifi_status[64] = "Wi-Fi: not started (open the Wi-Fi app)";

static uint32_t addr(const PciDev *d, int off) { return 0x80000000u | d->bus << 16 | d->slot << 11 | d->fn << 8 | (off & 0xFC); }
uint32_t pci_read(const PciDev *d, int off) { outl(0xCF8, addr(d, off)); return inl(0xCFC); }
void pci_write(const PciDev *d, int off, uint32_t v) { outl(0xCF8, addr(d, off)); outl(0xCFC, v); }
void udelay(int us) { while (us-- > 0) inb(0x80); }

void pci_scan(void) {
    if (pci_count) return;
    for (int bus = 0; bus < 256; bus++)
        for (int slot = 0; slot < 32; slot++)
            for (int fn = 0; fn < 8; fn++) {
                PciDev d = { bus, slot, fn, 0, 0, 0, 0, 0 };
                uint32_t id = pci_read(&d, 0);
                if ((id & 0xFFFF) == 0xFFFF || !(id & 0xFFFF)) { if (!fn) break; continue; }
                uint32_t c = pci_read(&d, 8);
                d.vendor = id; d.device = id >> 16; d.cls = c >> 24; d.sub = c >> 16; d.prog = c >> 8;
                if (pci_count < 128) pci_dev[pci_count++] = d;
                if (!fn && !(pci_read(&d, 0x0C) & 0x00800000)) break;   /* single function */
            }
}
PciDev *pci_find_class(int cls, int sub) {
    for (int i = 0; i < pci_count; i++) if (pci_dev[i].cls == cls && pci_dev[i].sub == sub) return &pci_dev[i];
    return 0;
}
PciDev *pci_find_id(uint16_t v, uint16_t dv) {
    for (int i = 0; i < pci_count; i++) if (pci_dev[i].vendor == v && pci_dev[i].device == dv) return &pci_dev[i];
    return 0;
}
volatile uint8_t *pci_mmio(PciDev *d, int bar) {
    uint32_t v = pci_read(d, 0x10 + bar * 4);
    if ((v & 1) || !(v & ~15u)) return 0;
    if ((v & 6) == 4 && pci_read(d, 0x14 + bar * 4)) return 0;   /* mapped above 4 GB */
    pci_write(d, 4, (pci_read(d, 4) & 0xFFFF) | 6);
    return (volatile uint8_t *)(uintptr_t)(v & ~15u);
}
