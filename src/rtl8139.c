/* RTL8139 driver (polled, bus-master DMA). QEMU: -device rtl8139 */
#include "os.h"
#include "io.h"
#include "net.h"

static uint16_t io;
static uint8_t rxring[8192 + 16 + 2048] __attribute__((aligned(16)));
static uint8_t txb[4][1600] __attribute__((aligned(16)));
static int rxoff, txcur;

static uint32_t cfg(int bus, int slot, int off) {
    outl(0xCF8, 0x80000000u | bus << 16 | slot << 11 | off);
    return inl(0xCFC);
}
int rtl_init(uint8_t mac[6]) {
    for (int bus = 0; bus < 256 && !io; bus++)
        for (int slot = 0; slot < 32; slot++)
            if (cfg(bus, slot, 0) == 0x813910EC) {
                io = cfg(bus, slot, 0x10) & ~3u;
                uint32_t cmd = cfg(bus, slot, 4);
                outl(0xCF8, 0x80000000u | bus << 16 | slot << 11 | 4);
                outl(0xCFC, (cmd & 0xFFFF) | 5);        /* I/O space + bus master */
                break;
            }
    if (!io) return 0;
    outb(io + 0x52, 0);
    outb(io + 0x37, 0x10);
    for (int i = 0; i < 1000000 && (inb(io + 0x37) & 0x10); i++);
    for (int i = 0; i < 6; i++) mac[i] = inb(io + i);
    outl(io + 0x30, (uint32_t)(uintptr_t)rxring);
    outw(io + 0x3C, 0);                                 /* no interrupts: we poll */
    outl(io + 0x44, 0x8A);                              /* our MAC + broadcast, WRAP */
    outl(io + 0x40, 0x03000000);
    outb(io + 0x37, 0x0C);
    return 1;
}
void rtl_send(const void *f, int len) {
    if (!io || len > 1514) return;
    for (int i = 0; i < 100000 && !(inl(io + 0x10 + txcur * 4) & 0x2000); i++);
    memcpy(txb[txcur], f, len);
    if (len < 60) { memset(txb[txcur] + len, 0, 60 - len); len = 60; }
    outl(io + 0x20 + txcur * 4, (uint32_t)(uintptr_t)txb[txcur]);
    outl(io + 0x10 + txcur * 4, len);
    txcur = (txcur + 1) % 4;
}
int rtl_recv(void *out, int cap) {
    if (!io || (inb(io + 0x37) & 1)) return 0;          /* BUFE: ring empty */
    volatile uint16_t *h = (volatile uint16_t *)(rxring + rxoff);
    int status = h[0], len = h[1];
    if (!(status & 1) || len < 8 || len > 1600) {       /* corrupt: restart receiver */
        outb(io + 0x37, 0x04); rxoff = 0;
        outl(io + 0x30, (uint32_t)(uintptr_t)rxring);
        outb(io + 0x37, 0x0C); outl(io + 0x44, 0x8A);
        return 0;
    }
    int n = len - 4 < cap ? len - 4 : cap;
    memcpy(out, rxring + rxoff + 4, n);
    rxoff = ((rxoff + len + 4 + 3) & ~3) % 8192;
    outw(io + 0x38, rxoff - 16);
    return n;
}
