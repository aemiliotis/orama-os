/* More wired network cards, all polled: Intel e1000/e1000e/igb, Realtek
   RTL8168/8111/8169/8101, VirtIO (legacy/transitional) and AMD PCnet. */
#include "os.h"
#include "io.h"
#include "pci.h"
#include "nicmore.h"

#define PTR(p) ((uint32_t)(uintptr_t)(p))
#define BARRIER() __asm__ volatile("mfence" : : : "memory")
#define NRX 32
#define NTX 8
#define BUF 2048

static uint8_t rxb[NRX][BUF] __attribute__((aligned(16)));
static uint8_t txb[NTX][BUF] __attribute__((aligned(16)));
static int rxi, txi;

static int io_bar(PciDev *d) {
    uint32_t v = pci_read(d, 0x10);
    if (!(v & 1) || !(v & ~3u)) return 0;
    pci_write(d, 4, (pci_read(d, 4) & 0xFFFF) | 5);
    return v & ~3u;
}

/* ---------- Intel ---------- */
static const uint16_t intel_ids[] = {
    /* PCI / PCI-X */
    0x1000,0x1001,0x1004,0x1008,0x1009,0x100C,0x100D,0x100E,0x100F,0x1010,0x1011,0x1012,0x1013,0x1014,0x1015,
    0x1016,0x1017,0x1018,0x1019,0x101A,0x101D,0x101E,0x1026,0x1027,0x1028,0x1075,0x1076,0x1077,0x1078,0x1079,
    0x107A,0x107B,0x108A,0x1099,0x10B5,
    /* PCI Express */
    0x105E,0x105F,0x1060,0x107C,0x107D,0x107E,0x108B,0x108C,0x109A,0x10A4,0x10A5,0x10B9,0x10BA,0x10BB,0x10BC,
    0x10D3,0x10D5,0x10D9,0x10DA,0x10F6,
    /* on-board (chipset) 82566..I219 */
    0x1049,0x104A,0x104B,0x104C,0x104D,0x10BD,0x10BF,0x10C0,0x10C2,0x10C3,0x10CB,0x10CC,0x10CD,0x10CE,0x10E5,
    0x10EA,0x10EB,0x10EF,0x10F0,0x10F5,0x1501,0x1502,0x1503,0x150C,0x153A,0x153B,0x155A,0x1559,0x15A0,0x15A1,
    0x15A2,0x15A3,0x156F,0x1570,0x15B7,0x15B8,0x15B9,0x15BB,0x15BC,0x15BD,0x15BE,0x15D6,0x15D7,0x15D8,0x15E3,
    0x0D4C,0x0D4D,0x0D4E,0x0D4F,0x0D53,0x0D55,0x15F4,0x15F5,0x15F9,0x15FA,0x15FB,0x15FC,0x1A1C,0x1A1D,0x1A1E,
    0x1A1F,0x550A,0x550B,0x550C,0x550D,0x550E,0x550F };
static const uint16_t igb_ids[] = {
    0x10A7,0x10A9,0x10C9,0x10E6,0x10E7,0x10E8,0x1521,0x1522,0x1523,0x1524,0x150E,0x150F,0x1510,0x1511,0x1516,
    0x1533,0x1536,0x1537,0x1538,0x1539,0x157B,0x157C };
static int in_list(const uint16_t *l, int n, int id) { for (int i = 0; i < n; i++) if (l[i] == id) return 1; return 0; }
#define COUNT(a) (int)(sizeof(a) / sizeof((a)[0]))

typedef struct { volatile uint32_t lo, hi; volatile uint16_t len, sum; volatile uint8_t status, err; volatile uint16_t vlan; } ERx;
typedef struct { volatile uint32_t lo, hi; volatile uint16_t len; volatile uint8_t cso, cmd, status, css; volatile uint16_t vlan; } ETx;
static ERx erx[NRX] __attribute__((aligned(128)));
static ETx etx[NTX] __attribute__((aligned(128)));
static volatile uint8_t *em;
static int adv;                                           /* igb receive format */
static uint32_t rq = 0x2800, tq = 0x3800;                 /* queue 0 registers */
#define EM(o) (*(volatile uint32_t *)(em + (o)))

