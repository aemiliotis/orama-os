/* Studio: batch files with icons, plus a mouse/keyboard automation engine.
   Typing and pointer motion are paced so actions look human on screen. */
#include "os.h"
#include "verify.h"
static char q[MAX_SIZE], *qp, buf[MAX_SIZE], fname[MAX_NAME];
static int checking;                               /* a planner step is waiting to be verified */
static char typebuf[512];
static const char *typep;
static int tx, ty, act, x2, y2, len, cur, typing;
static int loop_demo, moving, fixing;               /* fixing: 0 none, 1 erase a typo, 2 retype */
static uint32_t wake;
static const uint32_t col[6] = { 0xE4572E, 0x17BEBB, 0xFFC914, 0x76B041, 0x8F5BD6, 0x2E86DE };
static const uint8_t pic[6][8] = {
    {0x10,0x18,0x1C,0x1E,0x1C,0x18,0x10,0}, {0x18,0x3C,0x7E,0xFF,0x66,0x66,0x66,0}, {0x08,0x0C,0x08,0x08,0x38,0x78,0x30,0},
    {0x18,0x3C,0x3C,0x3C,0x7E,0x18,0,0}, {0x7E,0x42,0x5A,0x42,0x5A,0x42,0x7E,0}, {0x18,0x18,0x7E,0x3C,0x3C,0x66,0,0} };

int auto_busy(void) { return qp != 0 || typep != 0 || act != 0 || fixing || draw_busy(); }
int batch_node(int n) { int d = fs_lookup(0, "/batch"); return d < 0 ? -1 : fs_child(d, n); }
void batch_icon(int node, int x, int y) {
    const char *p = contains(files[node].data, "#icon ");
    int i = p ? (p[6] - '0') % 6 : 4; if (i < 0) i = 4;
    fb_rect(x, y, 32, 32, col[i]);
    for (int r = 0; r < 8; r++) for (int k = 0; k < 8; k++) if (pic[i][r] & (0x80 >> k)) fb_rect(x + 4 + k * 3, y + 4 + r * 3, 3, 3, 0x111111);
}
int auto_start(const char *script) {
    if (qp || typep || act) return 0;               /* one batch at a time, so no recursion */
    scopy(q, script, sizeof(q)); qp = q; checking = 0; act = 0; typep = 0; moving = 0; fixing = 0; wake = 0; return 1;
}
void auto_stop(void) { checking = 0; qp = 0; typep = 0; act = 0; loop_demo = 0; wake = 0; moving = 0; fixing = 0; mouse_move(0, 0, 0); }
int batch_run(const char *name) {
    char p[64] = "/batch/"; sadd(p, name, sizeof(p));
    int n = fs_lookup(0, p);
    if (n < 0) { sadd(p, ".bat", sizeof(p)); n = fs_lookup(0, p); }
    return n > 0 && !files[n].is_dir && auto_start(files[n].data);
}
static int number(const char **p) { int v = 0; while (**p == ' ') (*p)++; while (**p >= '0' && **p <= '9' && v < 10000) v = v * 10 + *(*p)++ - '0'; return v; }
static const char *word(const char *l, const char *w) { int n = strlen(w); if (strncmp(l, w, n) || (l[n] && l[n] != ' ')) return 0; return l[n] ? l + n + 1 : l + n; }

/* ---------- human-like pointer and keyboard (integers only: no FPU here) ---------- */
/* The pointer follows a curve (cubic Bezier), speeds up and brakes (minimum jerk), takes longer for
   longer trips (Fitts), sometimes overshoots a far target and comes back, and trembles a little. */
