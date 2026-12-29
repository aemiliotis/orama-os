/* Broadcom BCM57780 gigabit Ethernet, polled, 10/100 Mb/s.
   Initialisation sequence and register layout follow the FreeBSD/NetBSD bge driver
   (Copyright (c) 1997-2001 Bill Paul, BSD license). Not tested on hardware yet. */
/*
 * Copyright (c) 2001 Wind River Systems
 * Copyright (c) 1997, 1998, 1999, 2001
 *	Bill Paul <wpaul@windriver.com>.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *	This product includes software developed by Bill Paul.
 * 4. Neither the name of the author nor the names of any co-contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY Bill Paul AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL Bill Paul OR THE VOICES IN HIS HEAD
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
#include "os.h"
#include "pci.h"

static volatile uint8_t *regs;
static PciDev *dev;
#define RD(r) (*(volatile uint32_t *)(regs + (r)))
#define WR(r, v) (*(volatile uint32_t *)(regs + (r)) = (uint32_t)(v))
#define MEM(off) (0x8000 + (off))                 /* window onto NIC memory, base 0 */

typedef struct { uint32_t hi, lo; uint16_t len, idx, flags, type, tcp, ip, vlan, err; uint32_t rsvd, opaque; } RxBd;
typedef struct { uint32_t hi, lo; uint16_t flags, len, vlan, rsvd; } TxBd;
static volatile RxBd rx_std[512] __attribute__((aligned(4096))), rx_ret[512] __attribute__((aligned(4096)));
static volatile TxBd tx_ring[512] __attribute__((aligned(4096)));
static volatile uint8_t status[32] __attribute__((aligned(4096)));
static uint8_t rxbuf[512][1536], txbuf[16][1536] __attribute__((aligned(16)));
static int ret_cons, std_head, tx_prod, link;
static uint8_t mac_addr[6];

static uint32_t ind_read(uint32_t off) { pci_write(dev, 0x7C, off); uint32_t v = pci_read(dev, 0x84); pci_write(dev, 0x7C, 0); return v; }
static void ind_write(uint32_t off, uint32_t v) { pci_write(dev, 0x7C, off); pci_write(dev, 0x84, v); pci_write(dev, 0x7C, 0); }
static int wait_clear(int reg, uint32_t bits) { for (int i = 0; i < 20000; i++) { if (!(RD(reg) & bits)) return 1; udelay(10); } return 0; }
static void say(const char *s) { scopy(net_status, "BCM57780: ", 64); sadd(net_status, s, 64); }

static int phy_read(int reg) {
    WR(0x44C, 0x08000000 | 0x20000000 | 1 << 21 | reg << 16);
    if (!wait_clear(0x44C, 0x20000000)) return 0;
    udelay(5);
    uint32_t v = RD(0x44C);
    return v & 0x10000000 ? 0 : v & 0xFFFF;
}
static void phy_write(int reg, int val) { WR(0x44C, 0x04000000 | 0x20000000 | 1 << 21 | reg << 16 | val); wait_clear(0x44C, 0x20000000); }

static void chip_reset(void) {
    uint32_t cache = pci_read(dev, 0x0C), cmd = pci_read(dev, 0x04);
    uint32_t misc = 0x80 | 0x02 | 0x08 | 0x10;       /* indirect, mask INTx, word swap, pcistate rw */
    pci_write(dev, 0x68, misc);
    WR(0x6894, 0);                                   /* no fastboot */
    ind_write(0xB50, 0x4B657654);                    /* firmware mailbox magic */
    if (RD(0x7E2C) == 0x60) WR(0x7E2C, 0x20);
    WR(0x6804, 1u << 29);
    WR(0x6804, 1 | 0x82 | 1u << 29);                 /* core clock reset */
    udelay(100000);
    pci_write(dev, 0x68, misc);
    pci_write(dev, 0x0C, cache);
    pci_write(dev, 0x04, cmd);
    for (int cap = pci_read(dev, 0x34) & 0xFC, i = 0; cap && i < 32; i++) {
        uint32_t h = pci_read(dev, cap);
        if ((h & 0xFF) == 0x10) pci_write(dev, cap + 8, (pci_read(dev, cap + 8) & 0xFFFF & ~0x810u) | 0x000F0000);
        cap = h >> 8 & 0xFC;
    }
    WR(0x6804, 0x82);
    WR(0x4000, 2);                                   /* memory arbiter */
    for (int i = 0; i < 100000 && ind_read(0xB50) != ~0x4B657654u; i++) udelay(10);
    WR(0x6800, 0x04 | 0x10 | 0x20);                  /* DMA byte/word swapping */
    WR(0x400, 0);
    WR(0x7C00, RD(0x7C00) | 1 << 25);
    udelay(10000);
}

