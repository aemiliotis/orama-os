/* Files, editor, calculator, paint, clock, monitor, settings, help */
#include "os.h"

static void button(int x, int y, int w, int h, const char *s, uint32_t c) {
    fb_round(x, y, w, h, 6, c, 256);
    fb_text(x + (w - (int)strlen(s) * 8) / 2, y + (h - 8) / 2, s, 0xFFFFFF);
}
#define HIT(bx, by, bw, bh) (cx >= (bx) && cx < (bx) + (bw) && cy >= (by) && cy < (by) + (bh))

static void two(char *o, int v) { o[0] = '0' + v / 10 % 10; o[1] = '0' + v % 10; }
void fmt_time(char *o, const DateTime *t) { two(o, t->hour); o[2] = ':'; two(o + 3, t->min); o[5] = ':'; two(o + 6, t->sec); o[8] = 0; }
void fmt_date(char *o, const DateTime *t) { two(o, t->year / 100); two(o + 2, t->year); o[4] = '-'; two(o + 5, t->month); o[7] = '-'; two(o + 8, t->day); o[10] = 0; }
int rand_n(int n) {
    static uint32_t s;
    s = (s ^ ticks) * 1664525u + 1013904223u;
    return (s >> 16) % n;
}

/* ---------- file manager ---------- */
static int fdir, fsel, ftop, prompt;             /* prompt: 0 none, 1 file, 2 folder, 3 rename */
static char fname[MAX_NAME];
#define FROWS 11
static const char *fbtn[] = { "Up", "New file", "Folder", "Rename", "Delete" };

static int selected(void) { return fs_child(fdir, fsel); }
static void files_open(void) { fdir = fsel = ftop = prompt = 0; }
static void enter_item(void) {
    int n = selected();
    if (n < 0) return;
    if (files[n].is_dir) { fdir = n; fsel = ftop = 0; }
    else { gui_open(A_EDIT); editor_load(n); }
}
static void action(int a) {
    if (a == 0) { fdir = files[fdir].parent; fsel = ftop = 0; }
    else if (a < 3 || (a == 3 && selected() >= 0)) { prompt = a; fname[0] = 0; }
    else if (a == 4 && selected() >= 0) {
        if (fs_remove(selected())) gui_toast("Folder is not empty");
        else if (fsel) fsel--;
    }
}
static void files_draw(int x, int y, int w, int h) {
    if (!files[fdir].used) fdir = 0;
    for (int i = 0; i < 5; i++) button(x + 6 + i * 76, y + 6, 72, 20, fbtn[i], T.accent);
    char p[128]; fs_path(fdir, p, sizeof(p));
    fb_text(x + 8, y + 34, p, T.dim);
    for (int i = 0; i < FROWS; i++) {
        int n = fs_child(fdir, ftop + i), ry = y + 48 + i * 18;
        if (n < 0) break;
        uint32_t c = T.text;
        if (ftop + i == fsel) { fb_rect(x + 4, ry, w - 8, 17, T.accent); c = 0xFFFFFF; }
        fb_rect(x + 10, ry + 4, 12, 9, files[n].is_dir ? 0xEAB308 : 0x94A3B8);
        fb_text(x + 30, ry + 5, files[n].name, c);
        if (!files[n].is_dir) { char s[16] = ""; saddn(s, files[n].size, 16); sadd(s, " B", 16); fb_text(x + w - 64, ry + 5, s, c); }
    }
    if (!fs_count(fdir)) fb_text(x + 30, y + 54, "Empty. Use New file or Folder.", T.dim);
    if (prompt) {
        fb_rect(x + 4, y + h - 24, w - 8, 20, 0x000000);
        fb_text(x + 10, y + h - 18, prompt == 3 ? "New name:" : "Name:", 0xFACC15);
        fb_text(x + 90, y + h - 18, fname, 0xFFFFFF);
    } else fb_text(x + 8, y + h - 16, "Enter open  Backspace up  Del delete", T.dim);
}
static void files_click(int cx, int cy, int b) {
    (void)b;
    if (cy >= 6 && cy < 26) { int i = (cx - 6) / 76; if (i >= 0 && i < 5) action(i); return; }
    if (cy >= 48) {
        int i = ftop + (cy - 48) / 18;
        if (i < fs_count(fdir)) { if (i == fsel) enter_item(); else fsel = i; }
    }
}
static void files_key(int k) {
    if (prompt) {
        int n = strlen(fname);
        if (k == 27) prompt = 0;
        else if (k == '\b') { if (n) fname[n - 1] = 0; }
        else if (k == '\n') {
            int bad = prompt == 3 ? fs_move(selected(), fdir, fname) : fs_make(fdir, fname, prompt == 2) < 0;
            if (bad) gui_toast("Name invalid or already used");
            prompt = 0;
        } else if (k > 32 && k < 127 && k != '/' && n < 30) { fname[n] = k; fname[n + 1] = 0; }
        return;
    }
    if (k == K_UP && fsel) fsel--;
    else if (k == K_DOWN && fsel < fs_count(fdir) - 1) fsel++;
    else if (k == '\n') enter_item();
    else if (k == '\b') action(0);
    else if (k == K_DEL) action(4);
    if (fsel < ftop) ftop = fsel;
    if (fsel >= ftop + FROWS) ftop = fsel - FROWS + 1;
}
const App app_files = { "Files", "F", 0x2563EB, 392, 300, files_open, files_draw, files_key, files_click, 0, 0 };

