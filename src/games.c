/* Snake, Minesweeper, 2048 */
#include "os.h"

/* ---------- snake ---------- */
#define GW 30
#define GH 20
static int sx[GW * GH], sy[GW * GH], slen, dir, ndir, fx, fy, dead, paused, best;
static uint32_t next_step;
static void food(void) {
    for (;;) {
        fx = rand_n(GW); fy = rand_n(GH);
        int i = 0;
        while (i < slen && (sx[i] != fx || sy[i] != fy)) i++;
        if (i == slen) return;
    }
}
static void snake_open(void) {
    slen = 4; dir = ndir = 3; dead = 0; paused = 1;
    for (int i = 0; i < slen; i++) { sx[i] = 8 - i; sy[i] = 10; }
    food();
}
static int snake_tick(void) {
    if (dead || paused || ticks < next_step) return 0;
    next_step = ticks + 11;
    dir = ndir;
    int x = sx[0] + (dir == 3) - (dir == 2), y = sy[0] + (dir == 1) - (dir == 0);
    int eat = x == fx && y == fy;
    if (x < 0 || y < 0 || x >= GW || y >= GH) dead = 1;
    for (int i = 0; i < slen - !eat; i++) if (sx[i] == x && sy[i] == y) dead = 1;
    if (dead) return 1;
    if (eat && slen < GW * GH - 1) slen++;
    for (int i = slen - 1; i > 0; i--) { sx[i] = sx[i - 1]; sy[i] = sy[i - 1]; }
    sx[0] = x; sy[0] = y;
    if (eat) { food(); if (slen - 4 > best) best = slen - 4; }
    return 1;
}
static void snake_key(int k) {
    int d = k == K_UP || k == 'w' ? 0 : k == K_DOWN || k == 's' ? 1 : k == K_LEFT || k == 'a' ? 2 : k == K_RIGHT || k == 'd' ? 3 : -1;
    if (d >= 0) { if ((d ^ dir) != 1) ndir = d; paused = 0; }
    else if (k == ' ') paused = !paused;
    else if (k == 'r' || (k == '\n' && dead)) snake_open();
}
static void snake_draw(int x, int y, int w, int h) {
    (void)h;
    char s[40] = "Score "; saddn(s, slen - 4, 40); sadd(s, "   Best ", 40); saddn(s, best, 40);
    fb_text(x + 8, y + 8, s, T.text);
    int ox = x + (w - GW * 12) / 2, oy = y + 24;
    fb_rect(ox, oy, GW * 12, GH * 12, 0x0A0F0A);
    fb_rect(ox + fx * 12 + 2, oy + fy * 12 + 2, 8, 8, 0xEF4444);
    for (int i = 0; i < slen; i++) fb_rect(ox + sx[i] * 12 + 1, oy + sy[i] * 12 + 1, 10, 10, i ? 0x22C55E : 0x86EFAC);
    if (dead || paused) fb_text(ox + 60, oy + 80, dead ? "Game over. Press Enter" : "Arrows or WASD to start", 0xFFFFFF);
}
const App app_snake = { "Snake", "S", 0x15803D, 376, 296, snake_open, snake_draw, snake_key, 0, 0, snake_tick };