static int block_init(void) {
    pci_write(dev, 0x7C, 0);
    WR(0x4410, 0); WR(0x4414, 0x10); WR(0x4418, 0x60); WR(0x4434, 5); WR(0x4438, 10);
    WR(0x4400, 2 | 0x10);
    udelay(100);
    if (!(RD(0x4400) & 2)) { say("buffer manager did not start"); return 0; }
    WR(0x5C00, 0xFFFFFFFF); WR(0x5C00, 0);
    if (!wait_clear(0x5C00, 0xFFFFFFFF)) { say("queue reset failed"); return 0; }
    WR(0x2450, 0); WR(0x2454, (uint32_t)(uintptr_t)rx_std); WR(0x2458, 512 << 16); WR(0x245C, 0x6000);
    WR(0x26C, 0);
    WR(0x2C18, 8);
    WR(MEM(0x100), 0); WR(MEM(0x104), (uint32_t)(uintptr_t)tx_ring); WR(MEM(0x108), 512 << 16); WR(MEM(0x10C), 0x4000);
    WR(0x284, 0);
    WR(MEM(0x200), 0); WR(MEM(0x204), (uint32_t)(uintptr_t)rx_ret); WR(MEM(0x208), 512 << 16); WR(MEM(0x20C), 0);
    int sum = 0; for (int i = 0; i < 6; i++) sum += mac_addr[i];
    WR(0x438, sum & 0x3FF);
    WR(0x464, 0x2620); WR(0x500, 0x08); WR(0x2010, 0x181); WR(0x2018, 0x7FFFFF); WR(0x2014, 1);
    WR(0x3C00, 0);
    if (!wait_clear(0x3C00, 2)) { say("coalescing engine busy"); return 0; }
    WR(0x3C08, 150); WR(0x3C0C, 150); WR(0x3C10, 10); WR(0x3C14, 10); WR(0x3C20, 1); WR(0x3C24, 1);
    memset((void *)status, 0, 32);
    WR(0x3C38, 0); WR(0x3C3C, (uint32_t)(uintptr_t)status);
    WR(0x3C00, 0x100 | 2);
    WR(0x3000, 2 | 4); WR(0x2000, 2);
    WR(0x400, 0x00200000 | 0x00400000 | 0x1000 | 0x8000 | 0x800 | 0x4000 | 0x00800000 | 4);
    WR(0x6808, 8);
    WR(0x4C00, 2 | 0x3FC | 0x20000000);
    udelay(40);
    WR(0x4900, RD(0x4900) | 4);
    WR(0x4800, 2 | 0x3FC | 0x800 | 0x1000 | 0x2000 | 0x30000);
    udelay(40);
    WR(0x2800, 2); WR(0x2C00, 2); WR(0x2400, 2); WR(0x1C00, 2); WR(0x1000, 2);
    WR(0x0C00, 2); WR(0x1800, 2); WR(0x1400, 2);
    WR(0x0C0C, 0x7FFFFF); WR(0x0C08, 3);
    WR(0x404, 0x00401018); WR(0x450, 0);
    WR(0x454, 0x8000);
    return 1;
}

