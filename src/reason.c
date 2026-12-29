/* The reasoner: a 3 MB network (reason.bin, trained by tools/train_reason.py) says what a sentence wants
   and what each word is. The code below then checks that against the files that really exist.
   If anything does not add up, no step is written. */
#include "os.h"
#include "rules.h"
#include "reason_ids.h"
#include "actions.h"

__asm__(".section .rodata\n.balign 4\n.globl reason_blob\nreason_blob:\n.incbin \"src/reason.bin\"\n.previous\n");
extern const uint8_t reason_blob[];
#define PAD(n) (((n) + 3) & ~3)
typedef struct { const int8_t *w1, *w2; const int32_t *b1, *b2; } Net;
static Net net(const uint8_t **p, int no) {
    Net n;
    n.w1 = (const int8_t *)*p; *p += R_B * R_H;
    n.b1 = (const int32_t *)*p; *p += R_H * 4;
    n.w2 = (const int8_t *)*p; *p += R_H * no;
    *p += PAD(R_H * no) - R_H * no;
    n.b2 = (const int32_t *)*p; *p += no * 4;
    return n;
}
static int run(const Net *n, const uint32_t *f, int nf, int no, int *margin) {
    int h[R_H], best = 0, top = -2000000000, second = -2000000000;
    for (int k = 0; k < R_H; k++) h[k] = n->b1[k];
    for (int i = 0; i < nf; i++) for (int k = 0; k < R_H; k++) h[k] += n->w1[f[i] * R_H + k];
    for (int o = 0; o < no; o++) {
        int z = n->b2[o];
        for (int k = 0; k < R_H; k++) if (h[k] > 0) z += h[k] * n->w2[k * no + o];
        if (z > top) { second = top; top = z; best = o; } else if (z > second) second = z;
    }
    if (margin) *margin = top - second;
    return best;
}