static int intel_init(PciDev *d, uint8_t *mac) {
    int igb = in_list(igb_ids, COUNT(igb_ids), d->device);
    if (!(em = pci_mmio(d, 0))) return 0;
    uint32_t ral = EM(0x5400), rah = EM(0x5404);        /* address set by the firmware */
    EM(0xD8) = 0xFFFFFFFF;
    EM(0x100) = 0; EM(0x400) = 0;
    EM(0x0) |= 1u << 26;                                 /* reset */
    udelay(10000);
    for (int i = 0; i < 1000 && (EM(0x0) & 1u << 26); i++) udelay(100);
    udelay(10000);
    EM(0xD8) = 0xFFFFFFFF; (void)EM(0xC0);
    if (!(ral | (rah & 0xFFFF))) { ral = EM(0x5400); rah = EM(0x5404); }
    if (!(ral | (rah & 0xFFFF))) return 0;
    EM(0x5400) = ral; EM(0x5404) = (rah & 0xFFFF) | 1u << 31;
    for (int i = 0; i < 4; i++) mac[i] = ral >> (8 * i);
    mac[4] = rah; mac[5] = rah >> 8;
    EM(0x0) = (EM(0x0) & ~((1u << 3) | (1u << 31) | (1u << 7))) | (1u << 6) | (1u << 5);   /* link up, auto speed */
    EM(0x20) = 0x1200u | 0u << 16 | 1u << 21 | 1u << 26;    /* PHY: power up, renegotiate */
    for (int i = 0; i < 1000 && !(EM(0x20) & (1u << 28 | 1u << 30)); i++) udelay(10);
    for (int i = 0; i < 128; i++) EM(0x5200 + 4 * i) = 0;
    for (int i = 0; i < NRX; i++) erx[i] = (ERx){ .lo = PTR(rxb[i]) };
    memset(etx, 0, sizeof(etx));
    adv = igb;
    rq = igb ? 0xC000 : 0x2800; tq = igb ? 0xE000 : 0x3800;
    EM(rq) = PTR(erx); EM(rq + 4) = 0; EM(rq + 8) = sizeof(erx);
    if (igb) {
        EM(rq + 0x0C) = 2 | 1u << 25;                    /* 2 KB buffers, advanced one-buffer descriptors */
        EM(rq + 0x28) |= 1u << 25;
        for (int i = 0; i < 1000 && !(EM(rq + 0x28) & 1u << 25); i++) udelay(10);
    }
    EM(rq + 0x10) = 0; EM(rq + 0x18) = 0;
    EM(0x100) = (1u << 1) | (1u << 15) | (1u << 26);     /* enable, broadcast, strip CRC */
    EM(rq + 0x18) = NRX - 1;
    EM(tq) = PTR(etx); EM(tq + 4) = 0; EM(tq + 8) = sizeof(etx);
    if (igb) {
        EM(tq + 0x28) |= 1u << 25;
        for (int i = 0; i < 1000 && !(EM(tq + 0x28) & 1u << 25); i++) udelay(10);
    }
    EM(tq + 0x10) = 0; EM(tq + 0x18) = 0;
    EM(0x410) = 0x0060200A;
    EM(0x400) = (1u << 1) | (1u << 3) | (0x0F << 4) | (0x40 << 12);
    return 1;
}
static void intel_send(const void *f, int n) {
    ETx *t = &etx[txi];
    for (int i = 0; t->cmd && !(t->status & 1); i++) { if (i > 10000) return; udelay(10); }
    memcpy(txb[txi], f, n);
    t->lo = PTR(txb[txi]); t->hi = 0; t->len = n; t->status = 0; t->cmd = 0x0B;
    txi = (txi + 1) % NTX;
    BARRIER();
    EM(tq + 0x18) = txi;
}
static int intel_recv(void *out, int cap) {
    ERx *r = &erx[rxi];
    int n;
    if (adv) {                                           /* status at byte 8, length at byte 12 */
        volatile uint32_t *w = (volatile uint32_t *)r;
        if (!(w[2] & 1)) return 0;
        n = (w[2] & 2) ? (int)(w[3] & 0xFFFF) : 0;
    } else {
        if (!(r->status & 1)) return 0;
        n = (r->status & 2) && !r->err ? r->len : 0;
    }
    if (n > cap) n = cap;
    memcpy(out, rxb[rxi], n);
    *r = (ERx){ .lo = PTR(rxb[rxi]) };                   /* the card overwrote the address */
    BARRIER();
    EM(rq + 0x18) = rxi;
    rxi = (rxi + 1) % NRX;
    return n;
}

