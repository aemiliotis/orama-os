/* USB 3 (xHCI) controllers: hubs and boot-protocol keyboards and mice, polled.
   Devices are found at start-up; hot plugging is not handled. */
#include "os.h"
#include "pci.h"
#include "usbhid.h"
#include "xhci.h"

#define PTR(p) ((uint32_t)(uintptr_t)(p))
#define BARRIER() __asm__ volatile("mfence" : : : "memory")
#define RING 32
#define NDEV 16
#define NHID 6
#define MAXSP 256

typedef struct { volatile uint32_t p0, p1, status, ctl; } Trb;
typedef struct { Trb t[RING]; int i, cycle; } __attribute__((aligned(1024))) Ring;
typedef struct { int slot, speed, root, depth, tt_slot, tt_port, entries, hubports; uint32_t route; } Dev;
typedef struct { int slot, dci, kind, len, dead; Ring ring; uint8_t data[64] __attribute__((aligned(64))); HidKeys keys; } Hid;

static volatile uint8_t *cap, *op, *rt;
static volatile uint32_t *db;
static int csz, nslot, ndev, nhid, nkbd, nmouse, up;
static uint64_t dcbaa[256] __attribute__((aligned(4096)));
static uint64_t sparr[MAXSP] __attribute__((aligned(4096)));
static uint8_t sppage[MAXSP][4096] __attribute__((aligned(4096)));
static uint8_t outctx[NDEV][2048] __attribute__((aligned(4096)));
static uint8_t inctx[4096] __attribute__((aligned(4096)));
static uint8_t buf[512] __attribute__((aligned(512)));
static Ring cmdring, ep0[NDEV];
static Trb evt[256] __attribute__((aligned(4096)));
static uint32_t erst[4] __attribute__((aligned(64)));
static int ev_i, ev_cycle;
static Hid hids[NHID];

#define M(base, o) (*(volatile uint32_t *)((base) + (o)))
static void wr64(volatile uint8_t *base, int off, uint32_t v) { M(base, off) = v; M(base, off + 4) = 0; }
static void ms(int n) { while (n--) udelay(1000); }
static int wait_bits(volatile uint8_t *base, int off, uint32_t mask, uint32_t want, int tries) {
    for (int i = 0; i < tries; i++) { if ((M(base, off) & mask) == want) return 1; udelay(100); }
    return 0;
}

static void ring_init(Ring *r) { memset(r, 0, sizeof(*r)); r->cycle = 1; }
static void push(Ring *r, uint32_t p0, uint32_t p1, uint32_t status, uint32_t ctl) {
    Trb *t = &r->t[r->i];
    t->p0 = p0; t->p1 = p1; t->status = status;
    BARRIER();
    t->ctl = ctl | r->cycle;
    if (++r->i == RING - 1) {                            /* link back to the start */
        Trb *l = &r->t[r->i];
        l->p0 = PTR(r->t); l->p1 = 0; l->status = 0;
        BARRIER();
        l->ctl = 6u << 10 | 2 | r->cycle;
        r->i = 0; r->cycle ^= 1;
    }
}

static int next_event(Trb *out) {
    Trb *e = &evt[ev_i];
    if ((int)(e->ctl & 1) != ev_cycle) return 0;
    BARRIER();
    out->p0 = e->p0; out->p1 = e->p1; out->status = e->status; out->ctl = e->ctl;
    if (++ev_i == 256) { ev_i = 0; ev_cycle ^= 1; }
    wr64(rt, 0x38, PTR(&evt[ev_i]) | 8);
    return 1;
}
static void hid_event(const Trb *e);
/* waits for an event of the given type (and slot); returns completion code, 0 on timeout */
static int wait_event(int type, int slot, Trb *out) {
    for (int i = 0; i < 10000; i++) {
        Trb e;
        while (next_event(&e)) {
            int t = e.ctl >> 10 & 63;
            if (t == type && (!slot || (int)(e.ctl >> 24) == slot)) { if (out) *out = e; return e.status >> 24; }
            if (t == 32) hid_event(&e);
        }
        udelay(100);
    }
    return 0;
}
static int command(uint32_t p0, uint32_t ctl, int *slot) {
    Trb e;
    push(&cmdring, p0, 0, 0, ctl);
    BARRIER();
    db[0] = 0;
    int cc = wait_event(33, 0, &e);
    if (slot) *slot = e.ctl >> 24;
    return cc == 1;
}
static int control(Dev *d, int type, int req, int value, int index, int len) {
    Ring *r = &ep0[d->slot - 1];
    int in = type & 0x80;
    push(r, (uint32_t)type | req << 8 | (uint32_t)value << 16, index | (uint32_t)len << 16, 8,
         2u << 10 | 1u << 6 | (len ? (in ? 3u : 2u) << 16 : 0));
    if (len) push(r, PTR(buf), 0, len, 3u << 10 | (in ? 1u << 16 : 0));
    push(r, 0, 0, 0, 4u << 10 | 1u << 5 | (len && in ? 0 : 1u << 16));
    BARRIER();
    db[d->slot] = 1;
    int cc = wait_event(32, d->slot, 0);
    return cc == 1 || cc == 13 ? len : -1;
}

