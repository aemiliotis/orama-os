#include "os.h"
#include "planner.h"
#include "planner_w.h"
#include "rules.h"

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static uint32_t fnv(const char *a, int an, const char *b, int bn) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < an; i++) h = (h ^ (uint8_t)a[i]) * 16777619u;
    for (int i = 0; i < bn; i++) h = (h ^ (uint8_t)b[i]) * 16777619u;
    return h % PL_B;
}

/* must match norm() and feats() in tools/train_planner.py */
static int classify(const char *s, int *sure) {
    static uint8_t on[PL_B];
    memset(on, 0, sizeof(on));
    for (int nw = 0; nw < 40; nw++) {
        while (*s == ' ') s++;
        if (!*s) break;
        char w[34]; int n = 0, path = *s == '/', digit = 0;
        for (; *s && *s != ' '; s++) {
            int c = lower(*s), d = c >= '0' && c <= '9';
            if (d) { if (digit) continue; c = '0'; }
            digit = d;
            if (n < 31) w[n++] = c;
        }
        if (path) { w[0] = '/'; w[1] = 'p'; n = 2; }
        on[fnv("w:", 2, w, n)] = 1;
        if (!nw) on[fnv("f:", 2, w, n)] = 1;
        char p[34]; p[0] = ' '; memcpy(p + 1, w, n); p[n + 1] = ' ';
        for (int g = 3; g <= 4; g++)
            for (int j = 0; j + g <= n + 2; j++) on[fnv(p + j, g, "", 0)] = 1;
    }
    int h[PL_H];
    for (int k = 0; k < PL_H; k++) h[k] = pl_b1[k];
    for (int i = 0; i < PL_B; i++) if (on[i]) for (int k = 0; k < PL_H; k++) h[k] += pl_w1[i * PL_H + k];
    int best = 0, top = -2000000000, second = -2000000000;
    for (int o = 0; o < PL_N; o++) {
        int z = pl_b2[o];
        for (int k = 0; k < PL_H; k++) if (h[k] > 0) z += h[k] * pl_w2[o * PL_H + k];
        if (z > top) { second = top; top = z; best = o; }
        else if (z > second) second = z;
    }
    *sure = top - second >= PL_SCALE;             /* about 73% or more against the runner-up */
    return best;
}

/* ---------- details ---------- */
/* case-insensitive search for a whole word or phrase; returns what follows it */
static const char *after(const char *s, const char *w) {
    int n = strlen(w);
    for (const char *p = s; *p; p++) {
        if (p != s && p[-1] != ' ') continue;
        int i = 0; while (i < n && lower(p[i]) == w[i]) i++;
        if (i == n && (!p[n] || p[n] == ' ')) { p += n; while (*p == ' ') p++; return p; }
    }
    return 0;
}
static int has(const char *s, const char *w) { return after(s, w) != 0; }
static const char *nth_path(const char *s, int nth, char *out, int cap) {
    for (const char *p = s; *p; p++)
        if (*p == '/' && (p == s || p[-1] == ' ') && !nth--) {
            int n = 0; while (p[n] && p[n] != ' ' && n < cap - 1) { out[n] = p[n]; n++; }
            while (n > 1 && (out[n - 1] == '.' || out[n - 1] == ',' || out[n - 1] == '?')) n--;
            out[n] = 0; return out;
        }
    return 0;
}
/* a path, or a name such as "called x" which goes under /home */
static int target(const char *s, char *out, int cap) {
    if (nth_path(s, 0, out, cap)) return 1;
    static const char *m[] = { "called", "named", "onomazetai", "me onoma", "folder for", "fakelo", "fakelos", "folder", "directory", "file", "arxeio" };
    for (int i = 0; i < 11; i++) {
        const char *p = after(s, m[i]);
        if (!p || !*p || has(p, "called") || has(p, "named")) continue;
        /* "folder inside home": the next word is not a name */
        static const char *no[] = { "in", "inside", "into", "under", "within", "at", "on", "to", "of", "the", "a", "with", "sto", "mesa" };
        int bad = 0;
        for (int k = 0; k < 14; k++) { int l = strlen(no[k]); if (!strncmp(p, no[k], l) && (!p[l] || p[l] == ' ')) bad = 1; }
        if (bad) continue;
        scopy(out, "/home/", cap);
        int n = strlen(out);
        while (*p && *p != ' ' && n < cap - 1) out[n++] = *p++;
        out[n] = 0;
        return 1;
    }
    return 0;
}
static const char *const apps[][2] = {
    { "files", "files" }, { "arxeia", "files" }, { "terminal", "term" }, { "term", "term" }, { "termatiko", "term" },
    { "editor", "edit" }, { "edit", "edit" }, { "keimenografo", "edit" }, { "calculator", "calc" }, { "calc", "calc" },
    { "arithmomixani", "calc" }, { "paint", "paint" }, { "zografiki", "paint" }, { "clock", "clock" }, { "roloi", "clock" },
    { "monitor", "monitor" }, { "settings", "settings" }, { "rythmiseis", "settings" }, { "browser", "browser" },
    { "studio", "studio" }, { "piano", "piano" }, { "snake", "snake" }, { "wifi", "wifi" },
    { "mines", "mines" }, { "minesweeper", "mines" }, { "2048", "2048" }, { "help", "help" }, { "network", "network" },
    { "tasks", "tasks" }, { "todo", "tasks" }, { "devices", "devices" } };
