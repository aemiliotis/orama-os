/* USB 2.0 (EHCI): hubs, and boot-protocol HID keyboards and mice, polled.
   Devices are found at start-up; hot plugging is not handled. */
#include "os.h"
#include "pci.h"
#include "usbhid.h"

#ifdef HOST_TEST
uint32_t ehci_rd(volatile uint8_t *base, int off); void ehci_wr(volatile uint8_t *base, int off, uint32_t v);
#define RD(o) ehci_rd(hc->op, o)
#define WR(o, v) ehci_wr(hc->op, o, v)
#else
#define RD(o) (*(volatile uint32_t *)(hc->op + (o)))
#define WR(o, v) (*(volatile uint32_t *)(hc->op + (o)) = (uint32_t)(v))
#endif
#define PTR(p) ((uint32_t)(uintptr_t)(p))
#define BARRIER() __asm__ volatile("" : : : "memory")

/* sized for 64 bit capable controllers: the upper address words stay zero */
typedef struct { volatile uint32_t next, alt, token, buf[5], hi[5], pad[3]; } __attribute__((aligned(64))) Qtd;
typedef struct { volatile uint32_t link, chr, cap, cur, next, alt, token, buf[5], hi[5], pad[15]; } __attribute__((aligned(128))) Qh;

typedef struct { volatile uint8_t *op; uint32_t frames[1024] __attribute__((aligned(4096))); Qh *intr; int naddr; } Hc;
typedef struct { Hc *hc; int addr, speed, hub, port, mps; } Dev;          /* speed: 0 full, 1 low, 2 high */
typedef struct {
    Qh qh; Qtd td; uint8_t data[64] __attribute__((aligned(64)));
    int kind, toggle, len, dead;                                           /* kind: 1 keyboard, 2 mouse */
    HidKeys keys;
} Hid;

static Hc hcs[2];
static Hid hids[6];
static int nhc, nhid, nkbd, nmouse;
static Qh ctl_qh;
static Qtd ctl_td[3];
static uint8_t setup_pkt[8] __attribute__((aligned(32))), ctl_buf[512] __attribute__((aligned(4096)));

static void ms(int n) { while (n--) udelay(1000); }
static int wait_reg(Hc *hc, int reg, uint32_t mask, uint32_t want) {
    for (int i = 0; i < 1000; i++) { if ((RD(reg) & mask) == want) return 1; udelay(100); }
    return 0;
}

static void qtd(Qtd *t, int pid, int toggle, void *buf, int len, Qtd *next, Qtd *alt) {
    memset(t, 0, sizeof(*t));
    t->next = next ? PTR(next) : 1;
    t->alt = alt ? PTR(alt) : 1;
    t->token = (uint32_t)toggle << 31 | len << 16 | 3 << 10 | pid << 8 | 0x80;
    t->buf[0] = PTR(buf);
    for (int i = 1; i < 5; i++) t->buf[i] = (PTR(buf) & ~0xFFFu) + i * 4096;
}
static void qh_setup(Qh *q, const Dev *d, int ep, int mps) {
    memset(q, 0, sizeof(*q));
    q->chr = d->addr | ep << 8 | d->speed << 12 | mps << 16;
    q->cap = 1u << 30;
    if (d->speed != 2) q->cap |= d->hub << 16 | d->port << 23;              /* split transactions */
    q->next = q->alt = 1;
}

