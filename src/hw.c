/* Kernel entry, interrupts, timer, clock, power */
#include "os.h"
#include "tact.h"
#include "io.h"
#include "net.h"
#include "tls.h"
#include "wlan.h"
void hda_init(void), hda_tone(int), usb_init(void), usb_poll(void);
#include "xhci.h"

volatile uint32_t ticks;
uint32_t mem_kb;

extern void gdt_flush(void), irq0_stub(void), irq1_stub(void), irq12_stub(void),
            irq_master_stub(void), irq_slave_stub(void), fault_stub(void);

void timer_irq(void) { ticks++; outb(0x20, 0x20); }
static u32 cycles(void) { u32 a, d; __asm__ volatile("rdtsc" : "=a"(a), "=d"(d)); return a; }
void keyboard_irq(void) { rng_stir(cycles()); kbd_scancode(inb(0x60)); outb(0x20, 0x20); }
void mouse_irq(void) { rng_stir(cycles()); if (inb(0x64) & 0x20) mouse_byte(inb(0x60)); outb(0xA0, 0x20); outb(0x20, 0x20); }
void irq_master(void) { outb(0x20, 0x20); }
void irq_slave(void) { outb(0xA0, 0x20); outb(0x20, 0x20); }
void kernel_fault(void) {
    fb_noclip();
    fb_rect(0, 0, SCR_W, SCR_H, 0x7F1D1D);
    fb_text_big(60, 240, "Kernel fault", 0xFFFFFF, 3);
    fb_text(60, 290, "A CPU exception occurred. Please restart the machine.", 0xFFFFFF);
    fb_present(SCR_W - 1, SCR_H - 1);
}

static struct { uint16_t lo, sel; uint8_t zero, flags; uint16_t hi; } __attribute__((packed)) idt[256];
static struct { uint16_t limit; uint32_t base; } __attribute__((packed)) idtp;

static void gate(int n, void (*f)(void)) {
    uint32_t a = (uint32_t)f;
    idt[n].lo = a; idt[n].hi = a >> 16; idt[n].sel = 8; idt[n].flags = 0x8E;
}

static void interrupts_init(void) {
    for (int i = 0; i < 256; i++) gate(i, i < 32 ? fault_stub : irq_master_stub);
    for (int i = 40; i < 48; i++) gate(i, irq_slave_stub);
    gate(32, irq0_stub); gate(33, irq1_stub); gate(44, irq12_stub);
    idtp.limit = sizeof(idt) - 1; idtp.base = (uint32_t)idt;
    __asm__ volatile("lidt %0" : : "m"(idtp));
    outb(0x20, 0x11); outb(0xA0, 0x11); outb(0x21, 0x20); outb(0xA1, 0x28);
    outb(0x21, 4); outb(0xA1, 2); outb(0x21, 1); outb(0xA1, 1);
    outb(0x21, 0xF8); outb(0xA1, 0xEF);         /* timer, keyboard, cascade, mouse */
    outb(0x43, 0x36); outb(0x40, 11932 & 255); outb(0x40, 11932 >> 8);
}

static int cmos(int r) { outb(0x70, r); return inb(0x71); }
void rtc_read(DateTime *t) {
    for (int i = 0; i < 100000 && (cmos(0x0A) & 0x80); i++);
    int v[6] = { cmos(0), cmos(2), cmos(4), cmos(7), cmos(8), cmos(9) };
    int mode = cmos(0x0B), pm = v[2] & 0x80;
    v[2] &= 0x7F;
    if (!(mode & 4)) for (int i = 0; i < 6; i++) v[i] = (v[i] >> 4) * 10 + (v[i] & 15);
    if (!(mode & 2)) v[2] = v[2] % 12 + (pm ? 12 : 0);
    *t = (DateTime){ v[0], v[1], v[2], v[3], v[4], 2000 + v[5] };
}

static uint32_t tone_end;
void tone(int hz) {
    hda_tone(hz);
    if (!hz) { outb(0x61, inb(0x61) & ~3); return; }
    uint32_t div = 1193180 / hz;
    outb(0x43, 0xB6); outb(0x42, div); outb(0x42, div >> 8);
    outb(0x61, inb(0x61) | 3);
    tone_end = ticks + 18;
}
void beep(void) { tone(880); }
void sound_poll(void) { if (tone_end && ticks >= tone_end) { tone(0); tone_end = 0; } }
void reboot(void) { for (int i = 0; i < 100000 && (inb(0x64) & 2); i++); outb(0x64, 0xFE); }
void poweroff(void) { outw(0x604, 0x2000); outw(0xB004, 0x2000); outw(0x4004, 0x3400); gui_toast("Power off unsupported here"); }

/* startup log: if a real machine hangs, the last line on screen names the step */
static void stage(const char *s) {
    static int y = 200;
    fb_noclip();
    if (y == 200) {
        fb_rect(0, 0, SCR_W, SCR_H, 0x000000);
        fb_logo((SCR_W - logo_big.w) / 2, 40, &logo_big, 0xFFFFFF, 256);
        const char *t = OS_VERSION " starting";
        fb_text_big((SCR_W - (int)strlen(t) * 16) / 2, y, t, 0xFFFFFF, 2); y += 40;
    }
    fb_text(40, y, s, 0xA7F3D0);
    y += 20;
    fb_present(SCR_W - 1, SCR_H - 1);
}
/* used when there is no usable framebuffer: legacy text mode, if the machine has it */
static void stop(const char *s) {
    volatile uint16_t *vga = (volatile uint16_t *)0xB8000;
    for (int i = 0; s[i]; i++) vga[i] = 0x4F00 | (uint8_t)s[i];
    for (;;) __asm__ volatile("cli; hlt");
}

