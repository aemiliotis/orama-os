/* Terminal, shell commands, integer expression evaluator and a small BASIC */
#include "os.h"
#include "net.h"
#include "pci.h"
#include "web.h"
#include "wlan.h"

/* ---------- expressions: + - * / % ( ) = < > <= >= <> and variables A-Z ---------- */
static const char *ep;
static const int *evars;
static int eerr, depth;
static int expr(void);
static void sp(void) { while (*ep == ' ') ep++; }
static int factor(void) {
    sp();
    if (++depth > 40) { eerr = 1; depth--; return 0; }
    int v = 0;
    if (*ep == '-') { ep++; v = (int)(0u - (unsigned)factor()); }
    else if (*ep == '(') { ep++; v = expr(); sp(); if (*ep == ')') ep++; else eerr = 1; }
    else if (*ep >= '0' && *ep <= '9') { while (*ep >= '0' && *ep <= '9') v = (int)((unsigned)v * 10 + (*ep++ - '0')); }
    else if (evars && (*ep | 32) >= 'a' && (*ep | 32) <= 'z') v = evars[(*ep++ | 32) - 'a'];
    else eerr = 1;
    depth--;
    return v;
}
static int term(void) {
    int v = factor();
    for (;;) {
        sp();
        char o = *ep;
        if (o != '*' && o != '/' && o != '%') return v;
        ep++;
        int r = factor();
        if (o == '*') v = (int)((unsigned)v * (unsigned)r);
        else if (r == 0) eerr = 2;
        else if (r == -1) v = o == '/' ? (int)(0u - (unsigned)v) : 0;   /* avoids INT_MIN fault */
        else v = o == '/' ? v / r : v % r;
    }
}
static int sum(void) {
    int v = term();
    for (;;) {
        sp();
        if (*ep == '+') { ep++; v = (int)((unsigned)v + (unsigned)term()); }
        else if (*ep == '-') { ep++; v = (int)((unsigned)v - (unsigned)term()); }
        else return v;
    }
}
static int expr(void) {
    int v = sum();
    sp();
    char a = *ep, b = a ? ep[1] : 0;
    if (a == '=') { ep++; return v == sum(); }
    if (a == '<') { ep += (b == '=' || b == '>') ? 2 : 1; int r = sum(); return b == '=' ? v <= r : b == '>' ? v != r : v < r; }
    if (a == '>') { ep += b == '=' ? 2 : 1; int r = sum(); return b == '=' ? v >= r : v > r; }
    return v;
}
int calc_eval(const char *s, const int *vars, int *err) {
    ep = s; evars = vars; eerr = 0; depth = 0;
    int v = expr();
    sp();
    if (*ep && !eerr) eerr = 1;
    if (err) *err = eerr;
    return v;
}

/* ---------- terminal output ---------- */
#define ROWS 200
#define COLS 96
static char out[ROWS][COLS];
static int row, col, scroll;
static char line[COLS], hist[16][COLS];
static int len, hn, hpos, cwd;

static void nl(void) {
    if (row < ROWS - 1) row++;
    else memmove(out[0], out[1], (ROWS - 1) * COLS);
    memset(out[row], 0, COLS);
    col = 0;
}
static int view_cols = 62;
static void put(char c) {
    if (c == '\n') { nl(); return; }
    if (col >= view_cols) nl();
    out[row][col++] = c;
}
static void print(const char *s) { while (*s) put(*s++); }
static void println(const char *s) { print(s); nl(); }
static void num(int v) { char b[12]; itoa(v, b); print(b); }

/* ---------- BASIC ---------- */
#define BLINES 100
static char prog[MAX_SIZE];
static char *stmt[BLINES];
static int lineno[BLINES], nstmt, vars[26];