/* ---------- editor ---------- */
static char eb[MAX_SIZE];
static int elen, ecur, enode, etop, emod;

void editor_load(int n) {
    if (emod) { gui_toast("Save the open file first (Ctrl+S)"); return; }
    enode = n;
    elen = files[n].size; memcpy(eb, files[n].data, elen);
    ecur = etop = 0;
}
static void edit_save(void) {
    if (!enode || !files[enode].used) {
        char name[20] = "untitled.txt";
        enode = fs_lookup(0, name);
        for (int i = 2; enode >= 0 && i < 50; i++) {
            scopy(name, "untitled", 20); saddn(name, i, 20); sadd(name, ".txt", 20);
            enode = fs_lookup(0, name);
        }
        enode = fs_make(0, name, 0);
        if (enode < 0) { enode = 0; gui_toast("Filesystem full"); return; }
    }
    fs_write(enode, eb, elen);
    emod = 0;
    gui_toast("Saved");
}
static int line_start(int p) { while (p > 0 && eb[p - 1] != '\n') p--; return p; }
static int line_end(int p) { while (p < elen && eb[p] != '\n') p++; return p; }
static void edit_draw(int x, int y, int w, int h) {
    fb_rect(x, y, w, h, T.win);
    button(x + 6, y + 4, 48, 18, "Save", T.accent);
    button(x + 58, y + 4, 40, 18, "New", T.accent);
    char p[128] = "untitled";
    if (enode && files[enode].used) fs_path(enode, p, sizeof(p));
    if (emod) sadd(p, " *", sizeof(p));
    fb_text(x + 108, y + 9, p, T.dim);
    int cols = (w - 16) / 8, rows = (h - 42) / 13, r = 0, c = 0, cr = 0;
    for (int i = 0; i < ecur; i++) { if (eb[i] == '\n' || ++c >= cols) { cr++; c = 0; } }
    if (cr < etop) etop = cr;
    if (cr >= etop + rows) etop = cr - rows + 1;
    c = 0;
    for (int i = 0; i <= elen; i++) {
        int px = x + 8 + c * 8, py = y + 28 + (r - etop) * 13, vis = r >= etop && r < etop + rows;
        if (i == ecur && vis) fb_rect(px, py - 1, 2, 10, 0xFACC15);
        if (i == elen) break;
        if (eb[i] != '\n' && vis) fb_char(px, py, eb[i], T.text, 1);
        if (eb[i] == '\n' || ++c >= cols) { r++; c = 0; }
    }
    char s[32] = ""; saddn(s, elen, 32); sadd(s, "/4095 bytes   Ctrl+S save", 32);
    fb_text(x + 8, y + h - 12, s, T.dim);
}
static void edit_click(int cx, int cy, int b) {
    (void)b;
    if (HIT(6, 4, 48, 18)) edit_save();
    else if (HIT(58, 4, 40, 18)) { elen = ecur = enode = etop = emod = 0; }
}
static void edit_key(int k) {
    if (k == CTRL('s')) edit_save();
    else if (k == K_LEFT) { if (ecur) ecur--; }
    else if (k == K_RIGHT) { if (ecur < elen) ecur++; }
    else if (k == K_HOME) ecur = line_start(ecur);
    else if (k == K_END) ecur = line_end(ecur);
    else if (k == K_UP || k == K_DOWN) {
        int s = line_start(ecur), c = ecur - s, t;
        if (k == K_UP) { if (!s) return; t = line_start(s - 1); }
        else { t = line_end(ecur); if (t == elen) return; t++; }
        int e = line_end(t);
        ecur = t + c > e ? e : t + c;
    } else if (k == '\b' || k == K_DEL) {
        if (k == '\b') { if (!ecur) return; ecur--; }
        if (ecur < elen) { memmove(eb + ecur, eb + ecur + 1, elen - ecur - 1); elen--; emod = 1; }
    } else if ((k == '\n' || k == '\t' || (k >= 32 && k < 127)) && elen < MAX_SIZE - 1) {
        memmove(eb + ecur + 1, eb + ecur, elen - ecur);
        eb[ecur++] = k == '\t' ? ' ' : k;
        elen++; emod = 1;
    }
}
const App app_edit = { "Editor", "Ed", 0xA16207, 480, 340, 0, edit_draw, edit_key, edit_click, 0, 0 };