static int px0, py0, px1, py1, px2, py2, px3, py3, fix_x, fix_y, has_fix;
static uint32_t t0, tdur;
static int isqrt_(int v) { int r = 0; while ((r + 1) * (r + 1) <= v) r++; return r; }
static int jitter(int n) { return rand_n(2 * n + 1) - n; }
static void leg(int x, int y) {
    int b; mouse_state(&px0, &py0, &b);
    px3 = x; py3 = y;
    int dx = x - px0, dy = y - py0, dist = isqrt_(dx * dx + dy * dy);
    int bend = dist ? jitter(dist / 7 + 1) : 0, bend2 = bend * (40 + rand_n(60)) / 100;
    px1 = px0 + dx * 30 / 100 - (dist ? dy * bend / dist : 0); py1 = py0 + dy * 30 / 100 + (dist ? dx * bend / dist : 0);
    px2 = px0 + dx * 75 / 100 - (dist ? dy * bend2 / dist : 0); py2 = py0 + dy * 75 / 100 + (dist ? dx * bend2 / dist : 0);
    int bits = 0; for (int v = 1 + dist / 12; v > 1; v >>= 1) bits++;
    tdur = 14 + 9 * bits + rand_n(10);
    t0 = ticks; moving = 1;
}
static void point_at(int x, int y) {
    int cx, cy, b; mouse_state(&cx, &cy, &b);
    int dx = x - cx, dy = y - cy, far = dx * dx + dy * dy > 200 * 200;
    has_fix = far && !rand_n(3);
    if (has_fix) { fix_x = x; fix_y = y; leg(x + dx / 40 + jitter(3), y + dy / 40 + jitter(3)); }
    else leg(x, y);
}
/* returns 1 while still travelling */
static int glide(int buttons) {
    if (!moving) return 0;
    int u = (int)((ticks - t0) * 1024 / tdur); if (u > 1024) u = 1024;
    int u3 = (u * u >> 10) * u >> 10;                                  /* s = u^3 (10 - 15u + 6u^2) */
    int s = (int)((int64_t)u3 * (10240 - 15 * u + (6 * u * u >> 10)) >> 10); if (s > 1024) s = 1024;
    int r = 1024 - s;
    int a = (r * r >> 10) * r >> 10, b1 = 3 * ((r * r >> 10) * s >> 10), c = 3 * ((r * s >> 10) * s >> 10), d = 1024 - a - b1 - c;
    int nx = (a * px0 + b1 * px1 + c * px2 + d * px3 + 512) >> 10, ny = (a * py0 + b1 * py1 + c * py2 + d * py3 + 512) >> 10;
    if (u < 850 && !rand_n(3)) { nx += jitter(1); ny += jitter(1); }
    if (u == 1024) { nx = px3; ny = py3; }
    int cx, cy, bb; mouse_state(&cx, &cy, &bb);
    mouse_move(nx - cx, ny - cy, buttons);
    if (u < 1024) return 1;
    moving = 0;
    if (has_fix) { has_fix = 0; leg(fix_x, fix_y); tdur = 10 + rand_n(8); return 1; }
    return 0;
}

/* Typing: uneven rhythm, longer gaps between words and sentences, now and then a pause to think.
   Typos (noticed and corrected) happen only in prose in the Editor: a wrong key in a command,
   a path or a password could do real damage. */
static char right_ch, last_ch;
static void type_start(const char *s) {
    scopy(typebuf, s, sizeof(typebuf));
    typep = typebuf; fixing = 0; last_ch = 0;
}
static char neighbour(char c) {
    static const char *row[] = { "qwertyuiop", "asdfghjkl", "zxcvbnm" };
    for (int r = 0; r < 3; r++) for (int i = 0; row[r][i]; i++)
        if (row[r][i] == c) return row[r][i && (!row[r][i + 1] || rand_n(2)) ? i - 1 : i + 1];
    return 0;
}
static int type_tick(void) {
    if (fixing == 1) { gui_key('\b'); fixing = 2; wake = ticks + 14 + rand_n(12); }
    else if (fixing == 2) { gui_key((unsigned char)right_ch); fixing = 0; wake = ticks + 9 + rand_n(8); }
    else {
        if (!typep || !*typep) { typep = 0; return 0; }
        char ch = *typep++;
        int d = 6 + rand_n(7) + rand_n(5);
        if (ch == last_ch) d -= 3;
        if (ch == ' ') d += 4 + rand_n(6);
        if (last_ch == '.' || last_ch == ',') d += 15 + rand_n(20);
        if (last_ch == ' ' && !rand_n(12)) d += 30 + rand_n(40);
        if ((ch >= 'A' && ch <= 'Z') || contains("!@#$%^&*()_+{}:\"<>?|~", (char[]){ ch, 0 })) d += 6;   /* Shift */
        char wrong = gui_active() == A_EDIT && *typep && last_ch && last_ch != ' ' && !rand_n(30) ? neighbour(ch) : 0;
        if (wrong) { gui_key((unsigned char)wrong); right_ch = ch; fixing = 1; d += 10; }
        else gui_key((unsigned char)ch);
        last_ch = ch;
        wake = ticks + d;
    }
    gui_redraw();
    return 1;
}