static const char *app_of(const char *s) {
    for (int i = 0; i < (int)(sizeof(apps) / sizeof(*apps)); i++) if (has(s, apps[i][0])) return apps[i][1];
    return 0;
}
const char *planner_app(const char *word) {
    for (int i = 0; i < (int)(sizeof(apps) / sizeof(*apps)); i++) {
        int k = 0; while (apps[i][0][k] && lower(word[k]) == apps[i][0][k]) k++;
        if (!apps[i][0][k] && !word[k]) return apps[i][1];
    }
    return 0;
}
/* the words to type: quoted, or after a marker, or what is left after the opening words */
static const char *text_of(const char *s, char *out, int cap) {
    const char *p = s;
    while (*p && *p != '"') p++;
    if (*p) { int n = 0; for (p++; *p && *p != '"' && n < cap - 1; p++) out[n++] = *p; out[n] = 0; return out; }
    static const char *m[] = { "saying", "that says", "oti", "me keimeno", "about", "note that" };
    for (int i = 0; i < 6; i++) if ((p = after(s, m[i])) && *p) { scopy(out, p, cap); return out; }
    static const char *skip[] = { "please", "now", "tora", "se", "parakalo", "can", "you", "write", "type", "jot", "down", "take", "compose",
        "a", "an", "the", "note", "letter", "message", "grapse", "pliktrologise", "simeiose", "kratise", "simeiosi", "ena", "enan",
        "simeioma", "mou", "sto", "editor", "in" };
    p = s;
    for (;;) {
        int hit = 0;
        for (int i = 0; i < (int)(sizeof(skip) / sizeof(*skip)) && !hit; i++) {
            int n = strlen(skip[i]), k = 0;
            while (k < n && lower(p[k]) == skip[i][k]) k++;
            if (k == n && p[n] == ' ') { p += n + 1; while (*p == ' ') p++; hit = 1; }
        }
        if (!hit) break;
    }
    scopy(out, p, cap); return out;
}
/* "content" of a file write: after "with"/"containing", or between the verb and "to /path" */
static int content_of(const char *s, char *out, int cap) {
    static const char *m[] = { "me periexomeno", "me keimeno", "containing", "with content", "with", "na grafei", "pou na leei", "should say", "to contain" };
    const char *p;
    for (int i = 0; i < 9; i++) if ((p = after(s, m[i])) && *p) { scopy(out, p, cap); return 1; }
    static const char *verb[] = { "words", "text", "write", "save", "store", "put", "grapse", "apothikeuse", "vale",
        "insert", "record", "dump", "perase", "sose", "kataxorise" };
    for (int i = 0; i < 15; i++) {
        if (!(p = after(s, verb[i]))) continue;
        int n = 0;
        static const char *end[] = { " to /", " sto /", " in /", " into ", " sto arxeio", " to the file", " in the file", " mesa sto", " inside " };
        for (; p[n] && n < cap - 1; n++) {
            int stop = 0;
            for (int e = 0; e < 9; e++) if (!strncmp(p + n, end[e], strlen(end[e]))) stop = 1;
            if (stop) break;
            out[n] = p[n];
        }
        out[n] = 0;
        return n > 0 && p[n];
    }
    return 0;
}

static void line(char *d, int cap, const char *a, const char *b) { sadd(d, a, cap); sadd(d, b, cap); sadd(d, "\n", cap); }
static void term(char *d, int cap, const char *cmd) {
    line(d, cap, "open term", ""); line(d, cap, "wait 300", ""); line(d, cap, "type ", cmd); line(d, cap, "press enter", ""); line(d, cap, "wait 300", "");
}
static void why(char *d, int cap, const char *r) { line(d, cap, "#> ", r); }

