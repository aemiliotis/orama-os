/* SATA disks behind an AHCI controller: polled, one sector at a time */
#include "os.h"
#include "pci.h"
static volatile uint8_t *abar;
static int ports[8], nports, cur = -1;
static uint32_t clb[256] __attribute__((aligned(1024)));
static uint8_t fis[256] __attribute__((aligned(256))), table[256] __attribute__((aligned(128)));
static uint8_t bounce[512] __attribute__((aligned(16)));
#define R(o) (*(volatile uint32_t *)(abar + (o)))
#define P(p, o) R(0x100 + (p) * 0x80 + (o))
static int spin(int p, int reg, uint32_t bits) { for (int i = 0; i < 100000; i++) { if (!(P(p, reg) & bits)) return 1; udelay(10); } return 0; }

int ahci_init(void) {
    static int done;
    if (done) return nports;
    done = 1;
    pci_scan();
    PciDev *d = pci_find_class(1, 6);
    if (!d || !(abar = pci_mmio(d, 5))) return 0;
    R(0x04) |= 1u << 31;
    uint32_t pi = R(0x0C);
    for (int p = 0; p < 32 && nports < 8; p++)
        if ((pi >> p & 1) && (P(p, 0x28) & 15) == 3 && P(p, 0x24) == 0x101) ports[nports++] = p;
    return nports;
}
static int select_port(int p) {
    if (cur == p) return 1;
    P(p, 0x18) &= ~1u;                      if (!spin(p, 0x18, 1 << 15)) return 0;
    P(p, 0x18) &= ~(1u << 4);               if (!spin(p, 0x18, 1 << 14)) return 0;
    P(p, 0x00) = (uint32_t)(uintptr_t)clb;  P(p, 0x04) = 0;
    P(p, 0x08) = (uint32_t)(uintptr_t)fis;  P(p, 0x0C) = 0;
    P(p, 0x30) = 0xFFFFFFFF; P(p, 0x10) = 0xFFFFFFFF; P(p, 0x14) = 0;
    P(p, 0x18) |= 1 << 4;
    P(p, 0x18) |= 1;
    cur = p;
    return 1;
}
/* cmd: 0x25 read, 0x35 write, 0xEA flush */
static int command(int n, int cmd, uint32_t lba) {
    int p = ports[n], data = cmd != 0xEA, wr = cmd == 0x35;
    if (!select_port(p) || !spin(p, 0x20, 0x88)) return 0;
    memset(table, 0, sizeof(table));
    table[0] = 0x27; table[1] = 0x80; table[2] = cmd;
    table[4] = lba; table[5] = lba >> 8; table[6] = lba >> 16; table[7] = 0x40; table[8] = lba >> 24;
    if (data) {
        table[12] = 1;
        *(uint32_t *)(table + 0x80) = (uint32_t)(uintptr_t)bounce;
        *(uint32_t *)(table + 0x8C) = 511;
    }
    clb[0] = 5 | wr << 6 | data << 16; clb[1] = 0; clb[2] = (uint32_t)(uintptr_t)table; clb[3] = 0;
    P(p, 0x10) = 0xFFFFFFFF;
    __asm__ volatile("" : : : "memory");
    P(p, 0x38) = 1;
    for (int i = 0; i < 500000; i++) {
        if (P(p, 0x10) & (1u << 30)) break;
        if (!(P(p, 0x38) & 1)) return !(P(p, 0x20) & 1);
        udelay(10);
    }
    cur = -1;                               /* failed: reinitialise the port next time */
    return 0;
}
int ahci_read(int n, uint32_t lba, void *buf) { if (!command(n, 0x25, lba)) return 0; memcpy(buf, bounce, 512); return 1; }
int ahci_write(int n, uint32_t lba, const void *buf) { memcpy(bounce, buf, 512); return command(n, 0x35, lba); }
int ahci_flush(int n) { return command(n, 0xEA, 0); }