/* ---------- minesweeper: right click flags ---------- */
#define M 10
#define MINES 12
static uint8_t mine[M][M], shown[M][M], flag[M][M];
static int state, started, opened;               /* state: 0 play, 1 won, 2 lost */
static void mines_open(void) {
    memset(mine, 0, sizeof(mine)); memset(shown, 0, sizeof(shown)); memset(flag, 0, sizeof(flag));
    state = started = opened = 0;
}
static int around(int x, int y) {
    int n = 0;
    for (int j = y - 1; j <= y + 1; j++) for (int i = x - 1; i <= x + 1; i++)
        if (i >= 0 && j >= 0 && i < M && j < M) n += mine[j][i];
    return n;
}
static void reveal(int x, int y) {
    if (x < 0 || y < 0 || x >= M || y >= M || shown[y][x] || flag[y][x]) return;
    shown[y][x] = 1; opened++;
    if (!around(x, y)) for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) reveal(x + i, y + j);
}
static void mines_click(int cx, int cy, int b) {
    if (cy < 28) { mines_open(); return; }
    int x = (cx - 8) / 24, y = (cy - 28) / 24;
    if (cx < 8 || x >= M || y >= M || state) return;
    if (b == 2) { if (!shown[y][x]) flag[y][x] ^= 1; return; }
    if (flag[y][x]) return;
    if (!started) {                              /* first click is always safe */
        for (int n = 0; n < MINES; ) {
            int i = rand_n(M), j = rand_n(M);
            if (!mine[j][i] && (i != x || j != y)) { mine[j][i] = 1; n++; }
        }
        started = 1;
    }
    if (mine[y][x]) { state = 2; return; }
    reveal(x, y);
    if (opened == M * M - MINES) state = 1;
}
static void mines_draw(int x, int y, int w, int h) {
    (void)w; (void)h;
    fb_text(x + 8, y + 10, state == 1 ? "You win! Click here" : state == 2 ? "Boom! Click here" : "12 mines. Right click flags", T.text);
    for (int j = 0; j < M; j++) for (int i = 0; i < M; i++) {
        int px = x + 8 + i * 24, py = y + 28 + j * 24;
        fb_rect(px, py, 23, 23, shown[j][i] ? 0xCBD5E1 : 0x475569);
        if (state == 2 && mine[j][i]) fb_rect(px + 6, py + 6, 11, 11, 0xDC2626);
        else if (shown[j][i]) { int n = around(i, j); if (n) fb_char(px + 8, py + 8, '0' + n, n > 2 ? 0xB91C1C : n > 1 ? 0x15803D : 0x1D4ED8, 1); }
        else if (flag[j][i]) fb_char(px + 8, py + 8, 'F', 0xFACC15, 1);
    }
}
const App app_mines = { "Mines", "M", 0xB91C1C, 260, 300, mines_open, mines_draw, 0, mines_click, 0, 0 };

/* ---------- 2048 ---------- */
static int g[4][4], score;
static void spawn(void) {
    int n = 0;
    for (int i = 0; i < 16; i++) n += !g[i / 4][i % 4];
    if (!n) return;
    n = rand_n(n);
    for (int i = 0; i < 16; i++) if (!g[i / 4][i % 4] && !n--) { g[i / 4][i % 4] = rand_n(10) ? 2 : 4; return; }
}
static void g_open(void) { memset(g, 0, sizeof(g)); score = 0; spawn(); spawn(); }
static int *cell(int d, int line, int i) {       /* i counts from the edge we slide towards */
    if (d == 0) return &g[i][line];
    if (d == 1) return &g[3 - i][line];
    if (d == 2) return &g[line][i];
    return &g[line][3 - i];
}
static void g_key(int k) {
    int d = k == K_UP || k == 'w' ? 0 : k == K_DOWN || k == 's' ? 1 : k == K_LEFT || k == 'a' ? 2 : k == K_RIGHT || k == 'd' ? 3 : -1;
    if (k == 'r') g_open();
    if (d < 0) return;
    int moved = 0;
    for (int l = 0; l < 4; l++) {
        int r[4] = {0}, n = 0, can = 0;
        for (int i = 0; i < 4; i++) {
            int v = *cell(d, l, i);
            if (!v) continue;
            if (can && r[n - 1] == v) { r[n - 1] *= 2; score += r[n - 1]; can = 0; }
            else { r[n++] = v; can = 1; }
        }
        for (int i = 0; i < 4; i++) { moved |= *cell(d, l, i) != r[i]; *cell(d, l, i) = r[i]; }
    }
    if (moved) spawn();
}
static void g_draw(int x, int y, int w, int h) {
    (void)w; (void)h;
    char s[40] = "Score "; saddn(s, score, 40); sadd(s, "   R restarts", 40);
    fb_text(x + 10, y + 10, s, T.text);
    for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) {
        int v = g[j][i], p = 0, px = x + 10 + i * 66, py = y + 28 + j * 66;
        for (int t = v; t > 1; t >>= 1) p++;
        fb_rect(px, py, 62, 62, v ? 0x7C2D12 + (p > 11 ? 11 : p) * 0x0A0B00 : 0x374151);
        if (v) {
            char n[12]; itoa(v, n);
            int sc = v < 1000 ? 2 : 1;
            fb_text_big(px + 31 - (int)strlen(n) * 4 * sc, py + 31 - 4 * sc, n, 0xFFFFFF, sc);
        }
    }
}
const App app_2048 = { "2048", "2k", 0xB45309, 284, 320, g_open, g_draw, g_key, 0, 0, 0 };