static int kw(const char **p, const char *k) {
    const char *s = *p;
    while (*s == ' ') s++;
    for (; *k; k++, s++) if ((*s | (*s >= 'A' && *s <= 'Z' ? 32 : 0)) != *k) return 0;
    *p = s;
    return 1;
}
static int find_line(int n) { for (int i = 0; i < nstmt; i++) if (lineno[i] == n) return i; return -1; }
static int eval_part(const char *from, const char *to, int *err) {
    char b[96]; int n = 0;
    while (from < to && n < 95) b[n++] = *from++;
    b[n] = 0;
    return calc_eval(b, vars, err);
}
static const char *scan(const char *s, const char *word) {
    for (; *s; s++) { const char *t = s; if (kw(&t, word)) return s; }
    return 0;
}

static void basic_run(int node) {
    struct { int var, to, step, pc; } loop[8];
    int ret[16], nl_ = 0, nr = 0, pc = 0, err = 0, steps = 0;
    memcpy(prog, files[node].data, files[node].size);
    prog[files[node].size] = 0;
    nstmt = 0;
    memset(vars, 0, sizeof(vars));
    for (char *p = prog; *p && nstmt < BLINES; ) {
        int n = 0;
        while (*p >= '0' && *p <= '9') n = n * 10 + *p++ - '0';
        lineno[nstmt] = n; stmt[nstmt++] = p;
        while (*p && *p != '\n') p++;
        if (*p) *p++ = 0;
    }
    while (pc < nstmt && !err) {
        const char *p = stmt[pc], *q;
        int next = pc + 1, target = -1;
        if (++steps > 100000) { println("BASIC: stopped (too many steps)"); return; }
    again:
        if (kw(&p, "rem")) { }
        else if (kw(&p, "end")) break;
        else if (kw(&p, "print")) {
            int newline = 1;
            for (;;) {
                while (*p == ' ') p++;
                if (!*p || err) break;
                newline = 1;
                if (*p == '"') { for (p++; *p && *p != '"'; p++) put(*p); if (*p) p++; }
                else {
                    q = p; while (*q && *q != ';') q++;
                    int v = eval_part(p, q, &err); if (!err) num(v); p = q;
                }
                while (*p == ' ') p++;
                if (*p == ';') { p++; newline = 0; }
            }
            if (newline) nl();
        } else if (kw(&p, "goto")) target = calc_eval(p, vars, &err);
        else if (kw(&p, "gosub")) {
            if (nr == 16) err = 1; else { ret[nr++] = next; target = calc_eval(p, vars, &err); }
        } else if (kw(&p, "return")) { if (!nr) err = 1; else next = ret[--nr]; }
        else if (kw(&p, "if")) {
            q = scan(p, "then");
            if (!q) err = 1;
            else if (eval_part(p, q, &err)) {
                p = q; kw(&p, "then");
                while (*p == ' ') p++;
                if (*p >= '0' && *p <= '9') target = calc_eval(p, vars, &err);
                else goto again;
            }
        } else if (kw(&p, "for")) {
            while (*p == ' ') p++;
            int v = (*p | 32) - 'a';
            const char *eq = p; while (*eq && *eq != '=') eq++;
            const char *to = scan(p, "to"), *st = scan(p, "step");
            if (v < 0 || v > 25 || !*eq || !to || nl_ == 8) err = 1;
            else {
                vars[v] = eval_part(eq + 1, to, &err);
                kw(&to, "to");
                loop[nl_].to = eval_part(to, st ? st : to + strlen(to), &err);
                loop[nl_].step = 1;
                if (st) { kw(&st, "step"); loop[nl_].step = calc_eval(st, vars, &err); }
                loop[nl_].var = v; loop[nl_].pc = next;
                if (loop[nl_].step >= 0 ? vars[v] > loop[nl_].to : vars[v] < loop[nl_].to) {
                    int k = next;                            /* empty loop: skip past NEXT */
                    for (; k < nstmt; k++) {
                        const char *s = stmt[k];
                        if (kw(&s, "next")) { while (*s == ' ') s++; if ((*s | 32) - 'a' == v) break; }
                    }
                    next = k + 1;
                } else nl_++;
            }
        } else if (kw(&p, "next")) {
            while (*p == ' ') p++;
            int v = *p ? (*p | 32) - 'a' : -1;
            while (nl_ && v >= 0 && loop[nl_ - 1].var != v) nl_--;   /* drop abandoned inner loops */
            if (!nl_) err = 1;
            else {
                int i = nl_ - 1, lv = loop[i].var;
                vars[lv] += loop[i].step;
                if (loop[i].step >= 0 ? vars[lv] <= loop[i].to : vars[lv] >= loop[i].to) next = loop[i].pc;
                else nl_--;
            }
        } else {
            kw(&p, "let");
            while (*p == ' ') p++;
            if (*p) {
                int v = (*p | 32) - 'a'; p++;
                while (*p == ' ') p++;
                if (v < 0 || v > 25 || *p != '=') err = 1;
                else vars[v] = calc_eval(p + 1, vars, &err);
            }
        }
        if (target >= 0 && !err) { next = find_line(target); if (next < 0) err = 1; }
        if (!err) pc = next;
    }
    if (col) nl();
    if (err) { print(err == 2 ? "BASIC: division by zero at line " : "BASIC: error at line "); num(lineno[pc]); nl(); }
}