#define MW 30
static char raw[240], low_[240], *W[MW], *L[MW];
static int N, known_[MW], tag[MW];
static const char *F[MW];                  /* what the network reads */
static const uint8_t *vocab;
static uint32_t H0(const char *s, uint32_t h) { while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }
static uint32_t feat(const char *a, const char *b, const char *c) { return H0(c, H0(b, H0(a, 2166136261u))) % R_B; }
static const char *shape(const char *w, char *o) {
    o[0] = '?'; o[1] = 0;
    if (w[0] == '/') sadd(o, "/", 8);
    if (contains(w, ".")) sadd(o, ".", 8);
    if (w[0] >= '0' && w[0] <= '9') sadd(o, "0", 8);
    return o;
}
static char sh[MW][8];
static const char *g(int k) { return k < 0 || k >= N ? "^" : F[k] != L[k] || known_[k] ? F[k] : sh[k]; }
static int is(const char *w, const char *list) {             /* list: " a b c " */
    int n = strlen(w);
    for (const char *p = list; *p; p++)
        if (*p == ' ' && !strncmp(p + 1, w, n) && p[n + 1] == ' ') return 1;
    return 0;
}
static void tokenize(const char *s) {
    scopy(raw, s, sizeof(raw)); N = 0;
    for (char *p = raw; *p && N < MW; ) {
        while (*p == ' ') *p++ = 0;
        if (!*p) break;
        W[N++] = p;
        while (*p && *p != ' ') p++;
    }
    int o = 0;
    for (int i = 0; i < N; i++) {
        int n = strlen(W[i]);
        while (n > 1 && (W[i][n - 1] == '.' || W[i][n - 1] == ',' || W[i][n - 1] == '?' || W[i][n - 1] == '!')) W[i][--n] = 0;
        L[i] = low_ + o;
        for (int k = 0; k <= n; k++) { int c = W[i][k]; low_[o++] = c >= 'A' && c <= 'Z' ? c + 32 : c; }
        int v = H0(L[i], 2166136261u) % 65536;
        known_[i] = (vocab[v >> 3] >> (v & 7)) & 1;
        shape(L[i], sh[i]);
        F[i] = L[i];                                         /* is it the name of something that exists? */
        int ln = strlen(L[i]);
        if (strcmp(L[i], "home") && strcmp(L[i], "it"))
            for (int k = 1; k < MAX_FILES; k++) {
                if (!files[k].used) continue;
                const char *f = files[k].name;
                if (!strcmp(f, W[i]) || (!files[k].is_dir && !strncmp(f, W[i], ln) && f[ln] == '.')) { F[i] = files[k].is_dir ? "<dir>" : "<file>"; break; }
            }
    }
}
static int sentence(const Net *n, int *margin) {
    uint32_t f[4 * MW]; int m = 0;
    for (int i = 0; i < N; i++) f[m++] = feat("w:", g(i), "");
    for (int i = 0; i <= N; i++) {                           /* pairs, with the start and the end */
        char a[64] = "x:"; sadd(a, i ? g(i - 1) : "^", 64); sadd(a, " ", 64);
        f[m++] = feat(a, i < N ? g(i) : "$", "");
    }
    for (int i = 0; i + 2 < N; i++) { char a[64] = "y:"; sadd(a, g(i), 64); sadd(a, " ", 64); f[m++] = feat(a, g(i + 2), ""); }
    f[m++] = feat("h:", g(0), "");
    return run(n, f, m, R_NI, margin);
}
static void words(const Net *n) {
    static const char *const d[] = { "0:", "1:", "2:", "3:", "4:", "5:", "6:" };
    static const char *const dn[] = { "-3:", "-2:", "-1:", "0:", "1:", "2:", "3:" };
    (void)d;
    for (int i = 0; i < N; i++) {
        uint32_t f[16]; int m = 0;
        for (int k = 0; k < 7; k++) f[m++] = feat(dn[k], g(i + k - 3), "");
        static const int pr[4][2] = { { -1, 0 }, { 0, 1 }, { -2, -1 }, { 1, 2 } };
        static const char *const pn[] = { "a:", "b:", "c:", "d:" };
        for (int k = 0; k < 4; k++) { char a[64] = ""; sadd(a, pn[k], 64); sadd(a, g(i + pr[k][0]), 64); sadd(a, " ", 64); f[m++] = feat(a, g(i + pr[k][1]), ""); }
        f[m++] = feat("s:", sh[i] + 1, "");
        const char *p = "-";
        for (int k = i - 1; k >= 0; k--) if (is(L[k], " in inside into under within at to on sto of from with as se ")) { p = L[k]; break; }
        f[m++] = feat("p:", p, "");
        f[m++] = feat("f:", F[0] != L[0] || known_[0] ? F[0] : "?", "");
        char num[4] = { '0' + (i < 3 ? i : 3), 0 };
        f[m++] = feat("i:", num, "");
        tag[i] = run(n, f, m, R_NT, 0);
    }
}