static int command_of(const char *s, char *cmd, int cap) {
    static const char *run[] = { "tin entoli", "the command", "run", "execute", "trekse", "ektelese", "do a", "na do to" };
    for (int i = 0; i < 8; i++) { const char *p = after(s, run[i]); if (p && *p) { scopy(cmd, p, cap); return 1; } }
    static const char *k[][2] = { { "date", "date" }, { "imerominia", "date" }, { "time", "time" }, { "ora", "time" },
        { "memory", "mem" }, { "mnimi", "mem" }, { "disk", "df" }, { "uptime", "uptime" }, { "processes", "ps" }, { "who", "whoami" },
        { "diergasies", "ps" }, { "programs", "ps" }, { "tasks", "ps" }, { "trexei", "ps" }, { "user", "whoami" }, { "xristis", "whoami" },
        { "ram", "mem" }, { "xoros", "df" }, { "xoron", "df" }, { "space", "df" }, { "running", "uptime" }, { "day", "date" }, { "mera", "date" } };
    for (int i = 0; i < (int)(sizeof(k) / sizeof(*k)); i++) if (has(s, k[i][0])) { scopy(cmd, k[i][1], cap); return 1; }
    return 0;
}
static int harmless(const char *c) {
    static const char *ok[] = { "ls", "cat", "pwd", "tree", "date", "time", "uptime", "mem", "df", "ps", "whoami", "ver", "cal", "du" };
    if (contains(c, ">") || contains(c, ";")) return 0;
    for (int i = 0; i < 14; i++) { int n = strlen(ok[i]); if (!strncmp(c, ok[i], n) && (!c[n] || c[n] == ' ')) return 1; }
    return 0;
}

