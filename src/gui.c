/* Desktop, window manager, taskbar and start menu */
#include "os.h"
#include "net.h"

const Theme themes[THEME_COUNT] = {
    { 0xD9D6CC, 0, 0xF2F0E9, 0x14161A, 0x6A6C70, 0xE4572E, 0xFFC914, "Blueprint" },
    { 0x17323A, 0, 0xE9F1EE, 0x10262C, 0x57767A, 0x0B8F8C, 0x8FE3C8, "Circuit" },
    { 0x15161C, 0, 0x23252E, 0xECEAE3, 0x9A9CA8, 0x8F5BD6, 0x3A3D4A, "Carbon" },
    { 0x7A2E22, 0, 0xFBF1E4, 0x2B140F, 0x8A6256, 0xC2391D, 0xF4B860, "Kiln" },
};
int theme_id;

static const App *apps[APP_COUNT] = { &app_files, &app_term, &app_edit, &app_calc, &app_paint, &app_clock,
                                      &app_sys, &app_set, &app_snake, &app_mines, &app_2048, &app_help,
                                      &app_web, &app_net, &app_todo, &app_piano, &app_dev, &app_wifi, &app_ai, &app_studio };
typedef struct { int x, y, open, min, max, z; } Win;
static Win win[APP_COUNT];
static int zc, active = -1, menu, drag = -1, grab_x, grab_y, client_drag = -1;
static int lx = -1, ly, lb, dirty = 1;
static uint32_t toast_end, last_sec;
static char toast[48];

#define MENU_W 190
#define START_W 100                             /* logo and name at the left of the taskbar */
#define MENU_ITEM 25
#define MENU_N 3                                 /* about, restart, shut down */
#define MENU_Y (SCR_H - DOCK_H - MENU_N * MENU_ITEM - 14)
#define DOCK_X ((SCR_W - 84))
#define DOCK_Y 6
#define AI_BAR_H 30
#define AI_BAR_Y (SCR_H - DOCK_H - AI_BAR_H)
static const int dock_order[APP_COUNT] = { A_AI, A_WEB, A_FILES, A_TERM, A_EDIT, A_NET, A_WIFI, A_CALC, A_TODO, A_CLOCK,
                                           A_PAINT, A_PIANO, A_SNAKE, A_MINES, A_2048, A_SYS, A_DEV, A_SET, A_HELP, A_STUDIO };

void gui_toast(const char *m) { scopy(toast, m, sizeof(toast)); toast_end = ticks + 250; dirty = 1; }

static void focus_top(void) {
    active = -1;
    for (int i = 0; i < APP_COUNT; i++)
        if (win[i].open && !win[i].min && (active < 0 || win[i].z > win[active].z)) active = i;
}
static void raise(int i) { win[i].min = 0; win[i].z = ++zc; active = i; dirty = 1; }

void gui_open(int i) {
    if (!win[i].open) {
        int n = 0;
        for (int k = 0; k < APP_COUNT; k++) n += win[k].open;
        const App *a = apps[i];
        if (i == A_AI) {
            win[i] = (Win){ 0, AI_BAR_Y, 1, 0, 0, 0 };   /* fixed command bar */
        } else {
            win[i] = (Win){ 90 + (n % 6) * 26, 44 + (n % 6) * 22, 1, 0, 0, 0 };
            if (win[i].x + a->w > SCR_W - 120) win[i].x = SCR_W - 120 - a->w;
            if (win[i].y + a->h + 8 > AI_BAR_Y - 4) win[i].y = AI_BAR_Y - 4 - a->h - 8;
            if (win[i].y < TOPBAR_H) win[i].y = TOPBAR_H;
        }
        if (a->open) a->open();
    }
    raise(i);
}

static void geom(int i, int *x, int *y, int *w, int *h) {
    if (i == A_AI) {                              /* embedded command bar – not a window */
        *x = 0; *y = AI_BAR_Y; *w = SCR_W - 88; *h = AI_BAR_H;
        return;
    }
    if (win[i].max) { *x = 0; *y = TOPBAR_H; *w = SCR_W - 88; *h = SCR_H - DOCK_H - AI_BAR_H; }
    else { *x = win[i].x; *y = win[i].y; *w = apps[i]->w + 24; *h = apps[i]->h - 26; }
}