/* ---------- calculator ---------- */
static char cin[40], cres[20];
static const char keys[] = "C()/789*456-123+0%<=";
static void calc_press(int k) {
    int n = strlen(cin), e;
    if (k == 'c' || k == 'C' || k == 27) { cin[0] = cres[0] = 0; }
    else if (k == '\b' || k == '<') { if (n) cin[n - 1] = 0; }
    else if (k == '\n' || k == '=') {
        int v = calc_eval(cin, 0, &e);
        if (e) scopy(cres, e == 2 ? "Divide by zero" : "Error", 20);
        else { itoa(v, cres); scopy(cin, cres, 40); }
    } else if (k > 0 && k < 127 && contains("0123456789+-*/%() ", (char[]){ k, 0 }) && n < 28) { cin[n] = k; cin[n + 1] = 0; }
}
static void calc_draw(int x, int y, int w, int h) {
    (void)h;
    fb_rect(x + 8, y + 8, w - 16, 44, 0x000000);
    fb_text(x + 14, y + 16, cin, 0xFFFFFF);
    fb_text(x + 14, y + 36, cres, 0x4ADE80);
    for (int i = 0; i < 20; i++) {
        char s[2] = { keys[i], 0 };
        button(x + 8 + i % 4 * 58, y + 60 + i / 4 * 36, 54, 32, s, i % 4 == 3 || i < 4 ? T.accent : 0x475569);
    }
}
static void calc_click(int cx, int cy, int b) {
    (void)b;
    if (cx < 8 || cy < 60) return;
    int c = (cx - 8) / 58, r = (cy - 60) / 36;
    if (c < 4 && r < 5) calc_press(keys[r * 4 + c]);
}
const App app_calc = { "Calculator", "+-", 0xC2410C, 248, 268, 0, calc_draw, calc_press, calc_click, 0, 0 };

/* ---------- paint ---------- */
#define PW 96
#define PH 60
static uint8_t canvas[PH][PW];
static int pcol = 0, brush = 1, plx = -1, ply;
static const uint32_t pal[10] = { 0x000000, 0xEF4444, 0xF97316, 0xEAB308, 0x22C55E,
                                  0x06B6D4, 0x3B82F6, 0xA855F7, 0x92400E, 0xFFFFFF };