/* ---------- checking against the real files ---------- */
static const char *plan_so_far;
static int made(const char *path) {                          /* an earlier step of this plan makes it */
    int n = strlen(path);
    for (const char *p = plan_so_far; *p; p++)
        if (!strncmp(p, "mkdir ", 6) && !strncmp(p + 6, path, n) && p[6 + n] == '\n') return 1;
    return 0;
}
static int is_dir(const char *path) { int f = fs_lookup(0, path); return f >= 0 ? files[f].is_dir : made(path); }
static void join(char *o, const char *dir, const char *name) {
    if (name[0] == '/') { scopy(o, name, 96); return; }
    scopy(o, dir, 96); if (strcmp(dir, "/")) sadd(o, "/", 96); sadd(o, name, 96);
}
/* a folder said by name: under base, under /home, under /, or the only one with that name */
static int folder(const char *name, const char *base, Ctx *c, char *o) {
    if (!strcmp(name, "there") || !strcmp(name, "it")) { scopy(o, c->dir, 96); return c->dir[0] != 0; }
    if (!strcmp(name, "home")) { scopy(o, "/home", 96); return 1; }
    join(o, base[0] ? base : "/home", name);
    if (is_dir(o)) return 1;
    if (base[0]) return 0;
    join(o, "/", name);
    if (is_dir(o)) return 1;
    int found = -1, count = 0;
    for (int i = 1; i < MAX_FILES; i++) if (files[i].used && files[i].is_dir && !strcmp(files[i].name, name)) found = i, count++;
    if (count == 1) fs_path(found, o, 96);
    return count == 1;
}
/* an existing file or folder. "notes" finds notes.txt when only one thing can be meant */
static int thing(const char *name, const char *base, Ctx *c, char *o) {
    if (!strcmp(name, "it")) { scopy(o, c->file[0] ? c->file : c->dir, 96); return o[0] != 0; }
    join(o, base[0] ? base : "/home", name);
    if (fs_lookup(0, o) >= 0) return 1;
    if (name[0] == '/') return 0;
    int found = -1, count = 0, ln = strlen(name), at = base[0] ? fs_lookup(0, base) : -1;
    for (int pass = 0; pass < 2 && !count; pass++)
        for (int i = 1; i < MAX_FILES; i++) {
            if (!files[i].used || (at >= 0 && files[i].parent != at)) continue;
            const char *f = files[i].name;
            if (pass == 0 ? !strcmp(f, name) : !strncmp(f, name, ln) && f[ln] == '.') found = i, count++;
        }
    if (count == 1) fs_path(found, o, 96);
    return count == 1;
}

/* one catalogue action: write its steps */
static int act(const Action *a, char *d, int cap, int *risky, int *never) {
    sadd(d, "#> ", cap);
    const char *nl = a->script; while (*nl && *nl != '\n') nl++;
    char first[64]; int n = nl - a->script; if (n > 63) n = 63; memcpy(first, a->script, n); first[n] = 0;
    sadd(d, first, cap); sadd(d, "\n", cap); sadd(d, a->script, cap); sadd(d, "\nwait 300\n", cap);
    if (contains(a->flags, "R")) *risky = 1;
    if (contains(a->flags, "N")) *never = 1;
    return 1;
}
/* said exactly as in the catalogue, apart from polite words: no network needed */
static int exact(void) {
    int s = 0, e = N;
    while (s < e && is(L[s], " please can could would you hey now ok just ")) s++;
    while (e > s && is(L[e - 1], " please now thanks ")) e--;
    char q[244] = "|";
    for (int i = s; i < e; i++) { if (i > s) sadd(q, " ", sizeof(q)); sadd(q, L[i], sizeof(q)); }
    sadd(q, "|", sizeof(q));
    for (int k = 0; k < (int)(sizeof(actions) / sizeof(*actions)); k++)
        if (contains(actions[k].phrases, q)) return k;
    return -1;
}

