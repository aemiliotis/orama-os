/* PS/2 keyboard and mouse */
#include "os.h"
#include "io.h"

static const char plain[58] = "\0\x1b" "1234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
static const char shifted[58] = "\0\x1b" "!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";

static volatile int q[64], qh, qt;
static int shift, ctrl, alt, caps, ext;

static void push(int k) { int n = (qh + 1) % 64; if (n != qt) { q[qh] = k; qh = n; } }
int kbd_get(void) { if (qh == qt) return 0; int k = q[qt]; qt = (qt + 1) % 64; return k; }

void kbd_scancode(uint8_t sc) {
    if (sc == 0xE0) { ext = 1; return; }
    int e = ext, up = sc & 0x80, c = sc & 0x7F;
    ext = 0;
    if (c == 0x2A || c == 0x36) { if (!e) shift = !up; return; }
    if (c == 0x1D) { ctrl = !up; return; }
    if (c == 0x38) { alt = !up; return; }
    if (up) return;
    if (c == 0x3A) { caps = !caps; return; }
    if (c == 0x3B) { push(K_F1); return; }
    static const struct { uint8_t sc; int k; } nav[] = {
        {0x48, K_UP}, {0x50, K_DOWN}, {0x4B, K_LEFT}, {0x4D, K_RIGHT}, {0x47, K_HOME},
        {0x4F, K_END}, {0x53, K_DEL}, {0x49, K_PGUP}, {0x51, K_PGDN} };
    for (int i = 0; i < 9; i++) if (nav[i].sc == c) { push(nav[i].k); return; }
    if (c >= 58) return;
    if (alt && c == 0x0F) { push(K_ALTTAB); return; }
    int k = shift ? shifted[c] : plain[c];
    if (caps && ((k | 32) >= 'a' && (k | 32) <= 'z')) k ^= 32;
    if (ctrl && (k | 32) >= 'a' && (k | 32) <= 'z') k = CTRL(k | 32);
    if (k) push(k);
}

static volatile int mx = SCR_W / 2, my = SCR_H / 2, mb;
static uint8_t pkt[3];
static int pn;

static void wait_in(void) { for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 2)) return; }
static void wait_out(void) { for (int i = 0; i < 100000; i++) if (inb(0x64) & 1) return; }
static void mouse_cmd(uint8_t c) {
    wait_in(); outb(0x64, 0xD4); wait_in(); outb(0x60, c);
    wait_out(); inb(0x60);
}
void mouse_init(void) {
    wait_in(); outb(0x64, 0xA8);
    wait_in(); outb(0x64, 0x20); wait_out();
    uint8_t s = (inb(0x60) | 2) & ~0x20;
    wait_in(); outb(0x64, 0x60); wait_in(); outb(0x60, s);
    mouse_cmd(0xF6);
    mouse_cmd(0xF4);
}
void mouse_byte(uint8_t b) {
    if (pn == 0 && !(b & 8)) return;            /* resynchronise */
    pkt[pn++] = b;
    if (pn < 3) return;
    pn = 0;
    if (pkt[0] & 0xC0) return;                  /* overflow */
    int x = mx + pkt[1] - ((pkt[0] & 0x10) ? 256 : 0);
    int y = my - (pkt[2] - ((pkt[0] & 0x20) ? 256 : 0));
    mx = x < 0 ? 0 : x >= SCR_W ? SCR_W - 1 : x;
    my = y < 0 ? 0 : y >= SCR_H ? SCR_H - 1 : y;
    mb = pkt[0] & 7;
}
void mouse_move(int dx, int dy, int buttons) {
    int x = mx + dx, y = my + dy;
    mx = x < 0 ? 0 : x >= SCR_W ? SCR_W - 1 : x;
    my = y < 0 ? 0 : y >= SCR_H ? SCR_H - 1 : y;
    mb = buttons;
}
void mouse_state(int *x, int *y, int *b) { *x = mx; *y = my; *b = mb; }