/* one step per call, so the pointer visibly glides and the desktop stays alive */
void auto_poll(void) {
    if (agent_poll()) return;                       /* finish the picture before the next step */
    if (act && moving) {                            /* the pointer moves on every tick */
        static uint32_t seen;
        if (ticks == seen) return;
        seen = ticks;
        if (glide(act == 5 ? 1 : 0)) return;
        wake = ticks + 8 + rand_n(10);              /* settle on the target before pressing */
        return;
    }
    if ((!qp && !typep && !act && !fixing) || ticks < wake) return;
    wake = ticks + 2;

    /* finish human typing first */
    if (typep || fixing) {
        if (type_tick()) return;
        wake = ticks + 18 + rand_n(15);             /* short breath after a typed phrase */
        return;
    }

    if (act) {
        int x, y, b; mouse_state(&x, &y, &b);
        if (act == 4) { act = 5; mouse_move(0, 0, 1); leg(x2, y2); has_fix = 0; wake = ticks + 8 + rand_n(8); return; }
        if (act == 5) mouse_move(0, 0, 0);
        else if (act > 1) { gui_click(x, y); if (act == 3) gui_click(x, y); }
        act = 0; wake = ticks + 14 + rand_n(14); return;   /* brief pause after click/drag */
    }
    if (!qp) return;
    /* a step ends at the next "#> " or at the end: look whether it really happened */
    if (checking && (!*qp || !strncmp(qp, "#> ", 3))) {
        checking = 0;
        const char *bad = verify_end();
        if (bad) {
            char state[160];
            screen_state(state, sizeof(state));
            auto_stop();                            /* the later steps are not run */
            ai_report("Stopped, a step failed:"); ai_report(bad); ai_report(state);
            gui_toast(bad); gui_redraw();
            return;
        }
    }
    if (!*qp) {
        qp = 0;
        if (loop_demo) {
            /* infinite productivity demo: restart the showcase script */
            extern void demo_restart(void);
            demo_restart();
            return;
        }
        gui_toast("Batch finished");
        gui_redraw();
        return;
    }
    char line[200]; int n = 0;
    while (*qp && *qp != '\n') { if (n < 199) line[n++] = *qp; qp++; }
    if (*qp) qp++;
    line[n] = 0;
    const char *a;
    static const char *m[] = { "move", "click", "dblclick", "drag" };
    wake = ticks + 10;
    for (int i = 0; i < 4; i++) if ((a = word(line, m[i]))) {
        int b; mouse_state(&tx, &ty, &b);
        if (*a) { tx = number(&a); ty = number(&a); }
        if (tx >= SCR_W) tx = SCR_W - 1;
        if (ty >= SCR_H) ty = SCR_H - 1;
        x2 = number(&a); y2 = number(&a);
        int gx = tx, gy = ty;
        if (x2 >= SCR_W) x2 = SCR_W - 1;
        if (y2 >= SCR_H) y2 = SCR_H - 1;
        act = i + 1; point_at(gx, gy); wake = ticks; return;
    }
    if (!strncmp(line, "#> ", 3)) { verify_begin(qp); checking = 1; gui_toast(line + 3); wake = ticks + 110; gui_redraw(); return; }   /* say why */
    if (!line[0] || line[0] == '#') { wake = 0; return; }
    if ((a = word(line, "type"))) { type_start(a); return; }
    if ((a = word(line, "tap"))) {                       /* "tap paint 368 16": a button inside an app's window */
        char name[16]; int n = 0;
        while (*a && *a != ' ' && n < 15) name[n++] = *a++;
        name[n] = 0;
        int i = shell_app(name), px = number(&a), py = number(&a), wx, wy, b;
        if (i < 0 || i == A_AI) return;
        gui_open(i);                                     /* in front, so the click lands in it */
        gui_origin(i, &wx, &wy);
        mouse_state(&tx, &ty, &b);
        tx = wx + px; ty = wy + py;
        act = 2; point_at(tx, ty); wake = ticks; return;
    }
    if ((a = word(line, "press"))) {
        gui_key(!strcmp(a, "enter") ? '\n' : !strcmp(a, "esc") ? 27 : !strcmp(a, "backspace") ? '\b'
                : !strcmp(a, "up") ? K_UP : !strcmp(a, "down") ? K_DOWN : !strcmp(a, "left") ? K_LEFT : !strcmp(a, "right") ? K_RIGHT
                : !strcmp(a, "pgup") ? K_PGUP : !strcmp(a, "pgdn") ? K_PGDN : !strcmp(a, "save") ? 19 /* Ctrl+S */
                : !strcmp(a, "space") ? ' ' : !strcmp(a, "home") ? K_HOME : !strcmp(a, "end") ? K_END : !strcmp(a, "del") ? K_DEL
                : !strcmp(a, "undo") ? 26 : !strcmp(a, "alttab") ? K_ALTTAB : !strcmp(a, "closewin") ? 23 : a[0]);
        wake = ticks + 8;
    } else if ((a = word(line, "wait"))) wake = ticks + number(&a) / 10;
    else if ((a = word(line, "open"))) { int i = shell_app(a); if (i >= 0 && i != A_AI) gui_open(i); wake = ticks + 18; }
    else if ((a = word(line, "close"))) { int i = shell_app(a); if (i >= 0) gui_close(i); wake = ticks + 12; }
    else if ((a = word(line, "theme"))) {
        int i = 0; for (; i < THEME_COUNT; i++) {                 /* whole name: Circuit and Carbon share a letter */
            int k = 0; while (a[k] && themes[i].name[k] && (a[k] | 32) == (themes[i].name[k] | 32)) k++;
            if (!a[k] && !themes[i].name[k]) break;
        }
        if (i < THEME_COUNT) theme_id = i;
        wake = ticks + 15;
    } else if ((a = word(line, "toast"))) { gui_toast(a); wake = ticks + 20; }
    else if ((a = word(line, "loop"))) { loop_demo = 1; wake = 0; }
    else { shell_line(line); wake = ticks + 12; }
    gui_redraw();
}