/* ---------- Realtek gigabit / PCIe fast ethernet ---------- */
typedef struct { volatile uint32_t opts1, opts2, lo, hi; } Rd;
static Rd rrx[NRX] __attribute__((aligned(256))), rtx[NTX] __attribute__((aligned(256)));
static int rio;
static int realtek_match(const PciDev *d) {
    if (d->vendor == 0x10EC) return d->device == 0x8168 || d->device == 0x8169 || d->device == 0x8167 ||
                                    d->device == 0x8136 || d->device == 0x8161;
    return d->vendor == 0x1186 && (d->device == 0x4300 || d->device == 0x4302);
}
static void rown(int i) { rrx[i].opts2 = 0; BARRIER(); rrx[i].opts1 = 0x80000000u | (i == NRX - 1 ? 0x40000000u : 0) | 1536; }
static int realtek_init(PciDev *d, uint8_t *mac) {
    if (!(rio = io_bar(d))) return 0;
    outb(rio + 0x37, 0x10);
    for (int i = 0; i < 1000 && (inb(rio + 0x37) & 0x10); i++) udelay(100);
    if (inb(rio + 0x37) & 0x10) return 0;
    for (int i = 0; i < 6; i++) mac[i] = inb(rio + i);
    outw(rio + 0x3C, 0); outw(rio + 0x3E, 0xFFFF);
    outb(rio + 0x50, 0xC0);                              /* unlock configuration */
    outw(rio + 0xE0, inw(rio + 0xE0) & ~0x0060);         /* no checksum or VLAN offload */
    for (int i = 0; i < NRX; i++) { rrx[i].lo = PTR(rxb[i]); rrx[i].hi = 0; rown(i); }
    memset(rtx, 0, sizeof(rtx));
    outl(rio + 0x20, PTR(rtx)); outl(rio + 0x24, 0);
    outl(rio + 0xE4, PTR(rrx)); outl(rio + 0xE8, 0);
    outw(rio + 0xDA, 1536);
    outb(rio + 0xEC, 0x3B);
    outb(rio + 0x37, 0x0C);
    outl(rio + 0x40, 0x03000700);
    outl(rio + 0x44, 0x0000E70A);                        /* our MAC + broadcast */
    outl(rio + 0x08, 0xFFFFFFFF); outl(rio + 0x0C, 0xFFFFFFFF);
    outb(rio + 0x50, 0);
    outl(rio + 0x60, 0x80000000u | 0x1200);              /* PHY: power up, renegotiate */
    return 1;
}
static void realtek_send(const void *f, int n) {
    Rd *t = &rtx[txi];
    for (int i = 0; t->opts1 & 0x80000000u; i++) { if (i > 10000) return; udelay(10); }
    memcpy(txb[txi], f, n);
    if (n < 60) { memset(txb[txi] + n, 0, 60 - n); n = 60; }
    t->lo = PTR(txb[txi]); t->hi = 0; t->opts2 = 0;
    BARRIER();
    t->opts1 = 0xB0000000u | (txi == NTX - 1 ? 0x40000000u : 0) | n;
    BARRIER();
    outb(rio + 0x38, 0x40);
    txi = (txi + 1) % NTX;
}
static int realtek_recv(void *out, int cap) {
    uint32_t s = rrx[rxi].opts1;
    if (s & 0x80000000u) return 0;
    int n = (s & 0x30000000) == 0x30000000 && !(s & 0x00200000) ? (int)(s & 0x3FFF) - 4 : 0;
    if (n > cap) n = cap;
    if (n < 0) n = 0;
    memcpy(out, rxb[rxi], n);
    rown(rxi);
    rxi = (rxi + 1) % NRX;
    return n;
}