/* app icons drawn from shapes, 36x36 */
static void icon(int i, int x, int y) {
    const uint32_t W = 0xFFFFFF, c = apps[i]->color, K = 0x1E293B;
    fb_rect(x, y, 36, 36, c);
    #define R(a, b, w, h, col) fb_rect(x + (a), y + (b), w, h, col)
    #define O(a, b, w, h, r, col) fb_round(x + (a), y + (b), w, h, r, col, 256)
    switch (i) {
    case A_WEB: O(7, 7, 22, 22, 11, W); R(8, 17, 20, 2, c); O(13, 7, 10, 22, 5, c); O(15, 9, 6, 18, 3, W); R(17, 8, 2, 20, c); break;
    case A_FILES: O(6, 9, 12, 7, 2, W); O(6, 12, 24, 17, 3, W); R(6, 16, 24, 2, c); break;
    case A_TERM: O(6, 8, 24, 20, 3, K); fb_text(x + 9, y + 15, ">_", 0x4ADE80); break;
    case A_EDIT: O(9, 6, 18, 24, 3, W); for (int k = 0; k < 4; k++) R(12, 11 + k * 4, k == 3 ? 8 : 12, 2, c); break;
    case A_CALC: O(9, 6, 18, 24, 3, W); R(12, 9, 12, 5, K); for (int k = 0; k < 9; k++) R(12 + k % 3 * 5, 17 + k / 3 * 4, 3, 2, c); break;
    case A_PAINT: O(6, 8, 24, 20, 9, W); O(10, 12, 5, 5, 2, 0xEF4444); O(17, 11, 5, 5, 2, 0x22C55E); O(21, 18, 5, 5, 2, 0x3B82F6); break;
    case A_CLOCK: O(7, 7, 22, 22, 11, W); R(17, 11, 2, 8, K); R(17, 17, 7, 2, K); break;
    case A_SYS: R(8, 20, 5, 9, W); R(16, 13, 5, 16, W); R(24, 8, 5, 21, W); break;
    case A_SET: for (int k = 0; k < 3; k++) { R(7, 10 + k * 8, 22, 2, W); O(11 + (k * 7) % 14, 7 + k * 8, 7, 7, 3, W); } break;
    case A_SNAKE: R(8, 22, 14, 5, W); R(17, 13, 5, 14, W); R(17, 9, 11, 5, W); R(25, 11, 2, 2, K); break;
    case A_MINES: O(11, 11, 14, 14, 7, K); R(17, 7, 2, 22, K); R(7, 17, 22, 2, K); R(14, 14, 3, 3, W); break;
    case A_2048: fb_text(x + 10, y + 11, "20", W); fb_text(x + 10, y + 23, "48", W); break;
    case A_HELP: fb_text_big(x + 10, y + 10, "?", W, 2); break;
    case A_NET: O(15, 6, 7, 7, 3, W); R(18, 12, 2, 8, W); R(9, 19, 20, 2, W); R(9, 19, 2, 6, W); R(27, 19, 2, 6, W); O(6, 24, 8, 7, 2, W); O(24, 24, 8, 7, 2, W); break;
    case A_TODO: O(7, 7, 22, 22, 4, W); for (int k = 0; k < 5; k++) R(12 + k, 18 + k, 3, 3, c); for (int k = 0; k < 9; k++) R(17 + k, 21 - k, 3, 3, c); break;
    case A_DEV: O(9, 9, 18, 18, 3, W); O(14, 14, 8, 8, 2, c); for (int k = 0; k < 3; k++) { R(12 + k * 5, 5, 2, 4, W); R(12 + k * 5, 27, 2, 4, W); R(5, 12 + k * 5, 4, 2, W); R(27, 12 + k * 5, 4, 2, W); } break;
    case A_AI: O(8, 10, 20, 15, 5, W); O(12, 14, 4, 4, 2, 0x22D3EE); O(20, 14, 4, 4, 2, 0x22D3EE); R(14, 21, 8, 2, c); R(17, 6, 2, 4, W); O(15, 4, 6, 4, 2, 0x22D3EE); R(12, 27, 12, 3, W); break;
    case A_WIFI: O(15, 25, 6, 6, 3, W); R(12, 19, 12, 3, W); R(10, 22, 3, 2, W); R(23, 22, 3, 2, W); R(9, 12, 18, 3, W); R(6, 15, 4, 3, W); R(26, 15, 4, 3, W); break;
    case A_STUDIO: R(8, 8, 8, 8, W); R(20, 8, 8, 8, W); R(8, 20, 8, 8, W); R(20, 22, 10, 4, K); break;
    case A_PIANO: O(6, 9, 24, 19, 3, W); R(13, 9, 4, 11, K); R(21, 9, 4, 11, K); R(15, 20, 1, 8, K); R(23, 20, 1, 8, K); break;
    }
    #undef R
    #undef O
}