/* AI can request human-paced typing without a full batch script */
int auto_type(const char *text) {
    if (typep || act) return 0;
    type_start(text);
    wake = ticks + 2;
    return 1;
}
void auto_set_loop(int on) { loop_demo = on; }

#define UNDO 8
static char undo[UNDO][MAX_SIZE], ask[600];
static int nundo, asking, thinking, badline;
static void snap(void) {
    if (nundo == UNDO) { memmove(undo[0], undo[1], (UNDO - 1) * MAX_SIZE); nundo--; }
    memcpy(undo[nundo++], buf, MAX_SIZE);
}
static void revert(void) { if (nundo) { memcpy(buf, undo[--nundo], MAX_SIZE); len = strlen(buf); if (cur > len) cur = len; } }
static void load(int n) { scopy(buf, files[n].data, sizeof(buf)); scopy(fname, files[n].name, sizeof(fname)); len = cur = strlen(buf); typing = asking = nundo = badline = 0; }
static void save(void) {
    int d = fs_lookup(0, "/batch");
    if (d < 0) d = fs_make(0, "/batch", 1);
    int n = fs_lookup(d, fname);
    if (n < 0) n = fs_make(d, fname, 0);
    gui_toast(n > 0 && fs_write(n, buf, len) >= 0 ? "Saved" : "Cannot save that name");
}
static void open_(void) { if (!fname[0] && batch_node(0) >= 0) load(batch_node(0)); }