int reason_step(const char *part, Ctx *c, char *d, int cap, int *risky, int *never) {
    const uint8_t *p = reason_blob;
    Net ni = net(&p, R_NI), nt = net(&p, R_NT);
    vocab = p;
    if (strlen(part) >= sizeof(raw) - 1 || contains(part, "\"")) return 0;
    tokenize(part);
    if (!N || N >= MW) return 0;
    int k = exact();
    if (k >= 0) return act(&actions[k], d, cap, risky, never);
    int margin, in = sentence(&ni, &margin);
    if (in == R_NONE || margin < R_SCALE_I) return 0;        /* not sure enough */
    words(&nt);
    plan_so_far = d;
    const char *name = 0, *dest = 0, *arg = 0, *place[3];
    int np = 0, names = 0, unknown = 0, t0 = -1, t1 = -1;
    for (int i = 0; i < N; i++) {
        if (tag[i] == T_NAME) name = W[i], names++;
        else if (tag[i] == T_PLACE) { if (np == 3) return 0; place[np++] = W[i]; }
        else if (tag[i] == T_DEST) { if (dest) return 0; dest = W[i]; }
        else if (tag[i] == T_ARG) { if (arg) return 0; arg = W[i]; }
        else if (tag[i] == T_TEXT) { if (t0 >= 0 && t1 != i - 1) return 0; if (t0 < 0) t0 = i; t1 = i; }
        else {                                               /* an ordinary word */
            if (is(L[i], " not dont don't never no nothing without except unless den min mhn ")) return -1;
            if (!known_[i]) unknown++;
            /* "in programs" read as an ordinary word would put the thing in the wrong place */
            if (i && is(L[i - 1], " in inside into under within from to on sto ")) {
                for (int f = 1; f < MAX_FILES; f++) if (files[f].used && !strcmp(files[f].name, L[i])) return 0;
            }
        }
    }
    if (names > 1) return 0;
    char base[96] = "", a[96], b[96], cmd[220];
    for (int k = np - 1; k >= 0; k--) {                      /* the last place said is the outer one */
        char o[96];
        if (!folder(place[k], base, c, o)) return 0;
        scopy(base, o, 96);
    }
    if (in >= R_ACT0) {                                      /* a catalogue action: it takes no names or text */
        const Action *a = &actions[in - R_ACT0];
        int said = 0;
        for (int i = 0; i < N; i++) said |= is(L[i], a->must);
        if (!said || name || dest || np || t0 >= 0 || unknown > (contains(a->flags, "N") ? 0 : 1)) return 0;
        return act(a, d, cap, risky, never);
    }
    int files_in = in == R_CD || in == R_UNIQ || in == R_TAC || in == R_NL || in == R_MKDIR || in == R_TOUCH || in == R_RM || in == R_CAT || in == R_LS || in == R_WRITE || in == R_APPEND
        || in == R_CP || in == R_MV || in == R_RENAME || in == R_GREP || in == R_WC || in == R_SORT || in == R_HEAD || in == R_TAIL
        || in == R_RUN || in == R_EDIT;
    if (!files_in && (name || np || dest || t0 >= 0)) return 0;      /* something was said that would be ignored */
    if ((in != R_CP && in != R_MV && in != R_RENAME && dest) || (in != R_WRITE && in != R_APPEND && in != R_GREP && t0 >= 0)) return 0;
    /* words never met: tolerated only when nothing can be changed by a mistake */
    int looks_only = in == R_CAT || in == R_LS || in == R_OPEN || in == R_WC || in == R_DF || in == R_MEM || in == R_PS || in == R_DATE || in == R_TIME;
    if (unknown > (looks_only ? 2 : 0)) return 0;
    /* a new file or folder must have been called one */
    if ((in == R_MKDIR || in == R_TOUCH) && !(name && contains(name, "."))) {
        int said = 0;
        for (int i = 0; i < N; i++) said |= is(L[i], " folder directory dir file document fakelo fakelos arxeio mkdir touch ");
        if (!said) return 0;
    }
    const char *verb = r_names[in];
    cmd[0] = 0;
    switch (in) {
    case R_MKDIR: case R_TOUCH:
        if (!name || arg) return 0;
        join(a, base[0] ? base : "/home", name);
        if (fs_lookup(0, a) >= 0 || strlen(name) >= MAX_NAME) return 0;       /* already there */
        break;
    case R_CD:
        if (name && !np) { if (!folder(name, base, c, a)) return 0; }
        else if (np && !name) scopy(a, base, 96);
        else return 0;
        break;
    case R_LS:
        if (name ? !folder(name, base, c, a) : 0) return 0;
        if (!name) scopy(a, base[0] ? base : "/home", 96);
        break;
    case R_WRITE: case R_APPEND:
        if (!name || t0 < 0) return 0;
        if (!thing(name, base, c, a)) {
            if (!contains(name, ".") || name[0] == '/') return 0;
            join(a, base[0] ? base : "/home", name);
        }
        if (is_dir(a)) return 0;
        break;
    case R_GREP:
        if (!name || t0 < 0 || t0 != t1 || !thing(name, base, c, a) || is_dir(a)) return 0;
        break;
    case R_UNIQ: case R_TAC: case R_NL: case R_RM: case R_CAT: case R_WC: case R_SORT: case R_HEAD: case R_TAIL: case R_RUN: case R_EDIT: case R_CP: case R_MV: case R_RENAME: {
        if (!name || !thing(name, base, c, a)) return 0;
        int f = fs_lookup(0, a);
        if (f <= 0 || !strcmp(a, "/home")) return 0;
        if (files[f].is_dir && (in == R_RM ? fs_count(f) : in != R_MV && in != R_RENAME)) return 0;
        if (in == R_CP || in == R_MV) {
            char o[96];
            if (!dest || !folder(dest, "", c, o)) return 0;
            join(b, o, files[f].name);
            if (fs_lookup(0, b) >= 0) return 0;                     /* never write over a file */
        }
        if (in == R_RENAME) {
            if (!dest || contains(dest, "/") || strlen(dest) >= MAX_NAME) return 0;
            scopy(b, a, 96); int n = strlen(b); while (n && b[n - 1] != '/') n--; b[n] = 0; sadd(b, dest, 96);
            if (fs_lookup(0, b) >= 0) return 0;
            verb = "mv";
        }
        break; }
    case R_OPEN: case R_CLOSE: {
        const char *app = arg ? planner_app(arg) : 0;
        if (!app) return 0;
        sadd(d, "#> ", cap); sadd(d, verb, cap); sadd(d, " ", cap); sadd(d, app, cap); sadd(d, "\n", cap);
        sadd(d, verb, cap); sadd(d, " ", cap); sadd(d, app, cap); sadd(d, "\nwait 300\n", cap);
        return 1; }
    case R_THEME: case R_BROWSE: {
        if (!arg) return 0;
        const char *v = arg;
        if (in == R_THEME) v = is(arg, " blueprint ") ? "Blueprint" : is(arg, " circuit ") ? "Circuit" : is(arg, " kiln ") ? "Kiln"
                             : is(arg, " carbon dark ") ? "Carbon" : 0;
        if (!v) return 0;
        sadd(d, "#> ", cap); sadd(d, verb, cap); sadd(d, "\n", cap); sadd(d, verb, cap); sadd(d, " ", cap); sadd(d, v, cap); sadd(d, "\n", cap);
        return 1; }
    case R_PING: case R_NSLOOKUP: case R_WGET: case R_FIND:
        if (!arg || !contains(arg, ".")) return 0;
        scopy(a, arg, 96);
        break;
    default:
        if (arg) return 0;
        break;
    }
    scopy(cmd, verb, sizeof(cmd));
    if (files_in && in != R_GREP) { sadd(cmd, " ", 220); sadd(cmd, a, 220); }
    if (in == R_CP || in == R_MV || in == R_RENAME) { sadd(cmd, " ", 220); sadd(cmd, b, 220); }
    if (t0 >= 0) {
        if (in != R_GREP) sadd(cmd, " ", 220); else sadd(cmd, " ", 220);
        for (int i = t0; i <= t1; i++) { if (i > t0) sadd(cmd, " ", 220); sadd(cmd, W[i], 220); }
        if (in == R_GREP) { sadd(cmd, " ", 220); sadd(cmd, a, 220); }
    }
    if (!files_in && arg) { sadd(cmd, " ", 220); sadd(cmd, a, 220); }
    if (in == R_RM || in == R_WRITE || in == R_APPEND || in == R_CP || in == R_MV || in == R_RENAME || in == R_RUN || in == R_WGET
        || in == R_SAVE || in == R_REBOOT || in == R_SHUTDOWN) *risky = 1;
    if (in == R_REBOOT || in == R_SHUTDOWN || in == R_RM || in == R_WRITE) *never = 1;   
    return rules_command(d, cap, cmd) ? 1 : -1;
}