static uint32_t mix(uint32_t a, uint32_t b, int t) {
    uint32_t c = 0;
    for (int s = 0; s <= 16; s += 8) c |= (uint32_t)((((a >> s) & 255) * (256 - t) + ((b >> s) & 255) * t) >> 8) << s;
    return c;
}
static void wallpaper(void) {
    fb_rect(0, 0, SCR_W, SCR_H, T.desk1);
    for (int y = 12; y < SCR_H; y += 24) for (int x = 12; x < SCR_W; x += 24) fb_rect(x, y, 2, 2, mix(T.desk1, T.accent, 110));
    int lx0 = (SCR_W - 88 - logo_big.w) / 2;              /* the mark, faint, behind the windows */
    fb_logo(lx0, 190, &logo_big, T.accent, 110);
    fb_text_big(lx0 + logo_big.w / 2 - 64, 322, "Orama OS", mix(T.desk1, T.accent, 110), 2);
    for (int k = 0, n; k < 8 && (n = batch_node(k)) >= 0; k++) {
        batch_icon(n, 22, 14 + k * 62);
        char l[9]; scopy(l, files[n].name, sizeof(l));
        for (char *p = l; *p; p++) if (*p == '.') *p = 0;
        fb_rect(6, 48 + k * 62, 68, 13, T.win); fb_text(40 - strlen(l) * 4, 51 + k * 62, l, T.text);
    }
}

static void draw(void) {
    fb_noclip();
    wallpaper();
    for (int z = 1; z <= zc; z++)
        for (int i = 0; i < APP_COUNT; i++) {
            if (!win[i].open || win[i].min || win[i].z != z) continue;
            if (i == A_AI) continue;               /* drawn once as bottom bar below */
            int x, y, w, h; geom(i, &x, &y, &w, &h);
            fb_noclip();
            fb_rect(x + 6, y + 6, w, h, 0x0A0A0C);
            fb_rect(x, y, w, h, T.win);
            fb_rect(x, y, 24, h, i == active ? T.bar : mix(T.win, T.dim, 90));
            fb_frame(x, y, w, h, 0x0A0A0C);
            static const char *bc[3] = { "x", "_", "+" };
            for (int b = 0; b < 3; b++) { fb_frame(x + 4, y + 4 + b * 20, 16, 16, 0x14161A); fb_text(x + 8, y + 8 + b * 20, bc[b], 0x14161A); }
            for (int k = 0; apps[i]->title[k] && 72 + k * 10 < h; k++) fb_char(x + 8, y + 68 + k * 10, apps[i]->title[k], 0x14161A, 1);
            fb_clip(x + 26, y + 2, w - 28, h - 4);
            apps[i]->draw(x + 26, y + 2, w - 28, h - 4);
        }
    /* Assistant command bar – always visible, no window chrome, does not cover apps */
    {
        int x, y, w, h; geom(A_AI, &x, &y, &w, &h);
        fb_noclip();
        if (!win[A_AI].open) { win[A_AI].open = 1; win[A_AI].min = 0; win[A_AI].z = 0; }
        fb_rect(x, y, w, h, 0x0F172A);
        fb_rect(x, y, w, 1, active == A_AI ? T.accent : 0x334155);
        apps[A_AI]->draw(x, y, w, h);
    }
    fb_noclip();
    fb_rect(0, SCR_H - DOCK_H, SCR_W, DOCK_H, 0x14161A);
    fb_rect(0, SCR_H - DOCK_H, START_W, DOCK_H, T.accent);
    fb_logo(6, SCR_H - DOCK_H + 4, &logo_small, 0xFFFFFF, 256);
    fb_text(32, SCR_H - 16, "Orama OS", 0xFFFFFF);
    fb_text(START_W + 12, SCR_H - 16, active >= 0 ? apps[active]->title : "Desktop", 0xFFFFFF);
    DateTime t; char s[16]; rtc_read(&t); fmt_date(s, &t); fb_text(SCR_W - 140, SCR_H - 16, s, 0xBBBBBB);
    fmt_time(s, &t); s[5] = 0; fb_text(SCR_W - 48, SCR_H - 16, s, 0xFFFFFF);
    fb_rect(SCR_W - 160, SCR_H - 16, 8, 8, net.configured ? 0x22C55E : 0xF59E0B);
    fb_rect(SCR_W - 88, 0, 88, SCR_H - DOCK_H, 0x14161A);
    int mx, my, mb; mouse_state(&mx, &my, &mb);
    for (int k = 0; k < APP_COUNT; k++) {
        int i = dock_order[k], x = DOCK_X + (k % 2) * 42, y = DOCK_Y + (k / 2) * 42, over = mx >= x && mx < x + 40 && my >= y && my < y + 40;
        if (over || win[i].open) fb_rect(x - 2, y - 2, 40, 40, i == active ? T.accent : 0x666A75);
        icon(i, x, y);
        if (over) { int w = strlen(apps[i]->title) * 8 + 12; fb_rect(DOCK_X - w - 8, y + 8, w, 20, 0x14161A); fb_text(DOCK_X - w - 2, y + 14, apps[i]->title, 0xFFFFFF); }
    }
    if (menu) {
        static const char *item[MENU_N] = { "About and help", "Restart", "Shut down" };
        fb_rect(8, MENU_Y + 2, MENU_W, MENU_N * MENU_ITEM + 10, T.win);
        for (int i = 0; i < MENU_N; i++) fb_text(22, MENU_Y + 16 + i * MENU_ITEM, item[i], T.text);
    }
    if (ticks < toast_end) {
        int w = strlen(toast) * 8 + 28;
        fb_round(SCR_W - w - 100, 10, w, 30, 0, 0x111827, 230);
        fb_text(SCR_W - w - 86, 21, toast, 0xFFFFFF);
    }
}