/* one control transfer; returns bytes received, or -1 */
static int control(Dev *d, int type, int req, int value, int index, int len) {
    Hc *hc = d->hc;
    uint8_t s[8] = { type, req, value, value >> 8, index, index >> 8, len, len >> 8 };
    memcpy(setup_pkt, s, 8);
    int in = type & 0x80;
    Qtd *data = &ctl_td[1], *status = &ctl_td[2];
    qtd(&ctl_td[0], 2, 0, setup_pkt, 8, len ? data : status, 0);
    if (len) qtd(data, in ? 1 : 0, 1, ctl_buf, len, status, status);
    qtd(status, len && in ? 0 : 1, 1, ctl_buf, 0, 0, 0);
    qh_setup(&ctl_qh, d, 0, d->mps);
    ctl_qh.chr |= 1 << 14 | 1 << 15 | (d->speed != 2 ? 1 << 27 : 0);
    ctl_qh.link = PTR(&ctl_qh) | 2;
    ctl_qh.next = PTR(&ctl_td[0]);
    BARRIER();
    WR(0x18, PTR(&ctl_qh));
    WR(0x00, RD(0x00) | 0x20);
    int ok = 0;
    for (int i = 0; i < 5000; i++) {
        if ((ctl_td[0].token | (len ? data->token : 0) | status->token) & 0x40) break;    /* stalled */
        if (!(status->token & 0x80)) { ok = 1; break; }
        udelay(100);
    }
    WR(0x00, RD(0x00) & ~0x20u);
    wait_reg(hc, 0x04, 0x8000, 0);
    if (!ok) return -1;
    return len ? len - (int)(data->token >> 16 & 0x7FFF) : 0;
}

static void arm(Hid *h) {
    qtd(&h->td, 1, h->toggle, h->data, h->len, 0, 0);
    BARRIER();
    h->qh.token = 0;
    h->qh.alt = 1;
    h->qh.next = PTR(&h->td);
}
static void add_hid(Dev *d, int kind, int ep, int mps) {
    Hc *hc = d->hc;
    if (nhid == 6) return;
    Hid *h = &hids[nhid++];
    memset(h, 0, sizeof(*h));
    h->kind = kind;
    h->len = mps > 8 ? 8 : mps;
    qh_setup(&h->qh, d, ep, mps);
    h->qh.chr |= 1 << 14;
    h->qh.cap |= 0x01;                                                     /* start in microframe 0 */
    if (d->speed != 2) h->qh.cap |= 0x1C << 8;                             /* complete in 2..4 */
    h->qh.link = hc->intr ? PTR(hc->intr) | 2 : 1;
    arm(h);
    WR(0x00, RD(0x00) & ~0x10u);
    wait_reg(hc, 0x04, 0x4000, 0);
    hc->intr = &h->qh;
    for (int i = 0; i < 1024; i++) hc->frames[i] = PTR(&h->qh) | 2;
    BARRIER();
    WR(0x00, RD(0x00) | 0x10);
    if (kind == 1) nkbd++; else nmouse++;
}

static void enumerate(Hc *hc, int speed, int hub, int port, int depth);

static void hub(Dev *d, int depth) {
    if (control(d, 0xA0, 6, 0x2900, 0, 8) < 3) return;
    int n = ctl_buf[2];
    if (n > 15) n = 15;
    for (int p = 1; p <= n; p++) control(d, 0x23, 3, 8, p, 0);             /* port power */
    ms(150);
    for (int p = 1; p <= n; p++) {
        if (control(d, 0xA3, 0, 0, p, 4) < 4 || !(ctl_buf[0] & 1)) continue;
        control(d, 0x23, 3, 4, p, 0);                                      /* reset */
        ms(60);
        if (control(d, 0xA3, 0, 0, p, 4) < 4) continue;
        int st = ctl_buf[0] | ctl_buf[1] << 8;
        control(d, 0x23, 1, 20, p, 0);
        ms(10);
        if (!(st & 2)) continue;                                           /* not enabled */
        int speed = (st & 0x400) ? 2 : (st & 0x200) ? 1 : 0;
        /* the nearest high speed hub translates for slower devices */
        int th = d->speed == 2 ? d->addr : d->hub, tp = d->speed == 2 ? p : d->port;
        enumerate(d->hc, speed, th, tp, depth + 1);
    }
}

