/* Automatic drawing from words (English or greeklish) and timed commands. */
#include "os.h"
#include "planner.h"
void paint_plot(int x, int y, int colour), paint_wipe(void);

/* ---------- pixels wait in a queue, so the picture appears stroke by stroke ---------- */
#define QN 24000
static struct { uint8_t x, y, c; } q[QN];
static int qh, qt, col, ox, oy, sc;
static void put(int x, int y) { if (x >= 0 && x < 96 && y >= 0 && y < 60 && qt < QN) { q[qt].x = x; q[qt].y = y; q[qt++].c = col; } }
static int X(int v) { return ox + v * sc / 8; }
static int Y(int v) { return oy + v * sc / 8; }
static int ab(int v) { return v < 0 ? -v : v; }
static void line(int a, int b, int c, int d) {
    int n = ab(c - a) > ab(d - b) ? ab(c - a) : ab(d - b);
    for (int i = 0; i <= n; i++) put(a + (n ? (c - a) * i / n : 0), b + (n ? (d - b) * i / n : 0));
}
static void rect(int a, int b, int c, int d) { for (int y = b; y <= d; y++) for (int x = a; x <= c; x++) put(x, y); }
static void disc(int cx, int cy, int r) { for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) if (x * x + y * y <= r * r + r / 2) put(cx + x, cy + y); }
static void tri(int ax, int ay, int hw, int by) { for (int y = ay; y <= by; y++) { int w = by > ay ? hw * (y - ay) / (by - ay) : 0; rect(ax - w, y, ax + w, y); } }

/* shapes live in a 16x16 box: R x y x2 y2, C x y r, T tipx tipy halfwidth basey, L x y x2 y2, K colour.
   K with * takes the colour the person asked for. Numbers are letters: a=0 ... q=16 */
typedef struct { const char *names, *ops; uint8_t where; } Obj;     /* where: 0 ground, 1 sky */
enum { BLK, RED, ORA, YEL, GRN, CYN, BLU, PUR, BRN, WHT };
static const Obj obj[] = {
    { "house home spiti", "K*1RdhnqKRTiboiKBRhlkqKCRejfl", 0 },
    { "tree dentro trees dentra", "KBRhjjqKG*CigfCfieCliecb", 0 },
    { "sun ilio ilios hlio", "K*YCiieLiaicLikiqLaiciLkiqiLcceeLmckeLcmekLmmkk", 1 },
    { "cloud clouds synnefo sunnefo", "K*CCfjdCigeCljd", 1 },
    { "moon fegari feggari", "K*YCiigKWClgf", 1 },
    { "star stars asteri asteria", "K*YTibfmTioflLbgpgLehmo", 1 },
    { "flower flowers louloudi louloudia", "KGLiiiqLimemKR*CfgcClgcCidcCikcKYCigc", 0 },
    { "car amaxi autokinito", "K*RRbjpnRejlkKCRfkhlRjkllKKCengCmng", 0 },
    { "boat karavi varka", "KBRclomRenmoKKLibilKR*RTjcfk", 0 },
    { "fish psari psaria", "K*OCjieTbieiRbeceKKChgb", 0 },
    { "bird birds pouli poulia", "K*KLbgfjLfjiiLiiljLljpg", 1 },
    { "person man anthropos anthropaki", "K*KCidcLigilLiicjLiiojLilemLilmqKK", 0 },
    { "cat gata gatoula", "K*OCigeTfbcfTlbcfCinfLnoqjKKCgfbCkfb", 0 },
    { "mountain mountains vouno vouna", "K*BTiaiqKWTiadd", 0 },
    { "heart kardia", "K*RCfgdClgdTipgh", 1 },
    { "circle kyklo kyklos", "K*BCiih", 0 },
    { "square tetragono", "K*GRbbpp", 0 },
    { "triangle trigono", "K*PTibhp", 0 },
    { "rocket pyravlos", "KRTiadfKWRffllKCCiicKRTfmdqTlmdqKORhmjo", 1 },
    { "flag simaia", "KKLbabqK*URcbqkKWRceqeRcirirRfbgk", 0 },
};
#define NOBJ (int)(sizeof(obj) / sizeof(*obj))
static const char colchar[] = "KROYGCBPBW";                 /* second B (brown) is written after K */
static int colour_of(char c) { switch (c) { case 'K': return BLK; case 'R': return RED; case 'O': return ORA; case 'Y': return YEL; case 'G': return GRN;
    case 'C': return CYN; case 'U': return BLU; case 'P': return PUR; case 'W': return WHT; default: return BRN; } }