int bcm_init(uint8_t mac[6]) {
    dev = pci_find_id(0x14E4, 0x1692);
    if (!dev) return 0;
    regs = pci_mmio(dev, 0);
    if (!regs) { say("registers are not reachable"); return 0; }
    pci_write(dev, 0x4C, pci_read(dev, 0x4C) & ~3u);     /* power state D0 */
    pci_write(dev, 0x68, 0x80 | 0x02 | 0x08 | 0x10 | 0x01);
    uint32_t lo = RD(0x410), hi = RD(0x414), sh = ind_read(0xC14);   /* address left by firmware */
    if (sh >> 16 == 0x484B) { lo = sh & 0xFFFF; hi = ind_read(0xC18); }
    if (!(lo | hi)) { say("no MAC address found"); return 0; }
    mac_addr[0] = lo >> 8; mac_addr[1] = lo;
    for (int i = 0; i < 4; i++) mac_addr[2 + i] = hi >> (24 - 8 * i);
    memcpy(mac, mac_addr, 6);

    chip_reset();
    pci_write(dev, 0x68, 0x80 | 0x02 | 0x08 | 0x10 | 0x01);
    for (uint32_t off = 0x300; off < 0xB50; off += 4) WR(MEM(off), 0);
    pci_write(dev, 0x6C, 6u << 24 | 7u << 28 | 3 << 19);  /* PCIe DMA control */
    WR(0x6800, 0x04 | 0x10 | 0x20 | 0x04000000 | 0x20000 | 0x100000);
    pci_write(dev, 0x04, (pci_read(dev, 0x04) & 0xFFFF & ~0x10u) | 6);
    WR(0x6804, 0x82);
    if (!block_init()) return 0;

    for (int i = 0; i < 4; i++) { WR(0x410 + i * 8, lo); WR(0x414 + i * 8, hi); }
    WR(0x43C, 1522);
    for (int i = 0; i < 4; i++) WR(0x470 + i * 4, 0);
    for (int i = 0; i < 512; i++) rx_std[i] = (RxBd){ .lo = (uint32_t)(uintptr_t)rxbuf[i], .len = 1536, .idx = i, .flags = 4 };
    WR(0x26C, 511);
    WR(0x304, 0); WR(0x384, 0);
    WR(0x45C, RD(0x45C) | 2); udelay(100);
    WR(0x468, RD(0x468) | 2); udelay(100);
    WR(0x504, 2);
    ret_cons = std_head = tx_prod = link = 0;

    phy_write(0, 0x8000);                                /* PHY reset */
    for (int i = 0; i < 1000 && (phy_read(0) & 0x8000); i++) udelay(100);
    phy_write(4, 0x01E1);                                /* advertise 10/100 only */
    phy_write(9, 0);
    phy_write(0, 0x1200);                                /* autonegotiate */
    say(phy_read(2) ? "ready, waiting for cable link" : "PHY does not answer");
    return 1;
}

int bcm_link(void) {
    static uint32_t checked;
    if (!regs) return 0;
    if (ticks - checked < 50) return link;
    checked = ticks;
    phy_read(1);
    int up = !!(phy_read(1) & 4);
    if (up && !link) {
        int mode = phy_read(0x19) >> 8 & 7;             /* negotiated speed and duplex */
        uint32_t m = RD(0x400) & ~0x0Eu;
        m |= 4;                                          /* MII port */
        if (mode == 1 || mode == 3) m |= 2;              /* half duplex */
        WR(0x400, m);
        say(mode >= 3 ? "link up, 100 Mb/s" : "link up, 10 Mb/s");
    } else if (!up && link) say("no cable link");
    link = up;
    return link;
}

void bcm_send(const void *f, int len) {
    if (!regs || len > 1514) return;
    int cons = *(volatile uint16_t *)(status + 18);
    if (((tx_prod - cons) & 511) >= 15) return;          /* all buffers in flight: drop */
    uint8_t *b = txbuf[tx_prod % 16];
    memcpy(b, f, len);
    if (len < 60) { memset(b + len, 0, 60 - len); len = 60; }
    tx_ring[tx_prod] = (TxBd){ 0, (uint32_t)(uintptr_t)b, 4, len, 0, 0 };
    tx_prod = (tx_prod + 1) & 511;
    __asm__ volatile("" : : : "memory");
    WR(0x304, tx_prod);
}

int bcm_recv(void *out, int cap) {
    if (!regs) return 0;
    while (ret_cons != *(volatile uint16_t *)(status + 16)) {
        volatile RxBd *r = &rx_ret[ret_cons];
        int i = r->idx & 511, n = r->len - 4, bad = r->flags & 0x400;
        if (!bad && n > 0) { if (n > cap) n = cap; memcpy(out, rxbuf[i], n); }
        rx_std[std_head] = (RxBd){ .lo = (uint32_t)(uintptr_t)rxbuf[i], .len = 1536, .idx = i, .flags = 4 };
        std_head = (std_head + 1) & 511;
        ret_cons = (ret_cons + 1) & 511;
        WR(0x284, ret_cons);
        WR(0x26C, (std_head + 511) & 511);
        if (!bad && n > 0) return n;
    }
    return 0;
}