/* ---------- VirtIO network, legacy interface ---------- */
typedef struct { uint32_t lo, hi, len; uint16_t flags, next; } VDesc;
typedef struct { volatile uint8_t *mem; VDesc *desc; volatile uint16_t *avail, *used; int size; uint16_t seen; } VQ;
static uint8_t vmem[2][16384] __attribute__((aligned(4096)));
static uint8_t vhdr[NRX][16], vthdr[16];
static VQ vrx, vtx;
static int vio;
static int vq_setup(VQ *q, int n) {
    outw(vio + 0x0E, n);
    int size = inw(vio + 0x0C);
    if (size < 2 * NRX || size > 512) return 0;
    int availsz = 6 + 2 * size, usedoff = (16 * size + availsz + 4095) & ~4095;
    if (usedoff + 6 + 8 * size > (int)sizeof(vmem[0])) return 0;
    memset(vmem[n], 0, sizeof(vmem[n]));
    q->size = size; q->seen = 0;
    q->desc = (VDesc *)vmem[n];
    q->avail = (volatile uint16_t *)(vmem[n] + 16 * size);
    q->used = (volatile uint16_t *)(vmem[n] + usedoff);
    q->avail[0] = 1;                                     /* no interrupts */
    outl(vio + 0x08, PTR(vmem[n]) >> 12);
    return 1;
}
static void vq_push(VQ *q, int head) {
    q->avail[2 + q->avail[1] % q->size] = head;
    BARRIER();
    q->avail[1]++;
}
static int virtio_init(PciDev *d, uint8_t *mac) {
    if (!(vio = io_bar(d))) return 0;
    outb(vio + 0x12, 0);
    outb(vio + 0x12, 1); outb(vio + 0x12, 3);
    uint32_t feat = inl(vio);
    if (!(feat & 1u << 5)) return 0;
    outl(vio + 4, 1u << 5);                              /* only the MAC address */
    if (!vq_setup(&vrx, 0) || !vq_setup(&vtx, 1)) return 0;
    for (int i = 0; i < 6; i++) mac[i] = inb(vio + 0x14 + i);
    for (int i = 0; i < NRX; i++) {
        vrx.desc[2 * i] = (VDesc){ PTR(vhdr[i]), 0, 10, 3, 2 * i + 1 };     /* NEXT | WRITE */
        vrx.desc[2 * i + 1] = (VDesc){ PTR(rxb[i]), 0, BUF, 2, 0 };
        vq_push(&vrx, 2 * i);
    }
    outb(vio + 0x12, 7);
    outw(vio + 0x10, 0);
    return 1;
}
static void virtio_send(const void *f, int n) {
    for (int i = 0; vtx.used[1] != vtx.seen; i++) { if (i > 10000) return; udelay(10); }
    memcpy(txb[0], f, n);
    if (n < 60) { memset(txb[0] + n, 0, 60 - n); n = 60; }
    vtx.desc[0] = (VDesc){ PTR(vthdr), 0, 10, 1, 1 };
    vtx.desc[1] = (VDesc){ PTR(txb[0]), 0, n, 0, 0 };
    vq_push(&vtx, 0);
    vtx.seen++;
    outw(vio + 0x10, 1);
}
static int virtio_recv(void *out, int cap) {
    if (vrx.used[1] == vrx.seen) return 0;
    BARRIER();
    volatile uint32_t *e = (volatile uint32_t *)(vrx.used + 2) + 2 * (vrx.seen % vrx.size);
    int head = e[0], n = (int)e[1] - 10;
    vrx.seen++;
    if (head < 0 || head >= 2 * NRX) return 0;
    if (n > cap) n = cap;
    if (n < 0) n = 0;
    memcpy(out, rxb[head / 2], n);
    vq_push(&vrx, head);
    outw(vio + 0x10, 0);
    return n;
}

