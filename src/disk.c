/* Saves the RAM filesystem to the primary ATA master (PIO, LBA28).
   For safety it only writes to a disk that is blank or already holds Orama OS data. */
#include "os.h"
#include "io.h"
#include "pci.h"
#include "nvme.h"
int ahci_init(void), ahci_read(int, uint32_t, void *), ahci_write(int, uint32_t, const void *), ahci_flush(int);

#define MAGIC "MINIOSFS3"
#define SECTORS ((int)((sizeof(File) * MAX_FILES + 511) / 512))

static int ata_wait(int drq) {
    for (int i = 0; i < 1000000; i++) {
        uint8_t s = inb(0x1F7);
        if (s == 0 || s == 0xFF) return 0;      /* no drive */
        if (s & 0x80) continue;
        if (s & 0x21) return 0;
        if (!drq || (s & 8)) return 1;
    }
    return 0;
}
static int ata_start(uint32_t lba, int cmd) {
    outb(0x1F6, 0xE0 | ((lba >> 24) & 15));
    if (!ata_wait(0)) return 0;
    outb(0x1F2, 1); outb(0x1F3, lba); outb(0x1F4, lba >> 8); outb(0x1F5, lba >> 16);
    outb(0x1F7, cmd);
    for (int i = 0; i < 4; i++) inb(0x3F6);
    return ata_wait(1);
}
static int rd(uint32_t lba, void *buf) {
    if (!ata_start(lba, 0x20)) return 0;
    uint16_t *p = buf;
    for (int i = 0; i < 256; i++) p[i] = inw(0x1F0);
    return 1;
}
static int wr(uint32_t lba, const void *buf) {
    if (!ata_start(lba, 0x30)) return 0;
    const uint16_t *p = buf;
    for (int i = 0; i < 256; i++) outw(0x1F0, p[i]);
    outb(0x1F7, 0xE7);
    return ata_wait(0);
}

static uint8_t sec[512];

/* device 0 is the legacy IDE master, then the AHCI SATA disks, then NVMe */
static int nsata;
static int count(void) { nsata = ahci_init(); return 1 + nsata + nvme_init(); }
static int rd_dev(int d, uint32_t lba, void *b) { return !d ? rd(lba, b) : d <= nsata ? ahci_read(d - 1, lba, b) : nvme_read(d - 1 - nsata, lba, b); }
static int wr_dev(int d, uint32_t lba, const void *b) { return !d ? wr(lba, b) : d <= nsata ? ahci_write(d - 1, lba, b) : nvme_write(d - 1 - nsata, lba, b); }
static const char *kind(int d) { return !d ? "the IDE disk" : d <= nsata ? "a SATA disk" : "an NVMe disk"; }
static int owned(int d) { return rd_dev(d, 0, sec) && !strncmp((char *)sec, MAGIC, 10); }
/* "blank" means the whole first megabyte is zero: a disk with any partition table
   or filesystem signature is left alone */
static int blank(int d) {
    for (uint32_t l = 0; l < 2048; l++) {
        if (!rd_dev(d, l, sec)) return 0;
        for (int i = 0; i < 512; i++) if (sec[i]) return 0;
    }
    return 1;
}

int disk_load(void) {
    int n = count();
    for (int d = 0; d < n; d++) {
        if (!owned(d)) continue;
        uint8_t *p = (uint8_t *)files;
        int total = sizeof(File) * MAX_FILES;
        for (int i = 0; i < SECTORS; i++, total -= 512) {
            if (!rd_dev(d, i + 1, sec)) { fs_init(); return 0; }
            memcpy(p + i * 512, sec, total < 512 ? total : 512);
        }
        scopy(disk_status, "Orama OS data on ", 64); sadd(disk_status, kind(d), 64);
        return 1;
    }
    scopy(disk_status, n > 1 ? "disk found, holds no Orama OS data" : "no Orama OS data found", 64);
    return 0;
}

/* 1 = saved, 0 = no disk or write error, -1 = only disks with other data */
int disk_save(void) {
    int n = count(), target = -1, busy = 0;
    for (int d = 0; d < n && target < 0; d++) if (owned(d)) target = d;
    for (int d = 0; d < n && target < 0; d++) {
        if (!rd_dev(d, 0, sec)) continue;
        if (blank(d)) target = d; else busy = 1;
    }
    if (target < 0) { scopy(disk_status, busy ? "disks hold other data: not touched" : "no usable disk", 64); return busy ? -1 : 0; }
    const uint8_t *p = (const uint8_t *)files;
    int total = sizeof(File) * MAX_FILES;
    for (int i = 0; i < SECTORS; i++, total -= 512) {
        memset(sec, 0, 512);
        memcpy(sec, p + i * 512, total < 512 ? total : 512);
        if (!wr_dev(target, i + 1, sec)) return 0;
    }
    memset(sec, 0, 512);
    memcpy(sec, MAGIC, 10);
    if (!wr_dev(target, 0, sec)) return 0;
    if (target > nsata) nvme_flush(target - 1 - nsata);
    else if (target) ahci_flush(target - 1);
    scopy(disk_status, "saved to ", 64); sadd(disk_status, kind(target), 64);
    return 1;
}