static int window_at(int x, int y) {
    /* command bar is always hittable and never covered */
    if (y >= AI_BAR_Y && y < AI_BAR_Y + AI_BAR_H && x < SCR_W - 88) return A_AI;
    int best = -1;
    for (int i = 0; i < APP_COUNT; i++) {
        if (i == A_AI) continue;
        if (!win[i].open || win[i].min) continue;
        int wx, wy, w, h; geom(i, &wx, &wy, &w, &h);
        if (x >= wx && x < wx + w && y >= wy && y < wy + h && (best < 0 || win[i].z > win[best].z)) best = i;
    }
    return best;
}

static void press(int mx, int my, int button) {
    dirty = 1;
    if (menu) {
        menu = 0;
        if (mx >= 8 && mx < 8 + MENU_W && my >= MENU_Y + 7 && my < MENU_Y + 7 + MENU_N * MENU_ITEM) {
            int i = (my - MENU_Y - 7) / MENU_ITEM;
            if (i == 0) gui_open(A_HELP); else if (i == 1) reboot(); else poweroff();
        }
        return;
    }
    if (my >= SCR_H - DOCK_H) {
        if (mx < START_W) menu = 1;
        else if (mx >= SCR_W - 164 && mx < SCR_W - 148) gui_open(A_NET);
        else if (mx >= SCR_W - 140) gui_open(A_CLOCK);
        return;
    }
    if (mx >= SCR_W - 88) {
        int c = (mx - DOCK_X) / 42, r = (my - DOCK_Y) / 42, k = r * 2 + c;
        if (mx >= DOCK_X && c < 2 && my >= DOCK_Y && k < APP_COUNT) {
            int i = dock_order[k];
            if (win[i].open && i == active) { win[i].min = 1; focus_top(); } else gui_open(i);
        }
        return;
    }
    int i = window_at(mx, my);
    if (i < 0) { int k = (my - 14) / 62; if (mx < 76 && my >= 14 && k < 8 && batch_node(k) >= 0) batch_run(files[batch_node(k)].name); return; }
    raise(i);
    int x, y, w, h; geom(i, &x, &y, &w, &h);
    if (i != A_AI && mx < x + 24) {
        int b2 = (my - y - 4) / 20;
        if (my < y + 64 && b2 == 0) { win[i].open = 0; focus_top(); }
        else if (my < y + 64 && b2 == 1) { win[i].min = 1; focus_top(); }
        else if (my < y + 64 && b2 == 2) win[i].max = !win[i].max;
        else if (!win[i].max) { drag = i; grab_x = mx - x; grab_y = my - y; }
    } else {
        client_drag = i;
        if (apps[i]->click) {
            int cx = (i == A_AI) ? (mx - x) : (mx - x - 26);
            int cy = (i == A_AI) ? (my - y) : (my - y - 2);
            apps[i]->click(cx, cy, button);
        }
    }
}