/* 0 = comment or blank, 1 = batch command, 2 = terminal command, 3 = unknown */
static int kind(const char *l) {
    static const char *batch[] = { "move", "click", "dblclick", "drag", "type", "press", "wait", "open", "close", "theme", "toast", "loop", "tap" };
    static const char *sh[] = { "help", "clear", "ls", "cd", "pwd", "tree", "cat", "head", "touch", "mkdir", "rm", "cp", "mv", "write", "append",
        "echo", "grep", "wc", "find", "edit", "calc", "run", "history", "theme", "beep", "ifconfig", "ping", "nslookup", "wget", "browse",
        "wifi", "lspci", "sort", "uniq", "tac", "nl", "tail", "cal", "ps", "kill", "du", "whoami", "uname", "hostname", "batch", "ver", "draw", "timers", "cancel",
        "date", "time", "uptime", "mem", "df", "save", "reboot", "shutdown", "cls" };
    char w[12]; int n = 0;
    while (l[n] && l[n] != ' ' && l[n] != '\n' && n < 11) { w[n] = l[n]; n++; }
    w[n] = 0;
    if (!n || w[0] == '#') return 0;
    for (int i = 0; i < 13; i++) if (!strcmp(w, batch[i])) return 1;
    for (int i = 0; i < (int)(sizeof(sh) / sizeof(*sh)); i++) if (!strcmp(w, sh[i])) return 2;
    return 3;
}
static void check(void) {
    int line = 1;
    for (const char *p = buf; *p; line++) {
        if (kind(p) == 3) {
            char m[48] = "Unknown command on line "; saddn(m, line, 48);
            badline = line; gui_toast(m); return;
        }
        while (*p && *p++ != '\n');
    }
    badline = 0; gui_toast("No problems found");
}
/* puts a whole line after the one holding the cursor */
void studio_insert(const char *l) {
    int n = strlen(l);
    while (cur < len && buf[cur] != '\n') cur++;
    int lead = cur && buf[cur - 1] != '\n';
    if (len + n + lead + 1 >= MAX_SIZE) { gui_toast("The script is full"); return; }
    memmove(buf + cur + lead + n, buf + cur, len - cur + 1);
    if (lead) buf[cur] = '\n';
    memcpy(buf + cur + lead, l, n);
    cur += lead + n; len += lead + n;
}
void studio_done(const char *why) { thinking = 0; gui_toast(why ? why : "Lines added (Ctrl+Z undoes)"); gui_open(A_STUDIO); gui_redraw(); }