/* input context: entry 0 is the control context, 1 the slot, 1 + dci an endpoint */
static uint32_t *ictx(int i) { return (uint32_t *)(inctx + i * csz); }
static void input(const Dev *d, uint32_t add) {
    memset(inctx, 0, sizeof(inctx));
    ictx(0)[1] = add;
    uint32_t *s = ictx(1);
    s[0] = d->route | d->speed << 20 | (d->hubports ? 1u << 26 : 0) | (uint32_t)d->entries << 27;
    s[1] = d->root << 16 | (uint32_t)d->hubports << 24;
    s[2] = d->tt_slot | d->tt_port << 8;
}
static void endpoint(int dci, int type, int mps, int interval, Ring *r, int avg) {
    uint32_t *e = ictx(1 + dci);
    e[0] = interval << 16;
    e[1] = 3 << 1 | type << 3 | (uint32_t)mps << 16;
    e[2] = PTR(&r->t[r->i]) | r->cycle;
    e[3] = 0;
    e[4] = avg | (type == 7 ? (uint32_t)mps << 16 : 0);
}

static void arm(Hid *h) {
    push(&h->ring, PTR(h->data), 0, h->len, 1u << 10 | 1u << 5 | 1u << 2);
    BARRIER();
    db[h->slot] = h->dci;
}
static void hid_event(const Trb *e) {
    int slot = e->ctl >> 24, dci = e->ctl >> 16 & 31, cc = e->status >> 24;
    for (int i = 0; i < nhid; i++) {
        Hid *h = &hids[i];
        if (h->slot != slot || h->dci != dci || h->dead) continue;
        if (cc != 1 && cc != 13) { h->dead = 1; h->keys.held = 0; return; }
        int n = h->len - (int)(e->status & 0xFFFFFF);
        uint8_t r[8] = {0};
        if (n > 0) memcpy(r, h->data, n > 8 ? 8 : n);
        arm(h);
        usb_hid_report(h->kind, &h->keys, r, n);
    }
}

static void enumerate(int root, uint32_t route, int speed, int depth, int tt_slot, int tt_port);

static void hub(Dev *d, int mtt_unused) {
    (void)mtt_unused;
    int ss = d->speed >= 4;
    if (control(d, 0xA0, 6, ss ? 0x2A00 : 0x2900, 0, 8) < 0) return;
    int n = buf[2];
    if (n > 15) n = 15;
    d->hubports = n;
    input(d, 1);
    if (!command(PTR(inctx), 12u << 10 | (uint32_t)d->slot << 24, 0)) return;
    if (ss) control(d, 0x20, 12, d->depth, 0, 0);        /* set hub depth */
    for (int p = 1; p <= n; p++) control(d, 0x23, 3, 8, p, 0);
    ms(150);
    for (int p = 1; p <= n; p++) {
        if (control(d, 0xA3, 0, 0, p, 4) < 0 || !(buf[0] & 1)) continue;
        control(d, 0x23, 3, 4, p, 0);
        ms(60);
        if (control(d, 0xA3, 0, 0, p, 4) < 0) continue;
        int st = buf[0] | buf[1] << 8;
        control(d, 0x23, 1, 20, p, 0);
        ms(10);
        if (!(st & 2)) continue;
        int speed = ss ? 4 : (st & 0x400) ? 3 : (st & 0x200) ? 2 : 1;
        int split = speed < 3 && d->speed == 3;
        enumerate(d->root, d->route | (uint32_t)p << (4 * d->depth), speed, d->depth + 1,
                  split ? d->slot : speed < 3 ? d->tt_slot : 0, split ? p : speed < 3 ? d->tt_port : 0);
    }
}