static void shape(const Obj *o, int x, int y, int size, int want) {
    ox = x; oy = y; sc = size; (void)colchar;
    for (const char *p = o->ops; *p; ) {
        char op = *p++;
        if (op == 'K') {
            int any = *p == '*'; if (any) p++;
            char c = *p++; if (*p == '1') p++;
            col = (any && want >= 0 ? want : colour_of(c)) + 1;
            continue;
        }
        int v[4] = { 0 }, n = op == 'C' ? 3 : 4;
        for (int i = 0; i < n && *p; i++) v[i] = *p++ - 'a';
        if (op == 'R') rect(X(v[0]), Y(v[1]), X(v[2]), Y(v[3]));
        else if (op == 'L') line(X(v[0]), Y(v[1]), X(v[2]), Y(v[3]));
        else if (op == 'C') disc(X(v[0]), Y(v[1]), v[2] * sc / 8);
        else if (op == 'T') tri(X(v[0]), Y(v[1]), v[2] * sc / 8, Y(v[3]));
    }
}

/* ---------- understanding the request ---------- */
static int word_in(const char *list, const char *w) {
    int n = strlen(w);
    for (const char *p = list; *p; ) {
        if (!strncmp(p, w, n) && (p[n] == ' ' || !p[n])) return 1;
        while (*p && *p != ' ') p++;
        while (*p == ' ') p++;
    }
    return 0;
}
int draw_request(const char *text, char *msg, int cap) {
    static const char *cn[10] = { "black mauro mauri", "red kokkino kokkini", "orange portokali", "yellow kitrino kitrini", "green prasino prasini",
        "cyan galazio galazia", "blue mple", "purple mov", "brown kafe", "white aspro aspri" };
    struct { int o, colour, big; } item[12];
    int n = 0, count = 1, want = -1, big = 0, sea = 0, night = 0;
    char w[20]; int m = 0;
    for (const char *p = text;; p++) {
        char c = *p; if (c >= 'A' && c <= 'Z') c += 32;
        if (c >= 'a' && c <= 'z') { if (m < 19) w[m++] = c; continue; }
        if (c >= '1' && c <= '9') count = c - '0';
        if (m) {
            w[m] = 0; m = 0;
            if (word_in("two dyo duo", w)) count = 2;
            else if (word_in("three tria treis", w)) count = 3;
            else if (word_in("big large megalo megali", w)) big = 1;
            else if (word_in("small little mikro mikri", w)) big = -1;
            else if (word_in("sea thalassa", w)) sea = 1;
            else if (word_in("night nyxta nixta", w)) night = 1;
            else if (word_in("landscape topio", w)) { const char *all = "sun cloud mountain tree house flower";
                char r[64]; if (strlen(text) < 200) { scopy(r, all, 64); return draw_request(r, msg, cap); } }
            else {
                for (int i = 0; i < 10; i++) if (word_in(cn[i], w)) want = i;
                for (int i = 0; i < NOBJ; i++) if (word_in(obj[i].names, w)) {
                    for (int k = 0; k < count && n < 12; k++) { item[n].o = i; item[n].colour = want; item[n++].big = big; }
                    count = 1; want = -1; big = 0;
                }
            }
        }
        if (!c) break;
    }
    if (!n && !sea && !night) {
        scopy(msg, "I can draw: house tree sun cloud moon star flower car boat fish bird person cat mountain heart circle square triangle rocket flag, sea, night, landscape", cap);
        return 0;
    }
    paint_wipe(); qh = qt = 0; sc = 8;
    if (night) { col = BLU + 1; rect(0, 0, 95, 45); }
    if (sea) { col = CYN + 1; rect(0, 44, 95, 59); } else { col = GRN + 1; rect(0, 52, 95, 59); }
    int ground = 0, sky = 0, g = 0, s = 0;
    for (int i = 0; i < n; i++) if (obj[item[i].o].where) sky++; else ground++;
    for (int pass = 1; pass >= 0; pass--) for (int i = 0; i < n; i++) {
        const Obj *o = &obj[item[i].o];
        if (o->where != pass) continue;
        int slot = 96 / (pass ? sky : ground), size = slot / 2;          /* size 8 = 16 pixels */
        int top = pass ? 10 : 12;
        if (size > top) size = top;
        size += item[i].big * 3; if (size < 3) size = 3; if (size > 18) size = 18;
        int x = (pass ? s++ : g++) * slot + slot / 2 - size;
        int y = pass ? 2 : (sea ? 50 : 54) - size * 2;
        shape(o, x, y, size, item[i].colour);
    }
    scopy(msg, "Drawing ", cap); saddn(msg, n, cap); sadd(msg, " object(s) in Paint", cap);
    gui_open(A_PAINT);
    return 1;
}
int draw_busy(void) { return qh < qt; }