static const char *btn[] = { "Run", "Save", "New", "Icon", "Name", "Ask", "Check" };
static void draw(int x, int y, int w, int h) {
    for (int i = 0, n; i < 8 && (n = batch_node(i)) >= 0; i++) {
        int by = y + 6 + i * 42;
        if (!strcmp(files[n].name, fname)) fb_rect(x + 2, by - 3, 116, 38, T.accent);
        batch_icon(n, x + 6, by);
        char s[10]; scopy(s, files[n].name, sizeof(s)); fb_text(x + 42, by + 12, s, T.text);
    }
    for (int i = 0; i < 7; i++) { fb_frame(x + 122 + i * 54, y + 4, 51, 22, T.text); fb_text(x + 127 + i * 54, y + 11, btn[i], T.text); }
    if (asking || thinking) { fb_text(x + 124, y + 32, thinking ? "Thinking..." : "Ask: ", T.accent); if (asking) { int off = (int)strlen(ask) - (w - 172) / 8; fb_text(x + 164, y + 32, ask + (off > 0 ? off : 0), T.text); } }
    else fb_text(x + 124, y + 32, fname[0] ? fname : "unnamed", typing ? T.accent : T.dim);
    fb_rect(x + 124, y + 44, w - 128, h - 62, 0x14161A);
    int row = 0, c = 0, crow = 0, ccol = 0, rows = (h - 68) / 13, cols = (w - 166) / 8, k = 0, word = 1;
    for (int i = 0; i < cur; i++) if (buf[i] == '\n') { crow++; ccol = 0; } else ccol++;
    int top = crow >= rows ? crow - rows + 1 : 0, left = ccol >= cols ? ccol - cols + 1 : 0;
    for (int i = 0; i <= len; i++) {
        if (!c) {
            k = kind(buf + i); word = 1;
            if (row >= top && row < top + rows) { char num[8]; itoa(row + 1, num); fb_text(x + 128, y + 50 + (row - top) * 13, num, row + 1 == badline ? 0xFF5555 : 0x6A6C70); }
        }
        int vis = row >= top && row < top + rows && c >= left && c - left < cols, px = x + 154 + (c - left) * 8, py = y + 50 + (row - top) * 13;
        if (i == cur && vis) fb_rect(px, py - 2, 2, 12, 0xFFC914);
        if (i == len) break;
        if (buf[i] == '\n') { row++; c = 0; continue; }
        if (buf[i] == ' ') word = 0;
        if (vis) fb_char(px, py, buf[i], k == 0 ? 0x6A8F6A : !word ? 0xE8E6DF : k == 1 ? 0xFFC914 : k == 2 ? 0x4FD1C5 : 0xFF5555, 1);
        c++;
    }
    char st[48] = "Ln "; saddn(st, crow + 1, 48); sadd(st, " Col ", 48); saddn(st, ccol + 1, 48); sadd(st, "  Ctrl+S Ctrl+Z", 48);
    fb_text(x + 124, y + h - 12, st, T.dim);
}
static void key(int k) {
    int n = strlen(fname), a = strlen(ask);
    if (asking) {
        if (k == '\n' && a) {
            snap(); asking = 0;
            thinking = 1;
            const char *e = ai_ask_studio(ask);
            if (e) { thinking = 0; gui_toast(e); }
        } else if (k == '\b') { if (a) ask[a - 1] = 0; }
        else if (k == 27) asking = 0;
        else if (k >= 32 && k < 127 && a < (int)sizeof(ask) - 1) { ask[a] = k; ask[a + 1] = 0; }
    } else if (typing) {
        if (k == '\n') typing = 0;
        else if (k == '\b') { if (n) fname[n - 1] = 0; }
        else if (k > 32 && k < 127 && k != '/' && n < MAX_NAME - 1) { fname[n] = k; fname[n + 1] = 0; }
    } else if (k == CTRL('s')) save();
    else if (k == CTRL('z')) revert();
    else if (k == K_LEFT && cur) cur--;
    else if (k == K_RIGHT && cur < len) cur++;
    else if (k == K_HOME) { while (cur && buf[cur - 1] != '\n') cur--; }
    else if (k == K_END) { while (cur < len && buf[cur] != '\n') cur++; }
    else if (k == K_UP || k == K_DOWN) {
        int s = cur, col_;
        while (s && buf[s - 1] != '\n') s--;
        col_ = cur - s;
        if (k == K_UP) { if (!s) return; s--; while (s && buf[s - 1] != '\n') s--; }
        else { while (s < len && buf[s] != '\n') s++; if (s == len) return; s++; }
        for (cur = s; col_ && cur < len && buf[cur] != '\n'; col_--) cur++;
    } else if (k == '\b' && cur) { snap(); memmove(buf + cur - 1, buf + cur, len - cur + 1); cur--; len--; }
    else if (k == K_DEL && cur < len) { snap(); memmove(buf + cur, buf + cur + 1, len - cur); len--; }
    else if ((k == '\n' || (k >= 32 && k < 127)) && len < MAX_SIZE - 1) { if (k == ' ' || k == '\n') snap(); memmove(buf + cur + 1, buf + cur, len - cur + 1); buf[cur++] = k; len++; }
}
static void click(int x, int y, int b) {
    (void)b;
    if (x < 120) { int n = batch_node((y - 3) / 42); if (n >= 0 && !thinking) load(n); return; }
    if (y > 44) {                                   /* place the cursor */
        int crow = 0, ccol = 0, rows = (400 - 26 - 4 - 68) / 13, cols = (520 + 24 - 28 - 166) / 8;
        for (int i = 0; i < cur; i++) if (buf[i] == '\n') { crow++; ccol = 0; } else ccol++;
        int row = (y - 48) / 13 + (crow >= rows ? crow - rows + 1 : 0), c = (x - 154) / 8 + (ccol >= cols ? ccol - cols + 1 : 0);
        for (cur = 0; row > 0 && cur < len; cur++) if (buf[cur] == '\n') row--;
        for (; c > 0 && cur < len && buf[cur] != '\n'; c--) cur++;
        return;
    }
    if (y > 28 || thinking) return;
    int i = (x - 122) / 54; typing = asking = 0;
    if (i == 0) { gui_minimize(A_STUDIO); auto_start(buf); }
    else if (i == 1) save();
    else if (i == 2) { scopy(fname, "new.bat", sizeof(fname)); scopy(buf, "#icon 0\n", sizeof(buf)); len = cur = 8; nundo = badline = 0; }
    else if (i == 3) { char *p = contains(buf, "#icon "); if (p && p[6]) { snap(); p[6] = '0' + (p[6] - '0' + 1) % 6; } }
    else if (i == 4) { typing = 1; fname[0] = 0; }
    else if (i == 5) { asking = 1; ask[0] = 0; }
    else if (i == 6) check();
}
const App app_studio = { "Studio", "", 0xE4572E, 520, 400, open_, draw, key, click, 0, 0 };