/* ---------- AMD PCnet (VirtualBox, VMware, QEMU) ---------- */
typedef struct { volatile uint32_t addr, flags, len, res; } Pd;
static Pd prx[NRX] __attribute__((aligned(16))), ptx[NTX] __attribute__((aligned(16)));
static uint32_t pinit[7] __attribute__((aligned(4)));
static int pio;
static void csr_w(int r, uint32_t v) { outl(pio + 0x14, r); outl(pio + 0x10, v); }
static uint32_t csr_r(int r) { outl(pio + 0x14, r); return inl(pio + 0x10); }
static int pcnet_init(PciDev *d, uint8_t *mac) {
    if (!(pio = io_bar(d))) return 0;
    for (int i = 0; i < 6; i++) mac[i] = inb(pio + i);
    (void)inl(pio + 0x18); (void)inw(pio + 0x14);        /* reset from either width */
    udelay(1000);
    outl(pio + 0x10, 0);                                 /* 32-bit access */
    outl(pio + 0x14, 20); outl(pio + 0x1C, 2);           /* 32-bit structures */
    for (int i = 0; i < NRX; i++) prx[i] = (Pd){ PTR(rxb[i]), 0x80000000u | 0xF000 | (-1536 & 0xFFF), 0, 0 };
    memset(ptx, 0, sizeof(ptx));
    pinit[0] = 5u << 20 | 3u << 28;                      /* 32 receive, 8 transmit */
    pinit[1] = mac[0] | mac[1] << 8 | mac[2] << 16 | (uint32_t)mac[3] << 24;
    pinit[2] = mac[4] | mac[5] << 8;
    pinit[3] = pinit[4] = 0;
    pinit[5] = PTR(prx); pinit[6] = PTR(ptx);
    csr_w(4, csr_r(4) | 0x800);                          /* pad short frames */
    csr_w(1, PTR(pinit) & 0xFFFF); csr_w(2, PTR(pinit) >> 16);
    csr_w(0, 1);
    for (int i = 0; i < 1000 && !(csr_r(0) & 0x100); i++) udelay(100);
    if (!(csr_r(0) & 0x100)) return 0;
    csr_w(0, 0x102);                                     /* acknowledge, start */
    return 1;
}
static void pcnet_send(const void *f, int n) {
    Pd *t = &ptx[txi];
    for (int i = 0; t->flags & 0x80000000u; i++) { if (i > 10000) return; udelay(10); }
    memcpy(txb[txi], f, n);
    t->addr = PTR(txb[txi]); t->len = 0;
    BARRIER();
    t->flags = 0x83000000u | 0xF000 | (-n & 0xFFF);
    csr_w(0, 0x08);                                      /* transmit now */
    txi = (txi + 1) % NTX;
}
static int pcnet_recv(void *out, int cap) {
    uint32_t s = prx[rxi].flags;
    if (s & 0x80000000u) return 0;
    int n = (s & 0x40000000) ? 0 : (int)(prx[rxi].len & 0xFFF) - 4;
    if (n > cap) n = cap;
    if (n < 0) n = 0;
    memcpy(out, rxb[rxi], n);
    prx[rxi].len = 0;
    BARRIER();
    prx[rxi].flags = 0x80000000u | 0xF000 | (-1536 & 0xFFF);
    rxi = (rxi + 1) % NRX;
    return n;
}

/* ---------- selection ---------- */
enum { NONE, INTEL, REALTEK, VIRTIO, PCNET };
static int chip;
static int family(const PciDev *d) {
    if (d->vendor == 0x8086 && (in_list(intel_ids, COUNT(intel_ids), d->device) || in_list(igb_ids, COUNT(igb_ids), d->device))) return INTEL;
    if (realtek_match(d)) return REALTEK;
    if (d->vendor == 0x1AF4 && d->device == 0x1000) return VIRTIO;
    if (d->vendor == 0x1022 && d->device == 0x2000) return PCNET;
    return NONE;
}
int nicmore_known(const PciDev *d) { return family(d) != NONE; }
int nicmore_init(uint8_t *mac) {
    for (int i = 0; i < pci_count; i++) {
        PciDev *d = &pci_dev[i];
        int k = family(d), ok = 0;
        rxi = txi = 0;
        if (k == INTEL) ok = intel_init(d, mac);
        else if (k == REALTEK) ok = realtek_init(d, mac);
        else if (k == VIRTIO) ok = virtio_init(d, mac);
        else if (k == PCNET) ok = pcnet_init(d, mac);
        if (ok) {
            chip = k;
            scopy(net_status, k == INTEL ? "Intel Ethernet: ready" : k == REALTEK ? "Realtek Ethernet: ready" :
                              k == VIRTIO ? "VirtIO network: ready" : "AMD PCnet: ready", 64);
            return 1;
        }
    }
    return 0;
}
void nicmore_send(const void *f, int n) {
    if (n <= 0 || n > 1514) return;
    if (chip == INTEL) intel_send(f, n);
    else if (chip == REALTEK) realtek_send(f, n);
    else if (chip == VIRTIO) virtio_send(f, n);
    else if (chip == PCNET) pcnet_send(f, n);
}
int nicmore_recv(void *f, int cap) {
    return chip == INTEL ? intel_recv(f, cap) : chip == REALTEK ? realtek_recv(f, cap) :
           chip == VIRTIO ? virtio_recv(f, cap) : chip == PCNET ? pcnet_recv(f, cap) : 0;
}
int nicmore_link(void) {
    if (chip == INTEL) return !!(EM(0x8) & 2);
    if (chip == REALTEK) return !!(inb(rio + 0x6C) & 2);
    return chip != NONE;
}