/* ---------- timers ---------- */
static struct { uint32_t at, every; char script[300]; } job[8];
int timer_add(int secs, int repeat, const char *script) {
    if (secs < 1 || secs > 86400 || strlen(script) >= 300) return -1;
    for (int i = 0; i < 8; i++) if (!job[i].script[0]) {
        job[i].at = ticks + secs * 100; job[i].every = repeat ? secs * 100 : 0;
        scopy(job[i].script, script, 300); return i + 1;
    }
    return -1;
}
void timer_list(char *out, int cap) {
    out[0] = 0;
    for (int i = 0; i < 8; i++) if (job[i].script[0]) {
        saddn(out, i + 1, cap); sadd(out, job[i].every ? " every " : " once: ", cap);
        for (char *p = job[i].script; *p && *p != '\n'; p++) { char c[2] = { *p, 0 }; sadd(out, c, cap); }
        sadd(out, "\n", cap);
    }
    if (!out[0]) scopy(out, "No timers", cap);
}
void agent_stop(void) { qh = qt = 0; memset(job, 0, sizeof(job)); }
static int autosave, started;
static uint32_t saved_at, saved_sum;
static uint32_t files_sum(void) {
    uint32_t h = 2166136261u;
    for (const uint8_t *p = (const uint8_t *)files, *e = p + sizeof(File) * MAX_FILES; p < e; p++) h = (h ^ *p) * 16777619u;
    return h;
}
/* once a minute, and only when something changed; disk_save never touches a disk that holds other data */
static void background(void) {
    if (!started && ticks >= 300) {                       /* the "startup" skill, shortly after boot */
        started = 1;
        int n = fs_lookup(0, "/skills/startup");
        if (n > 0 && !files[n].is_dir && !strncmp(files[n].data, "#safe", 5)) auto_start(files[n].data);
    }
    if (autosave && ticks - saved_at >= 6000) {
        saved_at = ticks;
        uint32_t h = files_sum();
        if (h == saved_sum) return;
        if (disk_save() == 1) saved_sum = h;
        else { autosave = 0; gui_toast("Autosave OFF: no disk I may write to"); }
    }
}
/* called from the main loop through auto_poll; non-zero while a picture is being painted */
int agent_poll(void) {
    static uint32_t seen;
    if (ticks == seen) return draw_busy();
    seen = ticks;
    background();
    if (qh < qt) {
        for (int k = 0; k < 30 && qh < qt; k++, qh++) paint_plot(q[qh].x, q[qh].y, q[qh].c);
        gui_redraw(); return 1;
    }
    for (int i = 0; i < 8; i++) if (job[i].script[0] && (int32_t)(ticks - job[i].at) >= 0) {
        if (!auto_start(job[i].script)) break;                  /* busy: try on the next tick */
        if (job[i].every) job[i].at = ticks + job[i].every; else job[i].script[0] = 0;
        break;
    }
    return 0;
}

/* ---------- abilities: undo, memory, taught skills, status, arithmetic ---------- */
#include "wlan.h"
#include "net.h"
static File snap[MAX_FILES];
static int have_snap;
void agent_snapshot(void) { memcpy(snap, files, sizeof(snap)); have_snap = 1; }

