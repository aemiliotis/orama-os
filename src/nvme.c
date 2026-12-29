/* NVMe SSDs: polled, one 512-byte sector at a time, namespace 1 of each controller.
   Drives formatted with 4096-byte blocks are handled by read-modify-write. */
#include "os.h"
#include "pci.h"
#include "nvme.h"

#define PTR(p) ((uint32_t)(uintptr_t)(p))
#define BARRIER() __asm__ volatile("mfence" : : : "memory")
#define DEPTH 8
#define MAXD 2
typedef struct { uint32_t dw[16]; } Sqe;
typedef struct { volatile uint32_t dw[4]; } Cqe;
typedef struct {
    volatile uint8_t *bar;
    int stride, tail[2], head[2], phase[2], shift, dead;
} Ctl;
static Ctl ctl[MAXD];
static uint8_t sqmem[MAXD][2][4096] __attribute__((aligned(4096)));
static uint8_t cqmem[MAXD][2][4096] __attribute__((aligned(4096)));
static uint8_t page[4096] __attribute__((aligned(4096)));
static int ndisk;
#define R(c, o) (*(volatile uint32_t *)((c)->bar + (o)))

static int command(Ctl *c, int q, Sqe *e) {
    int n = c - ctl;
    if (c->dead) return 0;
    Sqe *slot = (Sqe *)sqmem[n][q] + c->tail[q];
    e->dw[0] |= (uint32_t)c->tail[q] << 16;
    *slot = *e;
    c->tail[q] = (c->tail[q] + 1) % DEPTH;
    BARRIER();
    R(c, 0x1000 + 2 * q * c->stride) = c->tail[q];
    Cqe *done = (Cqe *)cqmem[n][q] + c->head[q];
    for (int i = 0; i < 500000; i++) {
        if ((int)(done->dw[3] >> 16 & 1) == c->phase[q]) {
            int status = done->dw[3] >> 17;
            if (++c->head[q] == DEPTH) { c->head[q] = 0; c->phase[q] ^= 1; }
            R(c, 0x1000 + (2 * q + 1) * c->stride) = c->head[q];
            return !status;
        }
        udelay(10);
    }
    c->dead = 1;                                         /* a late answer would corrupt memory use */
    R(c, 0x14) = 0;
    return 0;
}
static int wait_ready(Ctl *c, int want) {
    for (int i = 0; i < 50000; i++) { if ((int)(R(c, 0x1C) & 1) == want) return 1; udelay(100); }
    return 0;
}
static int start(Ctl *c, PciDev *d) {
    int n = c - ctl;
    if (!(c->bar = pci_mmio(d, 0))) return 0;
    c->stride = 4 << (R(c, 4) & 15);
    if (0x1000 + 4 * c->stride > 0x10000) return 0;
    R(c, 0x14) = 0;
    if (!wait_ready(c, 0)) return 0;
    memset(sqmem[n], 0, sizeof(sqmem[n])); memset(cqmem[n], 0, sizeof(cqmem[n]));
    c->tail[0] = c->tail[1] = c->head[0] = c->head[1] = 0;
    c->phase[0] = c->phase[1] = 1;
    c->dead = 0;
    R(c, 0x24) = (DEPTH - 1) << 16 | (DEPTH - 1);
    R(c, 0x28) = PTR(sqmem[n][0]); R(c, 0x2C) = 0;
    R(c, 0x30) = PTR(cqmem[n][0]); R(c, 0x34) = 0;
    R(c, 0x14) = 4u << 20 | 6u << 16 | 1;
    if (!wait_ready(c, 1)) return 0;
    Sqe e = {{0}};
    e.dw[0] = 0x06; e.dw[1] = 1; e.dw[6] = PTR(page);    /* identify namespace 1 */
    if (!command(c, 0, &e)) return 0;
    if (!*(uint32_t *)page && !*(uint32_t *)(page + 4)) return 0;
    int fmt = page[26] & 15;
    c->shift = page[128 + 4 * fmt + 2];
    if ((c->shift != 9 && c->shift != 12) || *(uint16_t *)(page + 128 + 4 * fmt)) return 0;   /* no metadata formats */
    e = (Sqe){{0}}; e.dw[0] = 0x05; e.dw[6] = PTR(cqmem[n][1]); e.dw[10] = (DEPTH - 1) << 16 | 1; e.dw[11] = 1;
    if (!command(c, 0, &e)) return 0;
    e = (Sqe){{0}}; e.dw[0] = 0x01; e.dw[6] = PTR(sqmem[n][1]); e.dw[10] = (DEPTH - 1) << 16 | 1; e.dw[11] = 1 << 16 | 1;
    return command(c, 0, &e);
}
int nvme_init(void) {
    static int done;
    if (done) return ndisk;
    done = 1;
    pci_scan();
    for (int i = 0; i < pci_count && ndisk < MAXD; i++)
        if (pci_dev[i].cls == 1 && pci_dev[i].sub == 8 && start(&ctl[ndisk], &pci_dev[i])) ndisk++;
    return ndisk;
}
/* op: 1 write, 2 read */
static int block(Ctl *c, int op, uint32_t lba) {
    Sqe e = {{0}};
    e.dw[0] = op; e.dw[1] = 1; e.dw[6] = PTR(page); e.dw[10] = lba;
    return command(c, 1, &e);
}
int nvme_read(int n, uint32_t lba, void *buf) {
    Ctl *c = &ctl[n];
    int s = c->shift - 9;
    if (!block(c, 2, lba >> s)) return 0;
    memcpy(buf, page + (lba & ((1 << s) - 1)) * 512, 512);
    return 1;
}
int nvme_write(int n, uint32_t lba, const void *buf) {
    Ctl *c = &ctl[n];
    int s = c->shift - 9;
    if (s && !block(c, 2, lba >> s)) return 0;
    memcpy(page + (lba & ((1 << s) - 1)) * 512, buf, 512);
    return block(c, 1, lba >> s);
}
int nvme_flush(int n) { Sqe e = {{0}}; e.dw[1] = 1; return command(&ctl[n], 1, &e); }