static void dab(int x, int y) {
    for (int j = 0; j < brush; j++) for (int i = 0; i < brush; i++) {
        int px = x + i - brush / 2, py = y + j - brush / 2;
        if (px >= 0 && px < PW && py >= 0 && py < PH) canvas[py][px] = (pcol + 1) % 11;
    }
}
void paint_wipe(void) { memset(canvas, 0, sizeof(canvas)); }
void paint_plot(int x, int y, int c) { if (x >= 0 && x < PW && y >= 0 && y < PH) canvas[y][x] = c; }
static void paint_drag(int cx, int cy) {
    if (cy < 30) { plx = -1; return; }
    int x = (cx - 6) / 5, y = (cy - 30) / 5;
    if (plx < 0) { plx = x; ply = y; }
    int dx = x - plx, dy = y - ply, n = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    for (int i = 0; i <= n; i++) dab(plx + (n ? dx * i / n : 0), ply + (n ? dy * i / n : 0));
    plx = x; ply = y;
}
static void paint_click(int cx, int cy, int b) {
    if (cy < 26) {
        if (cx >= 6 && cx < 6 + 10 * 22) pcol = (cx - 6) / 22;
        else if (HIT(232, 4, 76, 20)) brush = brush % 5 + 2 - (brush == 5);
        else if (HIT(314, 4, 56, 20)) memset(canvas, 0, sizeof(canvas));
        return;
    }
    int keep = pcol;
    if (b == 2) pcol = 9;                        /* right button erases */
    plx = -1; paint_drag(cx, cy);
    pcol = keep;
}
static void paint_draw(int x, int y, int w, int h) {
    (void)w; (void)h;
    for (int i = 0; i < 10; i++) {
        fb_rect(x + 6 + i * 22, y + 4, 20, 20, pal[i]);
        if (i == pcol) { fb_frame(x + 5 + i * 22, y + 3, 22, 22, 0xFACC15); fb_frame(x + 6 + i * 22, y + 4, 20, 20, 0xFFFFFF); }
    }
    char s[12] = "Brush "; saddn(s, brush, 12);
    button(x + 232, y + 4, 76, 20, s, T.accent);
    button(x + 314, y + 4, 56, 20, "Clear", T.accent);
    for (int j = 0; j < PH; j++) for (int i = 0; i < PW; i++)
        fb_rect(x + 6 + i * 5, y + 30 + j * 5, 5, 5, canvas[j][i] ? pal[canvas[j][i] - 1] : 0xFFFFFF);
}
const App app_paint = { "Paint", "P", 0xBE185D, 496, 360, 0, paint_draw, 0, paint_click, paint_drag, 0 };