static int step(const char *s, char *d, int cap, int *risky, int *never) {
    int sure, in = classify(s, &sure);
    if (!sure || in == I_NONE) return 0;
    char a[96], b[96], t[160], c[256];
    const char *app = app_of(s), *p;
    switch (in) {
    case I_OPEN:
        if (!app) return 0;
        why(d, cap, "Thelei efarmogi: tin anoigo"); line(d, cap, "open ", app); line(d, cap, "wait 300", ""); break;
    case I_CLOSE:
        if (!app) return 0;
        why(d, cap, "Teleiose me to parathyro: to kleino"); line(d, cap, "close ", app); break;
    case I_NOTE:
        if (!*text_of(s, t, sizeof(t))) return 0;
        why(d, cap, "Keimeno: anoigo ton Editor kai to grafo"); line(d, cap, "open edit", ""); line(d, cap, "wait 400", ""); line(d, cap, "type ", t); break;
    case I_COMMAND:
        if (!command_of(s, c, sizeof(c))) return 0;
        if (!harmless(c)) *risky = 1;
        if (contains(c, "reboot") || contains(c, "shutdown")) *never = 1;
        why(d, cap, "Entoli systimatos: Terminal"); term(d, cap, c); break;
    case I_MKDIR:
        if (!target(s, a, sizeof(a))) return 0;
        why(d, cap, "Neos fakelos: mkdir sto Terminal"); scopy(c, "mkdir ", sizeof(c)); sadd(c, a, sizeof(c)); term(d, cap, c); break;
    case I_WRITEFILE:
        if (!target(s, a, sizeof(a)) || !content_of(s, t, sizeof(t))) return 0;
        *risky = 1;
        why(d, cap, "Grafei arxeio (mporei na antikatastisei)");
        scopy(c, "write ", sizeof(c)); sadd(c, a, sizeof(c)); sadd(c, " ", sizeof(c)); sadd(c, t, sizeof(c)); term(d, cap, c); break;
    case I_READ: case I_DELETE:
        if (!target(s, a, sizeof(a))) return 0;
        if (in == I_DELETE) { *risky = 1; why(d, cap, "DIAGRAFI: elegxe to prin patiseis Run"); }
        else why(d, cap, "Thelei na dei arxeio: cat");
        scopy(c, in == I_DELETE ? "rm " : "cat ", sizeof(c)); sadd(c, a, sizeof(c)); term(d, cap, c); break;
    case I_LIST:
        if (!nth_path(s, 0, a, sizeof(a))) scopy(a, "/home", sizeof(a));
        why(d, cap, "Lista arxeion: ls"); scopy(c, "ls ", sizeof(c)); sadd(c, a, sizeof(c)); term(d, cap, c); break;
    case I_COPY: case I_MOVE:
        if (!nth_path(s, 0, a, sizeof(a)) || !nth_path(s, 1, b, sizeof(b))) return 0;
        *risky = 1;
        why(d, cap, in == I_COPY ? "Antigrafo: cp apo to proto sto deutero" : "Metakinisi: mv apo to proto sto deutero");
        scopy(c, in == I_COPY ? "cp " : "mv ", sizeof(c)); sadd(c, a, sizeof(c)); sadd(c, " ", sizeof(c)); sadd(c, b, sizeof(c)); term(d, cap, c); break;
    case I_THEME: {
        const char *th = has(s, "blueprint") ? "Blueprint" : has(s, "circuit") ? "Circuit" : has(s, "kiln") ? "Kiln"
                       : has(s, "carbon") || has(s, "dark") || has(s, "night") || has(s, "skouro") || has(s, "skoteino") ? "Carbon" : 0;
        if (!th) return 0;
        why(d, cap, "Allagi emfanisis"); line(d, cap, "theme ", th); break; }
    case I_WAIT: {
        int v = 0; for (p = s; *p && !(*p >= '0' && *p <= '9'); p++);
        while (*p >= '0' && *p <= '9' && v < 100000) v = v * 10 + *p++ - '0';
        if (!v) return 0;
        if (!has(s, "ms")) v *= 1000;
        if (v > 9999) v = 9999;
        char num[12]; itoa(v, num); why(d, cap, "Pausi"); line(d, cap, "wait ", num); break; }
    case I_CALC: {
        int n = 0;
        for (p = s; *p && n < 60; p++) if (contains("0123456789+-*/().", (char[]){ *p, 0 })) t[n++] = *p;
        t[n] = 0;
        if (!n) return 0;
        why(d, cap, "Praxi: Calculator"); line(d, cap, "open calc", ""); line(d, cap, "wait 300", ""); line(d, cap, "type ", t); line(d, cap, "press enter", ""); break; }
    case I_DRAW:
        why(d, cap, "Zografiki: trigono me to pontiki"); line(d, cap, "open paint", ""); line(d, cap, "wait 400", "");
        line(d, cap, "drag 180 300 300 140", ""); line(d, cap, "drag 300 140 420 300", ""); line(d, cap, "drag 420 300 180 300", ""); break;
    case I_BROWSE: {
        for (p = s; *p;) {                      /* first word with a dot in it */
            int n = 0, dot = 0;
            while (p[n] && p[n] != ' ') { if (p[n] == '.' && p[n + 1] && p[n + 1] != ' ') dot = 1; n++; }
            if (dot && n < (int)sizeof(a)) { memcpy(a, p, n); a[n] = 0; break; }
            p += n; while (*p == ' ') p++;
        }
        if (!*p) return 0;
        why(d, cap, "Istoselida: browser"); line(d, cap, "browse ", a); break; }
    case I_PRESS:
        p = has(s, "enter") ? "enter" : has(s, "esc") || has(s, "escape") ? "esc" : has(s, "backspace") ? "backspace" : 0;
        if (!p) return 0;
        *risky = 1; why(d, cap, "Patima pliktrou"); line(d, cap, "press ", p); break;
    default: return 0;
    }
    return 1;
}