static void enumerate(Hc *hc, int speed, int hub_addr, int port, int depth) {
    Dev d = { hc, 0, speed, hub_addr, port, speed == 2 ? 64 : 8 };
    if (depth > 3 || hc->naddr >= 100) return;
    if (control(&d, 0x80, 6, 0x0100, 0, 8) < 8) return;
    int cls = ctl_buf[4];
    if (ctl_buf[7]) d.mps = ctl_buf[7];
    int a = ++hc->naddr;
    if (control(&d, 0x00, 5, a, 0, 0) < 0) return;
    d.addr = a;
    ms(10);
    if (control(&d, 0x80, 6, 0x0200, 0, 9) < 9) return;
    int total = ctl_buf[2] | ctl_buf[3] << 8, config = ctl_buf[5];
    if (total > 512) total = 512;
    total = control(&d, 0x80, 6, 0x0200, 0, total);
    if (total < 9) return;
    static uint8_t cfg[512];
    memcpy(cfg, ctl_buf, total);
    if (control(&d, 0x00, 9, config, 0, 0) < 0) return;
    if (cls == 9) { hub(&d, depth); return; }
    int iface = 0, kind = 0;
    for (int i = 0; i + 2 <= total && cfg[i] >= 2 && i + cfg[i] <= total; i += cfg[i]) {
        if (cfg[i + 1] == 4 && cfg[i] >= 9) {
            iface = cfg[i + 2];
            kind = cfg[i + 5] == 3 && cfg[i + 6] == 1 && (cfg[i + 7] == 1 || cfg[i + 7] == 2) ? cfg[i + 7] : 0;
        } else if (cfg[i + 1] == 5 && cfg[i] >= 7 && kind && (cfg[i + 2] & 0x80) && (cfg[i + 3] & 3) == 3) {
            control(&d, 0x21, 0x0B, 0, iface, 0);                          /* boot protocol */
            control(&d, 0x21, 0x0A, 0, iface, 0);                          /* report only changes */
            add_hid(&d, kind, cfg[i + 2] & 15, (cfg[i + 4] | cfg[i + 5] << 8) & 0x7FF);
            kind = 0;
        }
    }
}

static void controller(PciDev *pd) {
    Hc *hc = &hcs[nhc];
    volatile uint8_t *cap = pci_mmio(pd, 0);
    if (!cap) return;
#ifdef HOST_TEST
    uint32_t hcs_params = ehci_rd(cap, 4), hcc = ehci_rd(cap, 8);
    hc->op = cap + (ehci_rd(cap, 0) & 0xFF);
#else
    uint32_t hcs_params = *(volatile uint32_t *)(cap + 4), hcc = *(volatile uint32_t *)(cap + 8);
    hc->op = cap + cap[0];
#endif
    int ext = hcc >> 8 & 0xFF;
    if (ext >= 0x40 && (pci_read(pd, ext) & 0xFF) == 1) {                  /* take over from the BIOS */
        pci_write(pd, ext, pci_read(pd, ext) | 1u << 24);
        for (int i = 0; i < 1000 && (pci_read(pd, ext) & 1u << 16); i++) ms(1);
        pci_write(pd, ext + 4, 0);                                         /* no more SMIs */
    }
    WR(0x00, RD(0x00) & ~1u);
    wait_reg(hc, 0x04, 0x1000, 0x1000);
    WR(0x00, 2);
    if (!wait_reg(hc, 0x00, 2, 0)) return;
    for (int i = 0; i < 1024; i++) hc->frames[i] = 1;
    hc->intr = 0; hc->naddr = 0;
    WR(0x10, 0); WR(0x08, 0); WR(0x14, PTR(hc->frames));
    WR(0x00, 0x00080001 | 0x10);
    WR(0x40, 1);                                                           /* all ports are ours */
    nhc++;
    int ports = hcs_params & 15;
    for (int p = 0; p < ports; p++) WR(0x44 + 4 * p, (RD(0x44 + 4 * p) & ~0x2Au) | 0x1000);
    ms(100);
    for (int p = 0; p < ports; p++) {
        int reg = 0x44 + 4 * p;
        uint32_t v = RD(reg) & ~0x2Au;
        if (!(v & 1) || (v >> 10 & 3) == 1) continue;                      /* empty, or low speed */
        WR(reg, (v & ~4u) | 0x100);
        ms(50);
        WR(reg, RD(reg) & ~0x12Au);
        wait_reg(hc, reg, 0x100, 0);
        ms(10);
        if (RD(reg) & 4) enumerate(hc, 2, 0, 0, 0);
    }
}