void batch_seed(void) {
    static const char *d[][2] = {
        { "hello.bat", "#icon 0\nopen term\ntype echo Hello from a batch file\npress enter\ntype date\npress enter\n" },
        { "tour.bat", "#icon 1\nopen files\nwait 600\nopen clock\nwait 600\nopen monitor\nmove 200 200\nmove 500 400\n" },
        { "melody.bat", "#icon 2\nopen piano\nwait 300\ntype a\nwait 200\ntype s\nwait 200\ntype d\nwait 200\ntype a\n" },
        { "doodle.bat", "#icon 3\nopen paint\nwait 400\ndrag 150 150 350 250\ndrag 350 250 450 120\ndrag 450 120 150 150\n" },
        { "report.bat", "#icon 4\nopen term\nwrite /home/report.txt System report\ncal\nps\ndu\ncat /home/report.txt\n" },
        { "backup.bat", "#icon 5\nopen term\nmkdir /home/backup\ncp /home/notes.txt /home/backup/notes.txt\nls /home/backup\nsave\n" },
        /* serious client showcase: full workday loop – project ops, docs, budget, status, review */
        { "demo.bat",
          "#icon 0\n"
          "loop\n"
          "toast Live agent – watch the mouse work\n"
          "theme Carbon\n"
          "move 400 300\n"
          "wait 300\n"
          "move 100 80\n"
          "wait 200\n"
          /* open Terminal via dock click (right side) */
          "toast 1. Open Terminal from dock\n"
          "move 776 66\n"
          "wait 200\n"
          "click 776 66\n"
          "wait 700\n"
          "type mkdir /home/projects\n"
          "press enter\n"
          "wait 280\n"
          "type mkdir /home/projects/acme\n"
          "press enter\n"
          "wait 280\n"
          "type mkdir /home/projects/acme/docs\n"
          "press enter\n"
          "wait 280\n"
          "type mkdir /home/projects/acme/reports\n"
          "press enter\n"
          "wait 280\n"
          "type mkdir /home/archive\n"
          "press enter\n"
          "wait 350\n"
          "type write /home/projects/acme/docs/requirements.txt Offline AI agent, file automation, human UI, autonomous mode, sales demo\n"
          "press enter\n"
          "wait 450\n"
          "type write /home/projects/acme/todo.txt 1 Ship demo 2 Pilot USB 3 Collect feedback 4 Iterate UX\n"
          "press enter\n"
          "wait 400\n"
          "type tree /home/projects\n"
          "press enter\n"
          "wait 900\n"
          /* open Files via dock */
          "toast 2. Browse project in Files\n"
          "move 734 66\n"
          "wait 200\n"
          "click 734 66\n"
          "wait 900\n"
          "move 200 180\n"
          "wait 300\n"
          "move 320 260\n"
          "wait 300\n"
          /* open Editor via dock and type meeting notes */
          "toast 3. Meeting notes in Editor\n"
          "theme Circuit\n"
          "move 734 108\n"
          "wait 200\n"
          "click 734 108\n"
          "wait 800\n"
          "type ACME pilot kickoff\n"
          "press enter\n"
          "type 1 Confirm success criteria\n"
          "press enter\n"
          "type 2 Review offline AI limits\n"
          "press enter\n"
          "type 3 Agree pilot machines\n"
          "press enter\n"
          "type 4 Weekly status owners\n"
          "press enter\n"
          "wait 1000\n"
          /* Calculator via dock – budget */
          "toast 4. Budget in Calculator\n"
          "move 776 150\n"
          "wait 200\n"
          "click 776 150\n"
          "wait 700\n"
          "type 40*85\n"
          "press enter\n"
          "wait 700\n"
          "type 12*1600\n"
          "press enter\n"
          "wait 800\n"
          /* close calc by clicking dock term again / move around */
          "move 500 200\n"
          "wait 250\n"
          "close calc\n"
          "wait 300\n"
          /* status report in terminal */
          "toast 5. Status report and archive\n"
          "click 776 66\n"
          "wait 500\n"
          "type write /home/projects/acme/reports/status.txt Week 12: demo stable, autonomous mode live, next is on-site pilot USB\n"
          "press enter\n"
          "wait 450\n"
          "type write /home/projects/acme/reports/budget.txt Pilot 40h x 85 = 3400. Support 1600/mo. Local model 22MB\n"
          "press enter\n"
          "wait 450\n"
          "type cp /home/projects/acme/reports/status.txt /home/archive/status.txt\n"
          "press enter\n"
          "wait 350\n"
          "type cp /home/projects/acme/todo.txt /home/archive/todo.txt\n"
          "press enter\n"
          "wait 350\n"
          "type ls /home/archive\n"
          "press enter\n"
          "wait 500\n"
          "type cat /home/projects/acme/todo.txt\n"
          "press enter\n"
          "wait 700\n"
          "type tree /home\n"
          "press enter\n"
          "wait 1000\n"
          /* system health */
          "toast 6. System health check\n"
          "type date\n"
          "press enter\n"
          "wait 350\n"
          "type uptime\n"
          "press enter\n"
          "wait 350\n"
          "type mem\n"
          "press enter\n"
          "wait 350\n"
          "type df\n"
          "press enter\n"
          "wait 400\n"
          "type ps\n"
          "press enter\n"
          "wait 500\n"
          /* Paint sketch – mouse drag */
          "toast 7. Quick sketch in Paint\n"
          "theme Blueprint\n"
          "move 734 234\n"
          "wait 200\n"
          "click 734 234\n"
          "wait 700\n"
          "drag 180 160 420 280\n"
          "wait 400\n"
          "drag 420 280 520 140\n"
          "wait 400\n"
          "drag 520 140 180 160\n"
          "wait 700\n"
          "close paint\n"
          "wait 300\n"
          /* Clock + monitor via dock */
          "toast 8. Clock and system monitor\n"
          "move 776 192\n"
          "wait 150\n"
          "click 776 192\n"
          "wait 900\n"
          "move 776 318\n"
          "wait 150\n"
          "click 776 318\n"
          "wait 1000\n"
          "close clock\n"
          "close monitor\n"
          "wait 300\n"
          /* sweep mouse across desktop */
          "move 120 100\n"
          "wait 200\n"
          "move 600 400\n"
          "wait 200\n"
          "move 300 200\n"
          "wait 300\n"
          "toast Cycle done – restarting autonomous loop\n"
          "click 776 66\n"
          "wait 400\n"
          "type echo Agent cycle complete – continuing\n"
          "press enter\n"
          "wait 1200\n"
          "close term\n"
          "close files\n"
          "close edit\n"
          "wait 500\n"
        }

    };
    fs_make(0, "/batch", 1);
    for (int i = 0; i < 7; i++) { char p[48] = "/batch/"; sadd(p, d[i][0], 48); fs_write(fs_make(0, p, 0), d[i][1], strlen(d[i][1])); }
}