static int memchr_space(const char *p, int n) { while (n--) if (*p++ == ' ') return 1; return 0; }
/* words that may start a new step after "and", "then", "kai", "meta", "," or ";" */
#define NEWER 81                        /* index of "append" in the list below */
static int starts_step(const char *p) {          /* 0 = no, else its place; above NEWER = added for the rules */
    static const char *v[] = { "open", "close", "write", "type", "run", "make", "create", "read", "show", "list", "delete", "remove", "copy",
        "move", "rename", "set", "switch", "wait", "pause", "calculate", "compute", "draw", "go", "visit", "browse", "press", "take",
        "anoixe", "anoikse", "kleise", "klise", "grapse", "trekse", "ftiakse", "dimiourgise", "diavase", "deixe", "svise", "diegrapse",
        "antigrapse", "metakinise", "metonomase", "vale", "allakse", "perimene", "ypologise", "zografise", "pigaine", "mpes", "patise",
        "pliktrologise", "simeiose", "lista", "launch", "start", "quit", "exit", "save", "store", "execute", "display",
        "erase", "trash", "duplicate", "clone", "hit", "tap", "sketch", "paint", "ksekina", "termatise", "apothikeuse", "sbise", "petakse",
        "kopiare", "metefere", "emfanise", "ektelese", "kane", "sxediase", "xtypa",
        "append", "prosthese", "add", "find", "vres", "search", "count", "sort", "backup", "ping", "download", "fetch", "click",
        "double", "drag", "notify", "beep", "empty", "clear", "build", "put", "look", "grep" };
    for (int i = 0; i < (int)(sizeof(v) / sizeof(*v)); i++) {
        int n = strlen(v[i]), k = 0;
        while (k < n && lower(p[k]) == v[i][k]) k++;
        if (k == n && (!p[n] || p[n] == ' ')) return i + 1;

    }
    return 0;
}
/* length of a separator at p when a new step follows it, else 0 */
static int split_at(const char *p, const char *part, int len) {
    static const char *sep[] = { " and then ", " and after that ", " kai meta ", " then ", " and ", " kai ", " meta ", ", then ", ", meta ", ", and ", ", kai ", ", ", "; " };
    for (int i = 0; i < 13; i++) {
        int n = strlen(sep[i]);
        if (!strncmp(p, sep[i], n) && starts_step(p + n)) {
            /* "in home, make a folder": the place belongs to what follows */
            if (sep[i][0] == ',' && (!strncmp(part, "in ", 3) || !strncmp(part, "inside ", 7) || !strncmp(part, "under ", 6))
                && !memchr_space(part + 8, len > 8 ? len - 8 : 0)) continue;
            const char *q = p + n;                  /* "open and read /x" is one step */
            if ((!strncmp(q, "read", 4) || !strncmp(q, "diavase", 7)) && !memchr_space(part, len)
                && (!strncmp(part, "open", 4) || !strncmp(part, "anoixe", 6) || !strncmp(part, "anoikse", 7))) continue;
            /* "open piano and paint" names two apps, it does not ask for a drawing */
            if (!strncmp(q, "paint", 5) && !q[5] && (!strncmp(part, "open ", 5) || !strncmp(part, "close ", 6))) continue;
            /* "a note saying: open it and find the keys" is text, not a new step */
            if (starts_step(q) > NEWER) {
                char head[200]; memcpy(head, part, len); head[len] = 0;
                if (has(head, "saying") || has(head, "that says") || has(head, "note that") || has(head, "oti")) continue;
            }
            return n;
        }
    }
    return 0;
}

static char missed[64];
const char *planner_miss(void) { return missed; }
int planner_plan(const char *phrase, char *script, int cap, int *risky, int *never) {
    char part[200];
    Ctx ctx = { "", "", 0 };
    int n = 0, quoted = 0, steps = 0;
    script[0] = 0; *risky = *never = 0; missed[0] = 0;
    for (const char *p = phrase;; ) {
        int sep = quoted || !*p ? 0 : split_at(p, part, n);
        if (!*p || sep) {
            while (n && (part[n - 1] == ' ' || part[n - 1] == '.')) n--;
            part[n] = 0;
            const char *s = part; while (*s == ' ') s++;
            if (*s) {
                int times = 1, end = n;                /* "... 3 times", "... twice" */
                if (end > 6 && !strcmp(part + end - 6, " twice")) { times = 2; part[end - 6] = 0; }
                else if (end > 8 && !strcmp(part + end - 6, " times") && part[end - 7] >= '1' && part[end - 7] <= '9' && part[end - 8] == ' ') {
                    times = part[end - 7] - '0'; part[end - 8] = 0;
                }
                int before = strlen(script);
                int r = rules_step(s, &ctx, script, cap, risky, never);
                /* the reasoner first; where it is only unsure the older intent model still gets a say */
                if (r == 0) r = reason_step(s, &ctx, script, cap, risky, never);
                if (r == 0) r = step(s, script, cap, risky, never);
                if (r <= 0) { scopy(missed, s, sizeof(missed)); script[0] = 0; return 0; }
                rules_remember(&ctx, script + before);
                if (times > 1) {
                    static char once[1024];
                    if (strlen(script + before) >= sizeof(once)) { script[0] = 0; return 0; }
                    scopy(once, script + before, sizeof(once));
                    while (--times) sadd(script, once, cap);
                }
                steps++;
            }
            n = 0;
            if (!*p) break;
            p += sep; continue;
        }
        if (*p == '"') quoted = !quoted;
        if (n < (int)sizeof(part) - 1) part[n++] = *p;
        p++;
    }
    if ((int)strlen(script) >= cap - 1) { script[0] = 0; return 0; }   /* never run a cut-off plan */
    return steps > 0;
}