void usb_init(void) {
    pci_scan();
    for (int i = 0; i < pci_count && nhc < 2; i++)
        if (pci_dev[i].cls == 0x0C && pci_dev[i].sub == 3 && pci_dev[i].prog == 0x20) controller(&pci_dev[i]);
    if (!nhc) { scopy(usb_status, "USB: no USB 2/3 driver active", 64); return; }
    scopy(usb_status, "USB: keyboards ", 64); saddn(usb_status, nkbd, 64);
    sadd(usb_status, ", mice ", 64); saddn(usb_status, nmouse, 64);
}

/* ---------- reports ---------- */
/* HID usage 0x04.. to PS/2 set 1 scan codes; bit 8 marks an E0 prefix */
static const uint16_t codes[] = {
    0x1E,0x30,0x2E,0x20,0x12,0x21,0x22,0x23,0x17,0x24,0x25,0x26,0x32,0x31,0x18,0x19,0x10,0x13,0x1F,0x14,0x16,0x2F,0x11,0x2D,0x15,0x2C,
    0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B, 0x1C,0x01,0x0E,0x0F,0x39,0x0C,0x0D,0x1A,0x1B,0x2B,0x2B,0x27,0x28,0x29,0x33,0x34,0x35,
    0x3A,0x3B,0x3C,0x3D,0x3E,0x3F,0x40,0x41,0x42,0x43,0x44,0x57,0x58, 0,0,0, 0x152,0x147,0x149,0x153,0x14F,0x151,0x14D,0x14B,0x150,0x148 };
static void key_event(int usage, int up) {
    if (usage < 4 || usage - 4 >= (int)(sizeof(codes) / 2) || !codes[usage - 4]) return;
    int c = codes[usage - 4];
    if (c & 0x100) kbd_scancode(0xE0);
    kbd_scancode((c & 0x7F) | (up ? 0x80 : 0));
}
static int has(const uint8_t *r, int u) { for (int i = 2; i < 8; i++) if (r[i] == u) return 1; return 0; }
static void keyboard(HidKeys *h, const uint8_t *r) {
    static const uint8_t mod[8] = { 0x1D, 0x2A, 0x38, 0, 0x1D, 0x36, 0x38, 0 };
    if (r[2] == 1) return;                                                 /* too many keys */
    for (int b = 0; b < 8; b++)
        if (((r[0] ^ h->prev[0]) >> b & 1) && mod[b]) kbd_scancode(mod[b] | ((r[0] >> b & 1) ? 0 : 0x80));
    for (int i = 2; i < 8; i++) {
        if (h->prev[i] && !has(r, h->prev[i])) { key_event(h->prev[i], 1); if (h->held == h->prev[i]) h->held = 0; }
        if (r[i] && !has(h->prev, r[i])) { key_event(r[i], 0); h->held = r[i]; h->repeat_at = ticks + 50; }
    }
    memcpy(h->prev, r, 8);
}

void usb_hid_report(int kind, HidKeys *k, const uint8_t *r, int n) {
    if (kind == 1 && n >= 3) keyboard(k, r);
    else if (kind == 2 && n >= 3) mouse_move((int8_t)r[1], (int8_t)r[2], r[0] & 7);
}
void usb_hid_repeat(HidKeys *k) {
    if (k->held && ticks >= k->repeat_at) { key_event(k->held, 0); k->repeat_at = ticks + 4; }
}

void usb_poll(void) {
    for (int i = 0; i < nhid; i++) {
        Hid *h = &hids[i];
        if (h->dead) continue;
        usb_hid_repeat(&h->keys);
        uint32_t token = h->td.token;
        if (token & 0x80) continue;
        if (token & 0x40) { h->dead = 1; h->keys.held = 0; continue; }          /* unplugged or stalled */
        int n = h->len - (int)(token >> 16 & 0x7FFF);
        uint8_t r[8] = {0};
        if (n > 0) memcpy(r, h->data, n > 8 ? 8 : n);
        h->toggle ^= 1;
        arm(h);
        usb_hid_report(h->kind, &h->keys, r, n);
    }
}