/* ---------- shell ---------- */
static const char *APPNAMES[APP_COUNT] = { "files", "term", "edit", "calc", "paint", "clock",
                                           "monitor", "settings", "snake", "mines", "2048", "help",
                                           "browser", "network", "tasks", "piano", "devices", "wifi", "assistant", "studio" };

static void tree(int d, int level) {
    for (int i = 0, n; (n = fs_child(d, i)) >= 0; i++) {
        for (int k = 0; k < level; k++) print("  ");
        print(files[n].name); println(files[n].is_dir ? "/" : "");
        if (files[n].is_dir && level < 8) tree(n, level + 1);
    }
}

static int job, wdir;                            /* pending network command */
static char wfile[MAX_NAME];
static int term_tick(void) {
    uint32_t ip; char s[16];
    if (job == 1 || job == 2) {
        int r = net_resolve_result(&ip);
        if (!r) return 0;
        if (r < 0) { println("Host not found"); job = 0; return 1; }
        net_ip_str(ip, s); println(s);
        if (job == 1) { net_ping(ip); job = 3; } else job = 0;
        return 1;
    }
    if (job == 3) {
        int r = net_ping_result();
        if (r == -1) return 0;
        if (r < 0) println("No reply"); else { print("Reply in "); num(r); println(" ms"); }
        job = 0; return 1;
    }
    if (job == 4) {
        if (http_owner != 2) { println("Download interrupted"); job = 0; return 1; }
        if (http_state < H_DONE) return 0;
        job = 0;
        if (http_state == H_ERROR) { println(http_error); return 1; }
        int n = fs_lookup(wdir, wfile);
        if (n < 0) n = fs_make(wdir, wfile, 0);
        if (n <= 0 || files[n].is_dir) { println("Cannot write that file"); return 1; }
        int len = http_len - (int)(http_body - http_buf);
        fs_write(n, http_body, len);
        print("HTTP "); num(http_status); print(", saved "); num(files[n].size); print(" of "); num(len); println(" bytes");
        return 1;
    }
    return 0;
}