/* speed as in PORTSC: 1 full, 2 low, 3 high, 4+ super */
static void enumerate(int root, uint32_t route, int speed, int depth, int tt_slot, int tt_port) {
    if (ndev >= NDEV || depth > 5) return;
    int slot = 0;
    if (!command(0, 9u << 10, &slot) || slot < 1 || slot > NDEV) return;
    ndev++;
    Dev d = { slot, speed, root, depth, tt_slot, tt_port, 1, 0, route };
    int mps = speed >= 4 ? 512 : speed == 3 ? 64 : 8;
    Ring *r = &ep0[slot - 1];
    ring_init(r);
    memset(outctx[slot - 1], 0, sizeof(outctx[0]));
    dcbaa[slot] = PTR(outctx[slot - 1]);
    input(&d, 3);
    endpoint(1, 4, mps, 0, r, 8);
    if (!command(PTR(inctx), 11u << 10 | (uint32_t)slot << 24, 0)) return;
    ms(10);
    if (control(&d, 0x80, 6, 0x0100, 0, 8) < 0) return;
    int cls = buf[4];
    if (speed == 1 && buf[7] && buf[7] != mps) {
        mps = buf[7];
        input(&d, 2);
        endpoint(1, 4, mps, 0, r, 8);
        if (!command(PTR(inctx), 13u << 10 | (uint32_t)slot << 24, 0)) return;
    }
    if (control(&d, 0x80, 6, 0x0200, 0, 9) < 0) return;
    int total = buf[2] | buf[3] << 8, config = buf[5];
    if (total > 512) total = 512;
    if (total < 9 || control(&d, 0x80, 6, 0x0200, 0, total) < 0) return;
    static uint8_t cfg[512];
    memcpy(cfg, buf, total);
    if (control(&d, 0x00, 9, config, 0, 0) < 0) return;
    if (cls == 9) { hub(&d, 0); return; }
    int iface = 0, kind = 0;
    for (int i = 0; i + 2 <= total && cfg[i] >= 2 && i + cfg[i] <= total; i += cfg[i]) {
        if (cfg[i + 1] == 4 && cfg[i] >= 9) {
            iface = cfg[i + 2];
            kind = cfg[i + 5] == 3 && cfg[i + 6] == 1 && (cfg[i + 7] == 1 || cfg[i + 7] == 2) ? cfg[i + 7] : 0;
        } else if (cfg[i + 1] == 5 && cfg[i] >= 7 && kind && (cfg[i + 2] & 0x80) && (cfg[i + 3] & 3) == 3 && nhid < NHID) {
            int dci = (cfg[i + 2] & 15) * 2 + 1, size = (cfg[i + 4] | cfg[i + 5] << 8) & 0x7FF, iv = cfg[i + 6];
            if (speed < 3) { int m = iv * 8; iv = 3; while (iv < 10 && (1 << (iv + 1)) <= m) iv++; }
            else iv = iv ? (iv > 16 ? 15 : iv - 1) : 0;
            Hid *h = &hids[nhid];
            memset(h, 0, sizeof(*h));
            h->slot = slot; h->dci = dci; h->kind = kind; h->len = size > 8 ? 8 : size;
            ring_init(&h->ring);
            if (dci > d.entries) d.entries = dci;
            input(&d, 1 | 1u << dci);
            endpoint(dci, 7, size, iv, &h->ring, h->len);
            if (command(PTR(inctx), 12u << 10 | (uint32_t)slot << 24, 0)) {
                control(&d, 0x21, 0x0B, 0, iface, 0);    /* boot protocol */
                control(&d, 0x21, 0x0A, 0, iface, 0);    /* report only changes */
                nhid++;
                arm(h);
                if (kind == 1) nkbd++; else nmouse++;
            }
            kind = 0;
        }
    }
}

