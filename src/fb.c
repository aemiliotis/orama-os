#include "os.h"
#include "font.h"

static uint32_t back[SCR_W * SCR_H];
static uint8_t *front;
static int pitch, bpp, off_x, off_y;
static int cx0, cy0, cx1 = SCR_W, cy1 = SCR_H;

void fb_init(void *addr, int w, int h, int p, int b) {
    front = addr; pitch = p; bpp = b;
    off_x = (w - SCR_W) / 2; off_y = (h - SCR_H) / 2;   /* centre on larger modes */
}
uint32_t fb_peek(int x, int y) { return back[y * SCR_W + x]; }
void fb_noclip(void) { cx0 = cy0 = 0; cx1 = SCR_W; cy1 = SCR_H; }
void fb_clip(int x, int y, int w, int h) {
    fb_noclip();
    if (x > 0) cx0 = x;
    if (y > 0) cy0 = y;
    if (x + w < SCR_W) cx1 = x + w;
    if (y + h < SCR_H) cy1 = y + h;
}
void fb_pixel(int x, int y, uint32_t c) {
    if (x >= cx0 && x < cx1 && y >= cy0 && y < cy1) back[y * SCR_W + x] = c;
}
void fb_rect(int x, int y, int w, int h, uint32_t c) {
    int x1 = x + w < cx1 ? x + w : cx1, y1 = y + h < cy1 ? y + h : cy1;
    if (x < cx0) x = cx0;
    if (y < cy0) y = cy0;
    for (; y < y1; y++) for (int i = x; i < x1; i++) back[y * SCR_W + i] = c;
}
void fb_frame(int x, int y, int w, int h, uint32_t c) {
    fb_rect(x, y, w, 1, c); fb_rect(x, y + h - 1, w, 1, c);
    fb_rect(x, y, 1, h, c); fb_rect(x + w - 1, y, 1, h, c);
}
void fb_gradient(int x, int y, int w, int h, uint32_t a, uint32_t b) {
    for (int j = 0; j < h; j++) {
        uint32_t c = 0;
        for (int s = 0; s <= 16; s += 8) {
            int p = (a >> s) & 255, q = (b >> s) & 255;
            c |= (uint32_t)(p + (q - p) * j / h) << s;
        }
        fb_rect(x, y + j, w, 1, c);
    }
}
void fb_char(int x, int y, char ch, uint32_t c, int s) {
    static const uint8_t tall[12] = { 0, 0, 1, 2, 2, 3, 4, 4, 5, 6, 6, 7 };
    unsigned char u = ch;
    if (u >= 128) return;
    for (int r = 0; r < (s == 1 ? 12 : 8); r++)
        for (int k = 0; k < 8; k++)
            if (font8x8[u][s == 1 ? tall[r] : r] & (0x80 >> k)) fb_rect(x + k * s, y + (s == 1 ? r - 2 : r * s), s, s, c);
}
static void blend(int x, int y, uint32_t c, int a) {
    if (x < cx0 || x >= cx1 || y < cy0 || y >= cy1) return;
    uint32_t *d = &back[y * SCR_W + x], o = *d;
    uint32_t rb = ((c & 0xFF00FF) * a + (o & 0xFF00FF) * (256 - a)) >> 8;
    uint32_t g = ((c & 0x00FF00) * a + (o & 0x00FF00) * (256 - a)) >> 8;
    *d = (rb & 0xFF00FF) | (g & 0x00FF00);
}
/* rounded rectangle with anti-aliased corners; alpha 0..256 */
void fb_round(int x, int y, int w, int h, int r, uint32_t c, int alpha) {
    for (int j = 0; j < h; j++) {
        int dy = j < r ? r - j : j >= h - r ? j - (h - r) + 1 : 0;
        if (!dy && alpha >= 256) { fb_rect(x, y + j, w, 1, c); continue; }
        for (int i = 0; i < w; i++) {
            int dx = i < r ? r - i : i >= w - r ? i - (w - r) + 1 : 0, cov = 4;
            if (dx && dy) {                       /* 2x2 samples, coordinates doubled */
                cov = 0;
                for (int s = 0; s < 4; s++) {
                    int px = 2 * dx - 1 - (s & 1), py = 2 * dy - 1 - (s >> 1);
                    cov += px * px + py * py <= 4 * r * r;
                }
            }
            if (cov) blend(x + i, y + j, c, alpha * cov / 4);
        }
    }
}
void fb_logo(int x, int y, const Logo *l, uint32_t c, int alpha) {
    for (int j = 0; j < l->h; j++)
        for (int i = 0; i < l->w; i++) {
            int v = l->a[j * l->w + i];
            if (v) blend(x + i, y + j, c, (v + (v >> 7)) * alpha >> 8);
        }
}
void fb_text_big(int x, int y, const char *s, uint32_t c, int scale) {
    for (; *s; s++, x += 8 * scale) fb_char(x, y, *s, c, scale);
}
void fb_text(int x, int y, const char *s, uint32_t c) { fb_text_big(x, y, s, c, 1); }

/* copy the backbuffer to the screen, compositing the mouse cursor on top */
void fb_present(int mx, int my) {
    static const char *cur[] = { "X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X",
                                 "X......X", "X....XXXX", "X..X.X", "X.X  X.X", "XX   X.X", "      XX" };
    static uint32_t under[13][10];
    fb_noclip();
    for (int r = 0; r < 13; r++) for (int k = 0; k < 10; k++)
        if (mx + k < SCR_W && my + r < SCR_H) under[r][k] = back[(my + r) * SCR_W + mx + k];
    for (int r = 0; r < 13; r++) for (int k = 0; cur[r][k]; k++)
        if (cur[r][k] != ' ') fb_pixel(mx + k, my + r, cur[r][k] == 'X' ? 0 : 0xFFFFFF);
    for (int y = 0; y < SCR_H; y++) {
        uint8_t *d = front + (y + off_y) * pitch + off_x * (bpp / 8);
        uint32_t *s = back + y * SCR_W;
        if (bpp == 32) { uint32_t *d32 = (uint32_t *)d; for (int x = 0; x < SCR_W; x++) d32[x] = s[x]; }
        else for (int x = 0; x < SCR_W; x++) { *d++ = s[x]; *d++ = s[x] >> 8; *d++ = s[x] >> 16; }
    }
    for (int r = 0; r < 13; r++) for (int k = 0; k < 10; k++)
        if (mx + k < SCR_W && my + r < SCR_H) back[(my + r) * SCR_W + mx + k] = under[r][k];
}