static void run(char *cmd) {
    char *arg = cmd, *rest;
    while (*arg && *arg != ' ') arg++;
    if (*arg) *arg++ = 0;
    while (*arg == ' ') arg++;
    #define IS(s) (!strcmp(cmd, s))
    if (!*cmd) return;
    if (IS("help")) {
        println("Files:  ls cd pwd tree cat head touch mkdir rm cp mv");
        println("        write append echo (> and >>) grep wc find edit");
        println("Tools:  calc run open history clear theme beep");
        println("Agent:  draw <things>  timers  cancel");
        println("Net:    ifconfig ping nslookup wget browse wifi lspci");
        println("More:   sort uniq tac nl tail cal ps kill du whoami uname");
        println("Auto:   batch move click dblclick drag type press");
        println("System: ver date uptime mem df save reboot shutdown");
        return;
    }
    if (IS("clear") || IS("cls")) { memset(out, 0, sizeof(out)); row = col = 0; return; }
    if (IS("ver")) { println(OS_VERSION " (x86, 32-bit)"); return; }
    if (IS("date") || IS("time")) {
        DateTime t; char a[16], b[16]; rtc_read(&t); fmt_date(a, &t); fmt_time(b, &t);
        print(a); print(" "); println(b); return;
    }
    if (IS("uptime")) { num(ticks / 100); println(" seconds"); return; }
    if (IS("mem")) { num(mem_kb / 1024); println(" MB RAM detected"); return; }
    if (IS("df")) {
        int n = 0, b = 0;
        for (int i = 1; i < MAX_FILES; i++) if (files[i].used) { n++; b += files[i].size; }
        num(n); print("/"); num(MAX_FILES - 1); print(" entries, "); num(b); println(" bytes"); return;
    }
    static const char *autos[] = { "move", "click", "dblclick", "drag", "type", "press" };
    for (int i = 0; i < 6; i++) if (IS(autos[i])) {
        char l[200]; scopy(l, cmd, 200); sadd(l, " ", 200); sadd(l, arg, 200);
        if (!auto_start(l)) println("A batch is already running");
        return;
    }
    if (IS("batch")) { if (!batch_run(arg)) println("No such batch, or one is running"); return; }
    if (IS("whoami")) { println("user"); return; }
    if (IS("hostname")) { println("orama"); return; }
    if (IS("uname")) { println(OS_VERSION " i386"); return; }
    if (IS("ps")) { for (int i = 0; i < APP_COUNT; i++) if (gui_is_open(i)) { num(i); print("  "); println(APPNAMES[i]); } return; }
    if (IS("kill")) { int i = shell_app(arg); if (i < 0) println("Usage: kill <app>"); else gui_close(i); return; }
    if (IS("du")) { int b = 0; for (int i = 1; i < MAX_FILES; i++) if (files[i].used) b += files[i].size; num(b); println(" bytes used"); return; }
    if (IS("cal")) {
        DateTime t; rtc_read(&t);
        static const int k[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
        int y = t.year - (t.month < 3), first = (y + y / 4 - y / 100 + y / 400 + k[t.month - 1] + 1) % 7;
        int days = t.month == 2 ? 28 + (!(t.year % 4) && (t.year % 100 || !(t.year % 400))) : 30 + ((t.month + t.month / 8) & 1);
        println("Su Mo Tu We Th Fr Sa");
        for (int i = 0; i < first; i++) print("   ");
        for (int d = 1; d <= days; d++) { if (d < 10) put(' '); num(d); put((first + d) % 7 ? ' ' : '\n'); }
        if (col) nl();
        return;
    }
    if (IS("draw")) { char m[200]; draw_request(arg, m, sizeof(m)); println(m); return; }
    if (IS("timers")) { char m[400]; timer_list(m, sizeof(m)); println(m); return; }
    if (IS("cancel")) { agent_stop(); println("Timers and drawing cancelled"); return; }
    if (IS("beep")) { beep(); return; }
    if (IS("wifi")) {                                /* wifi [scan|list|status|off|connect <name> [password]] */
        if (!*arg) { gui_open(A_WIFI); return; }
        if (!strcmp(arg, "scan")) { wifi_scan(); println(wifi_msg); }
        else if (!strcmp(arg, "list")) { for (int i = 0; i < wifi_count; i++) println(wifi_nets[i].ssid); if (!wifi_count) println("No networks. Try: wifi scan"); }
        else if (!strcmp(arg, "status")) println(wifi_msg);
        else if (!strcmp(arg, "off")) { wifi_disconnect(); println(wifi_msg); }
        else if (!strncmp(arg, "connect ", 8)) {
            /* the name may be in quotes when it has spaces */
            char *p = arg + 8, *name, end = ' ';
            while (*p == ' ') p++;
            if (*p == '"') { end = '"'; p++; }
            name = p;
            while (*p && *p != end) p++;
            if (*p) *p++ = 0;
            while (*p == ' ') p++;
            if (!*name) println("Usage: wifi connect <name> [password]");
            else { wifi_join(name, p); println(wifi_msg); }
        } else println("Usage: wifi scan|list|status|off|connect <name> [password]");
        return;
    }
    if (IS("lspci")) {
        void dev_line(int, char *);
        pci_scan();
        for (int i = 0; i < pci_count; i++) { char s[72]; dev_line(i, s); println(s); }
        return;
    }
    if (IS("ifconfig")) {
        char s[16];
        if (!net.present) { println("No network card"); return; }
        net_ip_str(net.ip, s); print("ip      "); println(net.configured ? s : "not configured");
        net_ip_str(net.gateway, s); print("gateway "); println(s);
        net_ip_str(net.dns, s); print("dns     "); println(s);
        return;
    }
    if (IS("ping") || IS("nslookup")) {
        if (!*arg) { println("Usage: ping <host>  |  nslookup <host>"); return; }
        job = cmd[0] == 'p' ? 1 : 2; net_resolve(arg); println("..."); return;
    }
    if (IS("browse")) { gui_open(A_WEB); browser_go(*arg ? arg : "about:home"); return; }
    if (IS("wget")) {
        char *f = arg; while (*f && *f != ' ') f++;
        if (*f) *f++ = 0;
        if (!*arg) { println("Usage: wget <url> [file]"); return; }
        char url[256]; scopy(url, contains(arg, "://") ? "" : "https://", sizeof(url)); sadd(url, arg, sizeof(url));
        scopy(wfile, *f ? f : "download.txt", MAX_NAME); wdir = cwd;
        http_owner = 2; job = 4; http_get(url); println("Downloading..."); return;
    }
    if (IS("reboot")) { reboot(); return; }
    if (IS("shutdown")) { poweroff(); return; }
    if (IS("save")) {
        int r = disk_save();
        println(r == 1 ? "Saved to disk." : r == 0 ? "No writable ATA disk found." : "Disk holds other data; not touched.");
        return;
    }
    if (IS("history")) { for (int i = 0; i < hn; i++) println(hist[i]); return; }
    if (IS("theme")) { theme_id = (theme_id + 1) % THEME_COUNT; println(T.name); return; }
    if (IS("pwd")) { char p[128]; fs_path(cwd, p, sizeof(p)); println(p); return; }
    if (IS("tree")) { tree(cwd, 0); return; }
    if (IS("calc")) {
        int e, v = calc_eval(arg, 0, &e);
        if (e) println(e == 2 ? "Division by zero" : "Bad expression"); else { num(v); nl(); }
        return;
    }
    if (IS("open")) {
        for (int i = 0; i < APP_COUNT; i++) if (!strcmp(arg, APPNAMES[i])) { gui_open(i); return; }
        print("Apps:"); for (int i = 0; i < APP_COUNT; i++) { print(" "); print(APPNAMES[i]); }
        nl(); return;
    }
    if (IS("echo")) {
        char *r = arg;
        while (*r && *r != '>') r++;
        if (!*r) { println(arg); return; }
        int add = r[1] == '>';
        char *f = r + 1 + add;
        while (r > arg && r[-1] == ' ') r--;
        *r = 0;
        while (*f == ' ') f++;
        int n = fs_lookup(cwd, f);
        if (n < 0) n = fs_make(cwd, f, 0);
        if (n <= 0 || files[n].is_dir) { println("Cannot write there"); return; }
        if (!add) fs_write(n, "", 0);
        fs_append(n, arg, strlen(arg)); fs_append(n, "\n", 1);
        return;
    }
    if (IS("ls")) {
        int d = *arg ? fs_lookup(cwd, arg) : cwd;
        if (d < 0 || !files[d].is_dir) { println("No such directory"); return; }
        for (int i = 0, n; (n = fs_child(d, i)) >= 0; i++) {
            print(files[n].name);
            if (files[n].is_dir) println("/");
            else { print("  ("); num(files[n].size); println(" B)"); }
        }
        return;
    }
    /* commands below take a first argument, some a second */
    rest = arg;
    while (*rest && *rest != ' ') rest++;
    if (*rest) *rest++ = 0;
    while (*rest == ' ') rest++;
    if (IS("sort") || IS("uniq") || IS("tac") || IS("nl") || IS("tail")) {
        int f = fs_lookup(cwd, arg), n = 0;
        static char t[MAX_SIZE], *l[256];
        if (f <= 0 || files[f].is_dir) { println("Usage: sort|uniq|tac|nl|tail <file>"); return; }
        scopy(t, files[f].data, sizeof(t));
        for (char *p = t; *p && n < 256; ) { l[n++] = p; while (*p && *p != '\n') p++; if (*p) *p++ = 0; }
        if (IS("sort")) for (int i = 1; i < n; i++) for (int j = i; j && strcmp(l[j - 1], l[j]) > 0; j--) { char *x = l[j]; l[j] = l[j - 1]; l[j - 1] = x; }
        for (int i = IS("tail") && n > 10 ? n - 10 : 0; i < n; i++) {
            if (IS("uniq") && i && !strcmp(l[i], l[i - 1])) continue;
            if (IS("nl")) { num(i + 1); print("  "); }
            println(l[IS("tac") ? n - 1 - i : i]);
        }
        return;
    }
    if (IS("grep")) {
        int n = fs_lookup(cwd, rest);
        if (!*arg || n < 0 || files[n].is_dir) { println("Usage: grep <text> <file>"); return; }
        for (const char *p = files[n].data; *p; ) {
            char l[COLS]; int i = 0;
            while (*p && *p != '\n') { if (i < COLS - 1) l[i++] = *p; p++; }
            if (*p) p++;
            l[i] = 0;
            if (contains(l, arg)) println(l);
        }
        return;
    }
    if (IS("cd")) {
        int d = *arg ? fs_lookup(cwd, arg) : 0;
        if (d < 0 || !files[d].is_dir) println("No such directory"); else cwd = d;
        return;
    }
    if (IS("find")) {
        for (int i = 1; i < MAX_FILES; i++)
            if (files[i].used && contains(files[i].name, arg)) { char p[128]; fs_path(i, p, sizeof(p)); println(p); }
        return;
    }
    if (!*arg) {
        static const char *known[] = { "cat", "head", "wc", "touch", "mkdir", "rm", "cp", "mv", "write", "append", "edit", "run" };
        for (int i = 0; i < 12; i++) if (IS(known[i])) { print("Usage: "); print(cmd); println(" <name> ..."); return; }
    }
    int n = fs_lookup(cwd, arg);
    if (IS("mkdir") || IS("touch")) {
        if (fs_make(cwd, arg, cmd[0] == 'm') < 0) println("Cannot create (exists, bad path or full)");
    } else if (IS("write") || IS("append")) {
        if (n < 0) n = fs_make(cwd, arg, 0);
        if (n <= 0 || files[n].is_dir) { println("Cannot write there"); return; }
        if (cmd[0] == 'w') fs_write(n, "", 0);
        fs_append(n, rest, strlen(rest)); fs_append(n, "\n", 1);
    } else if (IS("edit")) {
        if (n < 0) n = fs_make(cwd, arg, 0);
        if (n <= 0 || files[n].is_dir) println("Cannot edit that");
        else { gui_open(A_EDIT); editor_load(n); }
    } else if (IS("cat") || IS("head") || IS("wc") || IS("run") || IS("rm") || IS("cp") || IS("mv")) {
        if (n < 0) println("Not found");
        else if (IS("rm")) {
            if (n == cwd || fs_remove(n)) println("Cannot remove (directory not empty?)");
        } else if (IS("mv")) { if (fs_move(n, cwd, rest)) println("Cannot move there"); }
        else if (files[n].is_dir) println("That is a directory");
        else if (IS("cp")) {
            int m = fs_make(cwd, rest, 0);
            if (m < 0) println("Cannot create destination"); else fs_write(m, files[n].data, files[n].size);
        } else if (IS("run")) basic_run(n);
        else if (IS("wc")) {
            int l = 0, w = 0, in = 0;
            for (int i = 0; i < files[n].size; i++) {
                char c = files[n].data[i];
                l += c == '\n';
                if (c == ' ' || c == '\n') in = 0; else if (!in) { in = 1; w++; }
            }
            num(l); print(" lines, "); num(w); print(" words, "); num(files[n].size); println(" bytes");
        } else {
            int max = IS("head") ? 10 : MAX_SIZE, lines = 0;
            for (const char *p = files[n].data; *p && lines < max; p++) { put(*p); lines += *p == '\n'; }
            if (col) nl();
        }
    } else { print("Unknown command: "); println(cmd); }
}

void shell_line(const char *s) { char c[256]; scopy(c, s, sizeof(c)); run(c); }
const char *app_label(int i) { return APPNAMES[i]; }
const char *term_last(void) {
    for (int i = row; i >= 0; i--) if (out[i][0]) return out[i];
    return "";
}
int shell_app(const char *name) {
    static const char *alias[][2] = { { "terminal", "term" }, { "editor", "edit" }, { "calculator", "calc" } };
    for (int i = 0; i < 3; i++) if (!strcmp(name, alias[i][0])) name = alias[i][1];
    for (int i = 0; i < APP_COUNT; i++) if (!strcmp(name, APPNAMES[i])) return i;
    return -1;
}
/* run one command for the assistant and collect what it prints */
void shell_exec(const char *cmd, char *result, int cap) {
    char c[256];
    scopy(c, cmd, sizeof(c));
    memset(out, 0, sizeof(out)); row = col = scroll = 0; view_cols = COLS - 1;
    run(c);
    result[0] = 0;
    for (int i = 0; i <= row; i++) if (out[i][0]) { sadd(result, out[i], cap); sadd(result, "\n", cap); }
}

static void prompt_text(char *p, int cap) { fs_path(cwd, p, cap); sadd(p, "> ", cap); }

static void term_open(void) {
    if (!row && !col) { println(OS_VERSION " terminal. Type 'help'."); }
}
static void term_draw(int x, int y, int w, int h) {
    fb_rect(x, y, w, h, 0x05070A);
    view_cols = (w - 12) / 8; if (view_cols > COLS - 1) view_cols = COLS - 1;
    int rows = (h - 24) / 13, last = col ? row : row - 1;
    int first = last - rows + 1 - scroll;
    if (first < 0) first = 0;
    int yy = y + 6;
    for (int i = first; i <= last && i < first + rows; i++, yy += 13) fb_text(x + 6, yy, out[i], 0x4ADE80);
    char p[COLS * 2]; prompt_text(p, 40);
    int pl = strlen(p);
    sadd(p, line, sizeof(p));
    int skip = (int)strlen(p) - view_cols + 1;
    if (skip < 0) skip = 0;
    fb_text(x + 6, yy, p + skip, 0xFFFFFF);
    if (!skip) { char s[41]; scopy(s, p, pl + 1); fb_text(x + 6, yy, s, 0xFACC15); }
    fb_rect(x + 6 + ((int)strlen(p) - skip) * 8, yy, 7, 9, 0xFACC15);
}
static void term_key(int k) {
    if (k == K_PGUP) { if (scroll < row) scroll += 5; return; }
    if (k == K_PGDN) { scroll = scroll > 5 ? scroll - 5 : 0; return; }
    scroll = 0;
    if (k == '\n') {
        char p[64], c[COLS]; prompt_text(p, sizeof(p));
        if (col) nl();
        print(p); println(line);
        if (len) {
            if (hn == 16) { memmove(hist[0], hist[1], 15 * COLS); hn--; }
            scopy(hist[hn++], strncmp(line, "wifi connect ", 13) ? line : "wifi connect ...", COLS);
        }
        scopy(c, line, COLS);
        len = 0; line[0] = 0; hpos = hn;
        run(c);
    } else if (k == K_UP || k == K_DOWN) {
        if (k == K_UP && hpos > 0) hpos--;
        else if (k == K_DOWN && hpos < hn) hpos++;
        scopy(line, hpos < hn ? hist[hpos] : "", COLS); len = strlen(line);
    } else if (k == '\b') { if (len) line[--len] = 0; }
    else if (k >= 32 && k < 127 && len < COLS - 2) { line[len++] = k; line[len] = 0; }
}
const App app_term = { "Terminal", ">_", 0x166534, 520, 340, term_open, term_draw, term_key, 0, 0, term_tick };