static void key(int k) {
    dirty = 1;
    if (k == K_F1) gui_open(A_HELP);
    else if (k == K_ALTTAB) {                    /* cycle: raise the lowest window */
        int low = -1;
        for (int i = 0; i < APP_COUNT; i++)
            if (i != A_AI && win[i].open && (low < 0 || win[i].z < win[low].z)) low = i;
        if (low >= 0) raise(low);
    } else if (k == CTRL('w') && active >= 0) { win[active].open = 0; focus_top(); }
    else if (k == 27 && menu) menu = 0;
    else {
        /* the focused app gets the keys; apps without a keyboard leave them to the command bar */
        if (active >= 0 && active != A_AI && apps[active]->key) apps[active]->key(k);
        else if (apps[A_AI]->key) {
            if (active != A_AI) { active = A_AI; dirty = 1; }
            apps[A_AI]->key(k);
        }
    }
}

/* actions for the assistant: it may never type into, or click inside, its own window */
int gui_is_open(int i) { return win[i].open; }
int gui_active(void) { return active; }
void gui_close(int i) { if (i == A_AI) { active = A_AI; dirty = 1; return; } win[i].open = 0; focus_top(); dirty = 1; }
void gui_redraw(void) { draw(); dirty = 1; }
void gui_origin(int i, int *x, int *y) { int w, h; geom(i, x, y, &w, &h); }
void gui_minimize(int i) { if (i == A_AI) return; if (win[i].open && !win[i].min) { win[i].min = 1; focus_top(); dirty = 1; } }
int gui_key(int k) {
    if (active < 0 || active == A_AI) return 0;
    key(k);
    return 1;
}
void gui_click(int x, int y) {
    if (x < 0 || y < 0 || x >= SCR_W || y >= SCR_H || window_at(x, y) == A_AI) return;
    press(x, y, 1);
    drag = client_drag = -1;
}

void gui_init(void) {
    gui_open(A_AI);                               /* command bar focused at boot */
    gui_toast("Welcome to " OS_VERSION " – type below");
}

void gui_step(void) {
    int mx, my, b, k;
    mouse_state(&mx, &my, &b);
    int moved = mx != lx || my != ly, down = b & ~lb;
    if (down & 3) press(mx, my, (down & 1) ? 1 : 2);
    if (!(b & 3)) { drag = -1; client_drag = -1; }
    else if (moved && drag >= 0) {
        int x = mx - grab_x, y = my - grab_y, w = apps[drag]->w;
        win[drag].x = x < 40 - w ? 40 - w : x > SCR_W - 40 ? SCR_W - 40 : x;
        win[drag].y = y < TOPBAR_H ? TOPBAR_H : y > SCR_H - DOCK_H - TITLE_H ? SCR_H - DOCK_H - TITLE_H : y;
        dirty = 1;
    } else if (moved && client_drag >= 0 && client_drag == active && apps[active]->drag) {
        int x, y, w, h; geom(active, &x, &y, &w, &h);
        apps[active]->drag(mx - x - 26, my - y - 2);
        dirty = 1;
    }
    if (moved && (mx >= SCR_W - 88 || lx >= SCR_W - 88)) dirty = 1;
    auto_poll();
    while ((k = kbd_get())) if (k == 27 && ai_busy()) { ai_stop(); dirty = 1; } else key(k);
    ai_poll();
    for (int i = 0; i < APP_COUNT; i++)
        if (win[i].open && apps[i]->tick && (i != A_SNAKE || i == active) && apps[i]->tick()) dirty = 1;
    if (ticks / 100 != last_sec) { last_sec = ticks / 100; dirty = 1; }
    if (dirty) draw();
    if (dirty || moved) fb_present(mx, my);
    dirty = 0;
    lx = mx; ly = my; lb = b;
}