/* ---------- clock and calendar ---------- */
static void clock_draw(int x, int y, int w, int h) {
    (void)h;
    DateTime t; char s[16]; rtc_read(&t);
    fmt_time(s, &t); fb_text_big(x + (w - 256) / 2, y + 12, s, T.text, 4);
    fmt_date(s, &t); fb_text_big(x + (w - 160) / 2, y + 52, s, T.dim, 2);
    static const int md[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    static const int off[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    int m = t.month < 1 || t.month > 12 ? 1 : t.month, yr = t.year - (m < 3);
    int first = (yr + yr / 4 - yr / 100 + yr / 400 + off[m - 1] + 1 + 6) % 7;   /* Monday = 0 */
    int days = md[m - 1] + (m == 2 && t.year % 4 == 0 && (t.year % 100 || t.year % 400 == 0));
    int ox = x + (w - 7 * 32) / 2;
    for (int i = 0; i < 7; i++) fb_text(ox + i * 32 + 8, y + 82, (const char *[]){ "Mo","Tu","We","Th","Fr","Sa","Su" }[i], T.dim);
    for (int d = 1; d <= days; d++) {
        int p = first + d - 1, px = ox + p % 7 * 32, py = y + 98 + p / 7 * 18;
        if (d == t.day) fb_rect(px + 4, py - 3, 24, 15, T.accent);
        char n[4]; itoa(d, n);
        fb_text(px + 8, py, n, d == t.day ? 0xFFFFFF : T.text);
    }
}
const App app_clock = { "Clock", "O", 0x0E7490, 300, 240, 0, clock_draw, 0, 0, 0, 0 };

/* ---------- system monitor ---------- */
static void row(int x, int y, const char *k, int v, const char *unit) {
    char s[32] = ""; saddn(s, v, 32); sadd(s, unit, 32);
    fb_text(x, y, k, T.dim); fb_text(x + 112, y, s, T.text);
}
static void sys_draw(int x, int y, int w, int h) {
    (void)h;
    int n = 0, b = 0;
    for (int i = 1; i < MAX_FILES; i++) if (files[i].used) { n++; b += files[i].size; }
    fb_text(x + 12, y + 12, OS_VERSION "  x86 32-bit", T.text);
    row(x + 12, y + 34, "Uptime", ticks / 100, " s");
    row(x + 12, y + 50, "Memory", mem_kb / 1024, " MB");
    row(x + 12, y + 66, "Files used", n, " / 63");
    row(x + 12, y + 82, "Data stored", b, " bytes");
    fb_rect(x + 12, y + 102, w - 24, 12, 0x374151);
    fb_rect(x + 12, y + 102, (w - 24) * n / (MAX_FILES - 1), 12, T.accent);
}
const App app_sys = { "Monitor", "%", 0x0F766E, 280, 152, 0, sys_draw, 0, 0, 0, 0 };

/* ---------- settings ---------- */
static void set_draw(int x, int y, int w, int h) {
    (void)w; (void)h;
    fb_text(x + 12, y + 12, "Theme", T.dim);
    for (int i = 0; i < THEME_COUNT; i++) {
        fb_rect(x + 12 + i * 70, y + 26, 62, 36, themes[i].desk1);
        if (i == theme_id) fb_frame(x + 10 + i * 70, y + 24, 66, 40, 0xFACC15);
        fb_text(x + 14 + i * 70, y + 68, themes[i].name, T.text);
    }
    button(x + 12, y + 92, 132, 24, "Save files", T.accent);
    button(x + 152, y + 92, 132, 24, "Test sound", T.accent);
}
static void set_click(int cx, int cy, int b) {
    (void)b;
    if (cy >= 26 && cy < 78 && cx >= 12 && (cx - 12) / 70 < THEME_COUNT) theme_id = (cx - 12) / 70;
    else if (HIT(12, 92, 132, 24)) {
        int r = disk_save();
        gui_toast(r == 1 ? "Saved to disk" : r == 0 ? "No ATA disk found" : "Disk in use, not touched");
    } else if (HIT(152, 92, 132, 24)) beep();
}
const App app_set = { "Settings", "*", 0x475569, 304, 152, 0, set_draw, 0, set_click, 0, 0 };

/* ---------- help ---------- */
static void help_draw(int x, int y, int w, int h) {
    (void)w; (void)h;
    static const char *l[] = { "Click a dock icon to open an app.", "Drag a title bar to move a window.", "",
        "F1        this help", "Alt+Tab   switch windows", "Ctrl+W    close window", "Ctrl+S    save in Editor",
        "PgUp/PgDn scroll the Terminal", "", "Type 'help' in Terminal for commands.",
        "Type 'save' to keep files after reboot." };
    fb_round(x + 14, y + 10, 84, 56, 6, 0x000000, 256);
    fb_logo(x + 14 + (84 - logo_mid.w) / 2, y + 14, &logo_mid, 0xFFFFFF, 256);
    fb_text_big(x + 110, y + 22, "Orama OS", T.text, 2);
    fb_text(x + 110, y + 46, "version 4.0", T.dim);
    for (int i = 0; i < 11; i++) fb_text(x + 14, y + 80 + i * 16, l[i], T.text);
}
const App app_help = { "Help", "?", 0x4338CA, 344, 286, 0, help_draw, 0, 0, 0, 0 };