static const char *pre(const char *s, const char *p) { int n = strlen(p); return strncmp(s, p, n) ? 0 : s + n; }
static int note_file(const char *dir, const char *path) {
    if (fs_lookup(0, dir) < 0) fs_make(0, dir, 1);
    int n = fs_lookup(0, path);
    return n > 0 ? n : fs_make(0, path, 0);
}
static int skill_path(const char *name, int len, char *path) {
    if (len < 1 || len > 20) return 0;
    scopy(path, "/skills/", 40);
    for (int i = 0; i < len; i++) { char c[2] = { name[i], 0 }; if (c[0] == '/' || c[0] == '.' || c[0] == ' ') return 0; sadd(path, c, 40); }
    return 1;
}
/* "teach morning: open clock; draw a sun" : every step is understood now, not when it runs */
static void teach(const char *s, char *msg, int cap) {
    static char plan[1024], script[1500];
    const char *colon = contains(s, ":");
    char path[40], part[160];
    if (!colon || !skill_path(s, (int)(colon - s), path)) { scopy(msg, "Say: teach name: first step; second step", cap); return; }
    int risk = 0;
    script[0] = 0;
    for (const char *p = colon + 1; *p; ) {
        int n = 0, risky = 0, never = 0;
        while (*p == ' ') p++;
        while (*p && *p != ';') { if (n < 159) part[n++] = *p; p++; }
        if (*p == ';') p++;
        if (!n) continue;
        part[n] = 0;
        if (pre(part, "draw ")) scopy(plan, part, sizeof(plan));
        else if (!planner_plan(part, plan, sizeof(plan), &risky, &never) || never) {
            scopy(msg, "I cannot learn this step: ", cap); sadd(msg, part, cap); return;
        }
        risk |= risky;
        sadd(script, plan, sizeof(script));
        if (script[0] && script[strlen(script) - 1] != '\n') sadd(script, "\n", sizeof(script));
    }
    if (!script[0] || strlen(script) >= sizeof(script) - 1) { scopy(msg, "That is empty or too long to learn", cap); return; }
    int node = note_file("/skills", path);
    static char all[1520];
    scopy(all, risk ? "#risk\n" : "#safe\n", sizeof(all)); sadd(all, script, sizeof(all));
    if (node <= 0 || files[node].is_dir || fs_write(node, all, strlen(all)) < 0) { scopy(msg, "Cannot store the skill", cap); return; }
    scopy(msg, "Learned. Type its name to run it", cap);
}
static void list_dir(const char *path, char *msg, int cap, const char *none) {
    int d = fs_lookup(0, path);
    msg[0] = 0;
    for (int i = 0, c; d >= 0 && (c = fs_child(d, i)) >= 0; i++) { sadd(msg, files[c].name, cap); sadd(msg, " ", cap); }
    if (!msg[0]) scopy(msg, none, cap);
}
int assist(const char *in, int allowed, char *msg, int cap) {
    const char *p;
    char path[40];
    msg[0] = 0;
    if (!strcmp(in, "undo") || !strcmp(in, "anairesi")) {
        if (auto_busy()) scopy(msg, "Still working: press Esc first", cap);
        else if (!have_snap) scopy(msg, "Nothing to undo", cap);
        else { memcpy(files, snap, sizeof(snap)); have_snap = 0; scopy(msg, "Files are back to how they were before your last request", cap); }
    } else if ((p = pre(in, "remember ")) || (p = pre(in, "thymisou "))) {
        int n = note_file("/home", "/home/memory.txt");
        int ok = n > 0 && !files[n].is_dir && files[n].size + (int)strlen(p) + 1 < MAX_SIZE;
        if (ok) { fs_append(n, p, strlen(p)); fs_append(n, "\n", 1); }
        scopy(msg, ok ? "I will remember it (type save to keep it after a restart)" : "My memory file is full", cap);
    } else if (!strcmp(in, "what do you remember") || !strcmp(in, "ti thymasai")) {
        int n = fs_lookup(0, "/home/memory.txt");
        scopy(msg, n > 0 && files[n].size ? files[n].data : "Nothing yet. Say: remember ...", cap);
    } else if (!strcmp(in, "forget everything")) {
        int n = fs_lookup(0, "/home/memory.txt");
        agent_snapshot();
        if (n > 0) fs_remove(n);
        scopy(msg, "Forgotten (undo brings it back)", cap);
    } else if ((p = pre(in, "teach "))) teach(p, msg, cap);
    else if ((p = pre(in, "forget skill "))) {
        int n = skill_path(p, strlen(p), path) ? fs_lookup(0, path) : -1;
        if (n > 0) { agent_snapshot(); fs_remove(n); }
        scopy(msg, n > 0 ? "Skill removed (undo brings it back)" : "No such skill", cap);
    } else if (!strcmp(in, "autosave on")) {
        if (disk_save() == 1) { autosave = 1; saved_at = ticks; saved_sum = files_sum(); scopy(msg, "Saved. From now on changes are saved every minute", cap); }
        else scopy(msg, "There is no disk I may write to (it must be blank or already Orama OS)", cap);
    } else if (!strcmp(in, "autosave off")) { autosave = 0; scopy(msg, "Autosave OFF", cap); }
    else if ((p = pre(in, "search everywhere for ")) || (p = pre(in, "psakse pantou "))) {
        for (int i = 1; *p && i < MAX_FILES; i++)
            if (files[i].used && (contains(files[i].name, p) || (!files[i].is_dir && contains(files[i].data, p)))) {
                char full[128]; fs_path(i, full, sizeof(full)); sadd(msg, full, cap); sadd(msg, "\n", cap);
            }
        if (!msg[0]) scopy(msg, "Not found in any name or file", cap);
    } else if ((p = pre(in, "if "))) {
        /* "if /home/a.txt exists then <request>" */
        const char *mid = contains(p, " exists then ");
        char file[96];
        int len = mid ? (int)(mid - p) : 0, risky = 0, never = 0;
        static char plan[1024];
        if (len < 1 || len > 95) { scopy(msg, "Say: if /path exists then <request>", cap); return 1; }
        memcpy(file, p, len); file[len] = 0;
        const char *todo = mid + 13;
        if (fs_lookup(0, file) < 0) scopy(msg, "It does not exist, so I did nothing", cap);
        else if (!planner_plan(todo, plan, sizeof(plan), &risky, &never)) scopy(msg, "I did not understand the second part", cap);
        else if (never || (risky && !allowed)) scopy(msg, "That changes things: type full or auto first", cap);
        else { agent_snapshot(); scopy(msg, auto_start(plan) ? "It exists: running (Esc stops)" : "Still busy", cap); }
    }
    else if (!strcmp(in, "skills")) list_dir("/skills", msg, cap, "No skills yet. Say: teach name: step; step");
    else if (!strcmp(in, "status") || !strcmp(in, "katastasi")) {
        DateTime t; char s[20];
        rtc_read(&t); fmt_date(s, &t); sadd(msg, s, cap); sadd(msg, " ", cap); fmt_time(s, &t); sadd(msg, s, cap);
        int f = 0, w = 0;
        for (int i = 1; i < MAX_FILES; i++) f += files[i].used != 0;
        for (int i = 0; i < APP_COUNT; i++) w += gui_is_open(i) != 0;
        sadd(msg, "\nfiles ", cap); saddn(msg, f, cap); sadd(msg, ", open windows ", cap); saddn(msg, w, cap);
        sadd(msg, "\nRAM MB ", cap); saddn(msg, mem_kb / 1024, cap);
        sadd(msg, "\nnetwork ", cap);
        if (net.present && net.configured) { net_ip_str(net.ip, s); sadd(msg, s, cap); } else sadd(msg, "not connected", cap);
        sadd(msg, "\nwifi: ", cap); sadd(msg, wifi_msg, cap);
    } else if ((p = pre(in, "calculate ")) || (p = pre(in, "ypologise "))) {
        int e, v = calc_eval(p, 0, &e);
        if (e) scopy(msg, e == 2 ? "Division by zero" : "I can only do whole-number arithmetic: + - * / % ( )", cap);
        else { scopy(msg, "= ", cap); saddn(msg, v, cap); }
    } else if (!strcmp(in, "what can you do") || !strcmp(in, "ti mporeis na kaneis")) {
        scopy(msg, "files, apps, web, wifi, draw ..., in 10 seconds ..., teach name: ...; ..., skills, remember ..., status, calculate ..., undo, search everywhere for ..., if /x exists then ..., autosave on, teach startup: ..., full", cap);
    } else if (skill_path(in, strlen(in), path)) {
        int n = fs_lookup(0, path);
        if (n <= 0 || files[n].is_dir) return 0;
        if (pre(files[n].data, "#risk") && !allowed) scopy(msg, "This skill changes things: type full or auto first", cap);
        else { agent_snapshot(); scopy(msg, auto_start(files[n].data) ? "Running the skill (Esc stops)" : "Still busy", cap); }
    } else return 0;
    return 1;
}