static int start(PciDev *pd) {
    if (!(cap = pci_mmio(pd, 0))) return 0;
    op = cap + (M(cap, 0) & 0xFF);
    rt = cap + (M(cap, 0x18) & ~31u);
    db = (volatile uint32_t *)(cap + (M(cap, 0x14) & ~3u));
    uint32_t p1 = M(cap, 4), p2 = M(cap, 8), cc = M(cap, 0x10);
    csz = (cc & 4) ? 64 : 32;
    for (uint32_t x = (cc >> 16) * 4, i = 0; x && i < 64; i++) {      /* take over from the BIOS */
        uint32_t v = M(cap, x);
        if ((v & 0xFF) == 1) {
            M(cap, x) = v | 1u << 24;
            wait_bits(cap, x, 1u << 16, 0, 10000);
            M(cap, x + 4) = (M(cap, x + 4) & 0x1F1FEE) | 0xE0000000;  /* no more SMIs */
        }
        x = (v >> 8 & 0xFF) ? x + (v >> 8 & 0xFF) * 4 : 0;
    }
    M(op, 0) &= ~1u;
    if (!wait_bits(op, 4, 1, 1, 1000)) return 0;
    M(op, 0) = 2;
    ms(1);
    if (!wait_bits(op, 0, 2, 0, 10000) || !wait_bits(op, 4, 1u << 11, 0, 10000)) return 0;
    int nsp = (p2 >> 27 & 31) | (p2 >> 21 & 31) << 5;
    if (nsp > MAXSP || !(M(op, 8) & 1)) return 0;        /* needs 4 KB pages */
    memset(dcbaa, 0, sizeof(dcbaa));
    for (int i = 0; i < nsp; i++) sparr[i] = PTR(sppage[i]);
    if (nsp) dcbaa[0] = PTR(sparr);
    nslot = p1 & 0xFF;
    if (nslot > NDEV) nslot = NDEV;
    M(op, 0x38) = nslot;
    wr64(op, 0x30, PTR(dcbaa));
    ring_init(&cmdring);
    wr64(op, 0x18, PTR(cmdring.t) | 1);
    memset(evt, 0, sizeof(evt));
    ev_i = 0; ev_cycle = 1;
    erst[0] = PTR(evt); erst[1] = 0; erst[2] = 256; erst[3] = 0;
    M(rt, 0x28) = 1;
    wr64(rt, 0x38, PTR(evt));
    wr64(rt, 0x30, PTR(erst));
    if (pd->vendor == 0x8086) {                          /* 7/8/9-series: move shared ports to xHCI */
        uint32_t m3 = pci_read(pd, 0xDC), m2 = pci_read(pd, 0xD4);
        if (m3 && m3 != 0xFFFFFFFF) pci_write(pd, 0xD8, m3);
        if (m2 && m2 != 0xFFFFFFFF) pci_write(pd, 0xD0, m2);
    }
    M(op, 0) = 1;
    if (!wait_bits(op, 4, 1, 0, 1000)) return 0;
    int ports = p1 >> 24;
    for (int p = 0; p < ports; p++) {
        int reg = 0x400 + 16 * p;
        if (!(M(op, reg) & 1u << 9)) M(op, reg) = 1u << 9;
    }
    ms(150);
    for (int p = 0; p < ports; p++) {
        int reg = 0x400 + 16 * p;
        uint32_t v = M(op, reg);
        if (!(v & 1)) continue;
        if (!(v & 2)) {                                  /* USB 2 ports need a reset */
            M(op, reg) = (v & 0x0E00C3E0) | 1u << 4;
            if (!wait_bits(op, reg, 1u << 21, 1u << 21, 5000)) continue;
            ms(20);
        }
        v = M(op, reg);
        M(op, reg) = (v & 0x0E00C3E0) | (v & 0x00FE0000);   /* clear change bits */
        if (v & 2) enumerate(p + 1, 0, v >> 10 & 15, 0, 0, 0);
    }
    return 1;
}

void xhci_init(void) {
    pci_scan();
    for (int i = 0; i < pci_count && !up; i++)           /* one controller: the first that starts */
        if (pci_dev[i].cls == 0x0C && pci_dev[i].sub == 3 && pci_dev[i].prog == 0x30) up = start(&pci_dev[i]);
}
/* adds what was found to the status line written by the EHCI driver */
void xhci_status(void) {
    if (!up) return;
    scopy(usb_status, "USB3: keyboards ", 64); saddn(usb_status, nkbd, 64);
    sadd(usb_status, ", mice ", 64); saddn(usb_status, nmouse, 64);
}
void xhci_poll(void) {
    if (!up) return;
    Trb e;
    while (next_event(&e)) if ((e.ctl >> 10 & 63) == 32) hid_event(&e);
    for (int i = 0; i < nhid; i++) if (!hids[i].dead && hids[i].kind == 1) usb_hid_repeat(&hids[i].keys);
}