/* the largest stretch of free RAM below 4 GB that holds neither the kernel, the boot data nor the model */
extern char _end[];
static uint32_t free_memory(uint32_t info, const uint8_t *mmap, uint32_t mod_a, uint32_t mod_b, uint32_t *size) {
    uint32_t best = 0, best_len = 0;
    uint32_t block[3][2] = { { 0, (uint32_t)(uintptr_t)_end }, { info, info + *(uint32_t *)(uintptr_t)info }, { mod_a, mod_b } };
    uint32_t len = *(const uint32_t *)(mmap + 4), step = *(const uint32_t *)(mmap + 8);
    for (uint32_t off = 16; step && off + step <= len; off += step) {
        const uint32_t *e = (const uint32_t *)(mmap + off);
        uint64_t a = e[0] | (uint64_t)e[1] << 32, b = a + (e[2] | (uint64_t)e[3] << 32);
        if (e[4] != 1 || a >= 0xFFF00000u) continue;
        if (b > 0xFFF00000u) b = 0xFFF00000u;
        uint32_t lo = a, hi = b;
        while (lo < hi) {                                   /* walk the gaps between blocks */
            uint32_t stop = hi;
            int inside = 0;
            for (int i = 0; i < 3; i++) {
                if (lo >= block[i][0] && lo < block[i][1]) { lo = block[i][1]; inside = 1; }
                else if (block[i][0] > lo && block[i][0] < stop) stop = block[i][0];
            }
            if (inside) continue;
            if (stop - lo > best_len) { best = lo; best_len = stop - lo; }
            lo = stop;
        }
    }
    *size = best_len;
    return best;
}

/* lets the desktop, input and network run while the model is computing (about 30 times a second) */
static void pump(void) {
    static uint32_t last;
    if (ticks - last < 3) return;
    last = ticks;
    usb_poll(); xhci_poll(); wifi_poll(); net_poll(); sound_poll(); gui_step();
}

void kmain(uint32_t magic, uint32_t info) {
    if (magic != 0x36D76289) stop("Orama OS: not started by a Multiboot2 loader");
    uint32_t end = info + *(uint32_t *)info;
    int nousb = 0;
    uint32_t mod_a = 0, mod_b = 0;
    const uint8_t *mmap = 0;
    static char cmdline[256];
    void *fb = 0; int w = 0, h = 0, pitch = 0, bpp = 0;
    for (uint32_t p = info + 8; p < end; ) {
        uint32_t *tag = (uint32_t *)p;
        if (tag[0] == 0) break;
        if (tag[0] == 1) { scopy(cmdline, (char *)(p + 8), sizeof(cmdline)); nousb = contains(cmdline, "nousb") != 0; }
        if (tag[0] == 3) { mod_a = tag[2]; mod_b = tag[3]; }
        if (tag[0] == 6) mmap = (const uint8_t *)(uintptr_t)p;
        if (tag[0] == 4) mem_kb = tag[3] + 1024;
        if (tag[0] == 8) {
            if (tag[3]) stop("Orama OS: framebuffer is above 4 GB, unsupported");
            fb = (void *)tag[2]; pitch = tag[4]; w = tag[5]; h = tag[6];
            bpp = *(uint8_t *)(p + 28);
        }
        p += (tag[1] + 7) & ~7u;
    }
    if (mmap) {                                             /* all RAM, also above 4 GB and past holes */
        uint32_t len = *(const uint32_t *)(mmap + 4), step = *(const uint32_t *)(mmap + 8);
        uint64_t total = 0;
        for (uint32_t off = 16; step && off + step <= len; off += step) {
            const uint32_t *e = (const uint32_t *)(mmap + off);
            if (e[4] == 1) total += e[2] | (uint64_t)e[3] << 32;
        }
        mem_kb = total >> 10;
    }
    if (!fb) stop("Orama OS: the boot loader set no graphics mode");
    if (w < SCR_W || h < SCR_H || (bpp != 32 && bpp != 24)) {
        for (int i = 0; i < pitch * h; i++) ((uint8_t *)fb)[i] = (i & 3) == 2 ? 0xC0 : 0;   /* red screen */
        stop("Orama OS: needs at least 800x600 in 24 or 32 bit colour");
    }

    fb_init(fb, w, h, pitch, bpp);
    stage("1. display ok, setting up interrupts");
    gdt_flush();
    interrupts_init();
    stage("2. mouse and keyboard");
    mouse_init();
    stage("3. files and disk");
    fs_init();
    int loaded = disk_load();
    stage("4. enabling interrupts");
    __asm__ volatile("sti");
    for (volatile uint32_t i = 0; i < 200000000 && ticks < 2; i++);
    stage(ticks ? "5. random numbers" : "5. random numbers (warning: timer is not running)");
    rng_init();
    stage("   audio");
    hda_init();
    if (!nousb) { stage("   usb (choose the no-USB menu entry if it stops here)"); xhci_init(); usb_init(); xhci_status(); }
    stage("6. network");
    net_start();
    stage("7. desktop");
    gui_init();
    if (mod_a && mmap) {
        uint32_t size, at = free_memory(info, mmap, mod_a, mod_b, &size);
        tact_set_yield(pump);
        ai_init((const void *)(uintptr_t)mod_a, mod_b - mod_a, (void *)(uintptr_t)at, size);
    }
    if (loaded) gui_toast("Files restored from disk");
    for (;;) { usb_poll(); xhci_poll(); wifi_poll(); net_poll(); sound_poll(); gui_step(); ai_work(); __asm__ volatile("hlt"); } /* always hlt: timer IRQ wakes; AI advances without freezing */
}
