#include "os.h"
#include "rules.h"

#define NW 48
static char wbuf[220], *w[NW], cap_[4][200];
static int nw, ncap;
static Ctx *ctx;

static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
/* is word s one of the alternatives in "a|b|c" (n = length of the list) */
static int among(const char *s, const char *alt, int n) {
    for (int i = 0; i < n; ) {
        int k = 0;
        while (i + k < n && alt[i + k] != '|' && low(s[k]) == alt[i + k]) k++;
        if ((i + k == n || alt[i + k] == '|') && !s[k]) return 1;
        while (i < n && alt[i] != '|') i++;
        i++;
    }
    return 0;
}
#define IN(s, list) among(s, list, sizeof(list) - 1)

static void split(const char *s) {
    scopy(wbuf, s, sizeof(wbuf));
    nw = 0;
    for (char *p = wbuf; *p && nw < NW; ) {
        while (*p == ' ') *p++ = 0;
        if (!*p) break;
        w[nw++] = p;
        while (*p && *p != ' ') p++;
    }
}
/* polite or filler words in front */
static int skip_fill(void) {
    int i = 0;
    while (i < nw) {
        if (IN(w[i], "please|now|ok|hey|tora|lipon|parakalo|also|just")) i++;
        else if (i + 1 < nw && ((IN(w[i], "can|could|would") && IN(w[i + 1], "you")) || (IN(w[i], "se") && IN(w[i + 1], "parakalo"))
                 || (IN(w[i], "mporeis") && IN(w[i + 1], "na")) || (IN(w[i], "right") && IN(w[i + 1], "now")))) i += 2;
        else break;
    }
    return i;
}
static void trim(char *s) {                        /* sentence punctuation at the end of a name */
    int n = strlen(s);
    while (n > 1 && (s[n - 1] == ',' || s[n - 1] == '.' || s[n - 1] == '?' || s[n - 1] == '!')) s[--n] = 0;
}
static const char *last_thing(void) { return ctx->last_is_dir ? ctx->dir : ctx->file; }

/* Pattern words: a|b literal, ?a|b optional, %p path or "it", %n bare name, %w one word,
   %d number, %u address with a dot, %f path, "it" or a name with a dot, %* one or more words */
static int match(const char *pat, int i) {
    while (*pat == ' ') pat++;
    if (!*pat) return i == nw;
    int n = 0; while (pat[n] && pat[n] != ' ') n++;
    const char *rest = pat + n;
    if (*pat == '?') {
        if (i < nw && among(w[i], pat + 1, n - 1) && match(rest, i + 1)) return 1;
        return match(rest, i);
    }
    if (i >= nw) return 0;
    if (*pat != '%') return among(w[i], pat, n) && match(rest, i + 1);
    int k = ncap, t = pat[1];
    char *c = cap_[k];
    if (t == '*') {
        c[0] = 0;
        for (int j = i; j < nw; j++) {              /* shortest first */
            if (j > i) sadd(c, " ", 200);
            sadd(c, w[j], 200);
            ncap = k + 1;
            if (match(rest, j + 1)) return 1;
        }
        ncap = k;
        return 0;
    }
    scopy(c, w[i], 200); trim(c);
    int ok = 1;
    if (t == 'p') {
        if (IN(c, "it|to") && *last_thing()) scopy(c, last_thing(), 200);
        ok = c[0] == '/';
    } else if (t == 'f') {
        if (IN(c, "it|to") && *ctx->file) scopy(c, ctx->file, 200);
        else if (c[0] != '/') {
            ok = contains(c, ".") && c[0] != '.' && !IN(w[0], "browse|visit");
            char t2[200]; scopy(t2, ctx->dir[0] ? ctx->dir : "/home", 200); sadd(t2, "/", 200); sadd(t2, c, 200); scopy(c, t2, 200);
        }
    } else if (t == 'n') ok = c[0] != '/' && !IN(c, "it|there|the|a|an|to");
    else if (t == 'd') { for (const char *p = c; *p; p++) ok &= *p >= '0' && *p <= '9'; }
    else if (t == 'u') ok = c[0] != '/' && c[0] != '.' && contains(c, ".") != 0;
    ncap = k + 1;
    if (ok && match(rest, i + 1)) return 1;
    ncap = k;
    return 0;
}

/* Output: $1..$4 captures, @1 folder of capture 1, !1 last name of capture 1,
   >d the folder meant by "there". Flags: S = script line (not a terminal command), R = read it first,
   N = never start by itself, A = open the app named before ':' and then do the rest */
typedef struct { const char *pat, *out, *flags; } Rule;
static const Rule rules[] = {
  /* inside the apps */
  { "add ?a ?new task ?called %*", "tasks:$1|press enter", "A" },
  { "add|put %* on|to ?my|the ?todo|to-do|task list", "tasks:$1|press enter", "A" },
  { "open|show ?the task|todo|to-do list", "open tasks", "S" },
  { "open|edit %f in|with ?the editor", "edit $1", "" },
  { "save ?the|my document|text|note", "edit:press save", "A" },
  { "scroll down", "press pgdn", "S" },
  { "scroll up", "press pgup", "S" },
  { "go back ?in ?the browser", "browser:press backspace", "A" },
  { "play %w on ?the piano", "piano:$1", "A" },
  { "move|turn ?the snake up|down|left|right", "snake:press @d", "A" },
  { "press|hit ?the up|down|left|right|pgup|pgdn ?key ?arrow", "press @d", "S" },
  { "open ?the minesweeper", "open mines", "S" },
  { "change|switch|next ?the theme", "theme", "" },
  /* terminal and system */
  { "clear ?the terminal|screen", "clear", "" },
  { "how much memory|ram ?do ?i ?have ?is ?there ?left", "mem", "" },
  { "how much ?free disk space|storage ?is ?left ?do ?i ?have", "df", "" },
  { "who am i", "whoami", "" },
  { "restart|reboot ?the ?computer|system|pc", "reboot", "RN" },
  { "shut down|off ?the ?computer|system|pc", "shutdown", "RN" },
  { "turn off ?the computer|system|pc", "shutdown", "RN" },
  { "run ?the ?program|file %f", "run $1", "R" },
  { "delete|remove|erase ?the ?file %f", "rm $1", "R" },
  /* files: content */
  { "append|prosthese ?the ?line|text %* to|sto %p", "append $2 $1", "R" },
  { "add ?the line|text %* to %p", "append $2 $1", "R" },
  { "write|grapse %* to|sto %n inside|in it|there", "write >d/$2 $1", "R" },
  { "put|create|make ?a ?the file %n with ?content|text %* in|inside it|there", "write >d/$1 $2", "R" },
  { "write|grapse|put %* to|into|sto|in %p", "write $2 $1", "R" },
  { "create|make ?the ?a file %p with ?content|text %*", "write $1 $2", "R" },
  { "empty|clear ?the ?contents ?of ?the ?file %p", "write $1", "R" },
  { "create|make ?a ?an ?new ?empty file %p", "touch $1", "" },
  { "read|show|diavase|deixe|cat ?me ?the ?file %p", "cat $1", "" },
  /* files: moving around */
  { "rename|metonomase ?to ?the ?file %p to|se|as %n", "mv $1 @1/$2", "R" },
  { "make|create|take ?a backup ?copy ?of ?the ?file %p", "cp $1 $1.bak", "R" },
  { "backup|back-up ?the ?file %p", "cp $1 $1.bak", "R" },
  { "copy|antigrapse %p there|ekei", "cp $1 >d/!1", "R" },
  { "move|metakinise %p there|ekei", "mv $1 >d", "R" },
  /* files: looking */
  { "?can ?you find|vres ?the ?to ?file|arxeio %w", "find $1", "" },
  { "search|grep for %w in|inside %p", "grep $1 $2", "" },
  { "look for %w in|inside %p", "grep $1 $2", "" },
  { "count ?the words|lines in|of %p", "wc $1", "" },
  { "how many words|lines does|in %p ?have", "wc $1", "" },
  { "sort %p", "sort $1", "" },
  { "put %p in order", "sort $1", "" },
  { "show ?me ?the first|top ?few lines of %p", "head $1", "" },
  { "show ?me ?the last|bottom ?few lines of %p", "tail $1", "" },
  { "show|print|deixe ?me ?the tree|dentro", "tree", "" },
  { "go|cd ?to|into ?the ?folder|directory %p", "cd $1", "" },
  { "where am i", "pwd", "" },
  /* system and network */
  { "ping %u", "ping $1", "" },
  { "is %u reachable|up|alive", "ping $1", "" },
  { "look up ?the ?address ?of %u", "nslookup $1", "" },
  { "show ?me ?the network settings|status|configuration", "ifconfig", "" },
  { "what is my ip ?address", "ifconfig", "" },
  { "list|show ?me ?the ?hardware devices|hardware", "lspci", "" },
  { "download|fetch ?the ?file %u", "wget $1", "R" },
  { "save ?everything ?all ?my ?files to ?the disk", "save", "R" },
  { "keep ?my files on ?the disk", "save", "R" },
  { "show|print ?me ?the calendar", "cal", "" },
  { "show ?me ?the ?command history", "history", "" },
  { "beep", "beep", "" },
  { "kill ?the %w", "close $1", "S" },
  { "type %*", "type $1", "SR" },
  { "echo %*", "echo $1", "" },
  /* pointer and screen: a click can do anything, so a person reads it first */
  { "click ?at ?on %d %d", "click $1 $2", "SR" },
  { "double click|clicking ?at ?on %d %d", "dblclick $1 $2", "SR" },
  { "doubleclick ?at ?on %d %d", "dblclick $1 $2", "SR" },
  { "move ?the mouse|pointer to %d %d", "move $1 $2", "S" },
  { "drag ?from %d %d to %d %d", "drag $1 $2 $3 $4", "SR" },
  { "notify me that|when %*", "toast $1", "S" },
  { "show ?a message|notification saying %*", "toast $1", "S" },
  { "run ?the batch|script %n", "batch $1", "SR" },
};

static void put_line(char *d, int cap, const char *a, const char *b) { sadd(d, a, cap); sadd(d, b, cap); sadd(d, "\n", cap); }
static void why(char *d, int cap, const char *what) { put_line(d, cap, "#> ", what); }
/* a terminal command; the terminal's input line is short, so a long one goes straight to the shell */
int rules_command(char *d, int cap, const char *cmd) {
    if (strlen(cmd) > 190) return 0;
    why(d, cap, cmd);
    if (strlen(cmd) > 88) { put_line(d, cap, cmd, ""); return 1; }
    put_line(d, cap, "open term", ""); put_line(d, cap, "wait 300", ""); put_line(d, cap, "type ", cmd);
    put_line(d, cap, "press enter", ""); put_line(d, cap, "wait 300", "");
    return 1;
}
static const char *base(const char *p) {
    const char *b = p;
    for (; *p; p++) if (*p == '/' && p[1]) b = p + 1;
    return b;
}
static int fill(const char *t, char *out, int cap) {
    out[0] = 0;
    while (*t) {
        if ((*t == '$' || *t == '@' || *t == '!') && t[1] >= '1' && t[1] <= '4') {
            const char *v = cap_[t[1] - '1'];
            if (*t == '$') sadd(out, v, cap);
            else if (*t == '!') sadd(out, base(v), cap);
            else { char dir[200]; scopy(dir, v, sizeof(dir)); int n = base(v) - v - 1; dir[n > 0 ? n : 0] = 0; sadd(out, dir, cap); }
            t += 2;
        } else if (*t == '@' && t[1] == 'd') {
            for (int k = 0; k < nw; k++) if (IN(w[k], "up|down|left|right|pgup|pgdn")) { sadd(out, w[k], cap); break; }
            t += 2;
        } else if (*t == '>') {
            if (!ctx->dir[0]) return 0;             /* "there" with nothing said before */
            sadd(out, ctx->dir, cap); t += 2;
        } else { char c[2] = { *t++, 0 }; sadd(out, c, cap); }
    }
    for (int n = strlen(out); n && out[n - 1] == ' '; ) out[--n] = 0;
    return (int)strlen(out) < cap - 1;
}
/* rules that open an app first: "tasks:text|press enter" */
static void in_app(char *d, int cap, const char *spec) {
    char app[16]; int n = 0;
    while (*spec != ':' && n < 15) app[n++] = *spec++;
    app[n] = 0; spec++;
    why(d, cap, "Sto parathyro tis efarmogis");
    put_line(d, cap, "open ", app); put_line(d, cap, "wait 400", "");
    while (*spec) {
        char l[220]; int m = 0;
        while (*spec && *spec != '|' && m < 219) l[m++] = *spec++;
        l[m] = 0; if (*spec) spec++;
        put_line(d, cap, strncmp(l, "press ", 6) ? "type " : "", l);
    }
}
static const char *const apps_all[] = { "files", "term", "edit", "calc", "paint", "clock", "monitor", "settings", "snake", "mines",
    "2048", "help", "browser", "network", "tasks", "piano", "devices", "wifi", "studio" };

/* ---- work on many files: look at what is there now and write one step for each ---- */
#define MANY 20
/* did an earlier step of this plan change files directly in dir? then what we see now is out of date */
static int touched(const char *d, const char *dir) {
    int n = strlen(dir);
    for (const char *p = d; *p; p++) {
        if (strncmp(p, dir, n) || p[n] != '/') continue;
        const char *q = p + n + 1; while (*q && *q != ' ' && *q != '\n' && *q != '/') q++;
        if (*q == '/') continue;
        const char *l = p; while (l > d && l[-1] != '\n') l--;
        if (strncmp(l, "#> ", 3) && !contains(l, "mkdir ")) return 1;
    }
    return 0;
}
static int folder_of(const char *s, char *path) {
    scopy(path, s, 96); trim(path);
    int n = strlen(path); if (n > 1 && path[n - 1] == '/') path[n - 1] = 0;
    int f = path[0] == '/' ? fs_lookup(0, path) : -1;
    return f >= 0 && files[f].is_dir ? f : -1;
}
static int ends(const char *name, const char *ext) {
    int a = strlen(name), b = strlen(ext);
    return a >= b && !strcmp(name + a - b, ext);
}
/* "delete|copy|move|backup all [.txt] files in|from /a [to /b]" */
static int bulk(int i, char *d, int cap, int *risky, int *never) {
    if (i + 3 >= nw || !IN(w[i], "delete|remove|erase|copy|move|backup")) return 0;
    int op = IN(w[i], "copy") ? 1 : IN(w[i], "move") ? 2 : IN(w[i], "backup") ? 3 : 0, j = i + 1;
    char ext[16] = "";
    if (!IN(w[j], "all|every")) return 0;
    j++;
    if (IN(w[j], "the")) j++;
    if (j < nw && (w[j][0] == '.' || (w[j][0] == '*' && w[j][1] == '.'))) scopy(ext, w[j] + (w[j][0] == '*'), sizeof(ext)), j++;
    if (j + 2 >= nw || !IN(w[j], "files|file") || !IN(w[j + 1], "in|from|inside")) return 0;
    char src[96], dst[96] = "";
    int from = folder_of(w[j + 2], src);
    j += 3;
    if (op == 1 || op == 2) {
        if (j + 2 != nw || !IN(w[j], "to|into") || w[j + 1][0] != '/') return 0;
        scopy(dst, w[j + 1], 96); trim(dst);
        if (dst[strlen(dst) - 1] == '/') dst[strlen(dst) - 1] = 0;
    } else if (j != nw) return 0;
    if (from < 0 || touched(d, src)) return -1;
    int n = 0;
    for (int k = 0, c; (c = fs_child(from, k)) >= 0; k++) {
        if (files[c].is_dir || (*ext && !ends(files[c].name, ext)) || (op == 3 && ends(files[c].name, ".bak"))) continue;
        char cmd[220];
        scopy(cmd, op == 0 ? "rm " : op == 2 ? "mv " : "cp ", 220);
        sadd(cmd, src, 220); sadd(cmd, "/", 220); sadd(cmd, files[c].name, 220);
        if (op == 1 || op == 2) { sadd(cmd, " ", 220); sadd(cmd, dst, 220); sadd(cmd, "/", 220); sadd(cmd, files[c].name, 220); }
        if (op == 3) { sadd(cmd, " ", 220); sadd(cmd, src, 220); sadd(cmd, "/", 220); sadd(cmd, files[c].name, 220); sadd(cmd, ".bak", 220); }
        if (contains(files[c].name, " ") || ++n > MANY || (int)strlen(cmd) > 190) return -1;
        why(d, cap, cmd); put_line(d, cap, cmd, "");
    }
    if (!n) return -1;
    *risky = 1;
    if (op == 0 && n > 1) *never = 1;                 /* many deletions: a person presses Run, even in auto */
    return 1;
}
/* "delete folder /a and everything in it" */
static int remove_tree(int node, char *d, int cap, int *count, int depth) {
    for (int k = 0, c; (c = fs_child(node, k)) >= 0; k++)
        if (depth > 6 || !remove_tree(c, d, cap, count, depth + 1)) return 0;
    char cmd[220] = "rm ";
    fs_path(node, cmd + 3, 180);
    if (contains(cmd + 3, " ") || ++*count > MANY) return 0;
    why(d, cap, cmd); put_line(d, cap, cmd, "");
    return 1;
}
static int whole_folder(int i, char *d, int cap, int *risky, int *never) {
    if (i + 2 >= nw || !IN(w[i], "delete|remove|erase")) return 0;
    int j = i + 1;
    if (IN(w[j], "the")) j++;
    if (j + 1 >= nw || !IN(w[j], "folder|directory")) return 0;
    char path[96];
    int f = folder_of(w[j + 1], path);
    j += 2;
    int k = j;
    if (k < nw && IN(w[k], "and|with")) k++;
    if (k >= nw || !IN(w[k], "everything|all|contents|its") ) return 0;
    for (int m = k + 1; m < nw; m++) if (!IN(w[m], "in|inside|it|of|contents|files")) return 0;
    if (f <= 0 || !strcmp(path, "/home") || touched(d, path)) return -1;
    int count = 0;
    if (!remove_tree(f, d, cap, &count, 0)) return -1;
    *risky = *never = 1;
    return 1;
}

static void unquote(char *s) {
    int n = strlen(s);
    if (n > 1 && s[0] == '"' && s[n - 1] == '"') { memmove(s, s + 1, n - 2); s[n - 2] = 0; }
}

/* "make folders a, b and c in /home" */
static int folders(int i, char *d, int cap) {
    if (i + 4 >= nw || !IN(w[i], "make|create|ftiakse|dimiourgise") || !IN(w[i + 1], "folders|directories|fakelous|fakelouw")) return 0;
    int j = i + 2;
    while (j < nw && !IN(w[j], "in|under|inside|sto|mesa")) j++;
    if (j + 2 != nw || w[j + 1][0] != '/') return 0;
    char root[96]; scopy(root, w[j + 1], sizeof(root)); trim(root);
    if (root[strlen(root) - 1] == '/') root[strlen(root) - 1] = 0;
    int made = 0;
    for (int k = i + 2; k < j; k++) {
        char name[64]; scopy(name, w[k], sizeof(name)); trim(name);
        if (IN(name, "and|kai|,")) continue;
        char c[200] = "mkdir "; sadd(c, root, 200); sadd(c, "/", 200); sadd(c, name, 200);
        if (!rules_command(d, cap, c)) return -1;
        made++;
    }
    return made ? 1 : 0;
}
/* "open the calculator and the clock"; one app alone is left to the model */
static int several_apps(int i, char *d, int cap) {
    if (i >= nw || !IN(w[i], "open|anoixe|anoikse|close|kleise")) return 0;
    int shut = IN(w[i], "close|kleise"), n = 0;
    const char *list[12];
    for (int k = i + 1; k < nw; k++) {
        char name[32]; scopy(name, w[k], sizeof(name)); trim(name);
        if (IN(name, "and|kai|the|to|ton|tin|also|app|apps")) continue;
        const char *a = planner_app(name);
        if (!a || n == 12) return 0;
        list[n++] = a;
    }
    if (n < 2) return 0;
    for (int k = 0; k < n; k++) {
        why(d, cap, shut ? "Kleinei efarmogi" : "Anoigei efarmogi");
        put_line(d, cap, shut ? "close " : "open ", list[k]);
        put_line(d, cap, "wait 300", "");
    }
    return 1;
}

/* ---- folders and files said in any order: find the places, then the action, then the name.
   Every word must be accounted for; otherwise nothing is guessed. ---- */
#define PREP "in|inside|into|under|within|at|on|sto|mesa"
#define DET "a|an|the|my|ton|tin|to|ena|enan|this|that|neo|neos|kainourio|kainourgio"
#define FOLDER "folder|directory|dir|fakelo|fakelos|folders|directories|fakelous"
#define AFILE "file|arxeio|files|arxeia"
#define TYPE FOLDER "|" AFILE
#define NOTNAME PREP "|" DET "|" TYPE "|and|or|of|for|with|called|named|name|it|there|here|all|every|everything|new|empty|make|create|delete|remove|then|not|dont|don't|no"

static int is_name(const char *s) { return s && *s && !IN(s, NOTNAME) && !contains(s, "\"") && strlen(s) < MAX_NAME; }
/* is there a folder at path now, or will an earlier step of this plan have made it */
static int dir_there(const char *d, const char *path) {
    int f = fs_lookup(0, path), n = strlen(path);
    if (f >= 0) return files[f].is_dir;
    for (const char *p = d; *p; p++)
        if (!strncmp(p, "mkdir ", 6) && !strncmp(p + 6, path, n) && p[6 + n] == '\n') return 1;
    return 0;
}
static int understand(int start, char *d, int cap, int *risky) {
    char buf[220], *t[NW], place[4][96];
    int n = 0, np = 0, wanted = 0, type = 0;
    char comma[NW];
    buf[0] = 0;
    for (int k = start; k < nw; k++) { if (k > start) sadd(buf, " ", sizeof(buf)); sadd(buf, w[k], sizeof(buf)); }
    for (char *p = buf; *p && n < NW; ) {
        while (*p == ' ') *p++ = 0;
        if (!*p) break;
        t[n++] = p;
        while (*p && *p != ' ') p++;
    }
    for (int i = 0; i < n; i++) {
        comma[i] = t[i][strlen(t[i]) - 1] == ',';
        trim(t[i]);
        if (IN(t[i], TYPE)) type = 1;
    }
    if (!type) return 0;                            /* not about a folder or a file */
    for (int i = 0; i < n; i++)                     /* text to put in a file is another rule's job */
        if (IN(t[i], "saying|containing|content|contents|text|write|that") || (IN(t[i], "with") && i + 1 < n && !IN(t[i + 1], "name|the|a"))) return 0;

    while (n && IN(t[n - 1], "please|thanks|now|parakalo")) n--;
    if (n > 1 && IN(t[n - 2], "for") && IN(t[n - 1], "me|us")) n -= 2;
    int s = 0;
    while (s < n && IN(t[s], "please|kindly|hey|ok|okay|now|so|can|could|would|will|you|i|id|i'd|want|need|like|to|lets|let's|just|also|me|thelo|na|mporeis|se|parakalo")) {
        if (IN(t[s], "want|need|like|thelo")) wanted = 1;
        s++;
    }
    /* places: "in home", "inside the docs folder", "under /home/x" */
    char *r[NW];
    int m = 0;
    for (int i = s; i < n; i++) {
        if (IN(t[i], PREP) && np < 4) {
            int j = i + 1;
            if (j < n && IN(t[j], "of")) j++;
            while (j < n && IN(t[j], DET) && !IN(t[j], "that")) j++;
            const char *name = 0;
            if (j < n && IN(t[j], FOLDER)) { j++; if (j < n && IN(t[j], "called|named")) j++; if (j < n && is_name(t[j])) name = t[j++]; }
            else if (j < n && (is_name(t[j]) || IN(t[j], "it|there"))) { name = t[j++]; if (j < n && IN(t[j], FOLDER)) j++; }
            if (name) { scopy(place[np++], name, 96); i = j - 1; continue; }
        }
        if (IN(t[i], "there|ekei") && np < 4) { scopy(place[np++], "there", 96); continue; }
        if (!(IN(t[i], "me|us") && m == 1)) r[m++] = t[i];
    }
    /* the action */
    int i = 0, op = 0;                              /* 1 make, 2 delete, 3 list */
    if (m > 1 && IN(r[0], "set") && IN(r[1], "up")) op = 1, i = 2;
    else if (m && IN(r[0], "make|create|add|build|generate|give|setup|mkdir|ftiakse|dimiourgise")) op = 1, i = 1;
    else if (m && IN(r[0], "delete|remove|erase|trash|svise|sbise|diegrapse")) op = 2, i = 1;
    else if (m && IN(r[0], "list|show|open|see|display|deixe|anoixe|anoikse")) op = 3, i = 1;
    else if (m && (IN(r[0], "new") || wanted)) op = 1;
    if (!op) return 0;
    if (i < m && IN(r[i], "me|us")) i++;
    if (op == 3) while (i < m && IN(r[i], "what|whats|what's|is|are|files|everything|contents|of|all")) i++;
    while (i < m && IN(r[i], DET "|new|empty|blank|another|one|neo|neos")) i++;
    /* the object: "work folder", "folder work", "folder called work", "folders a, b and c" */
    char *name[8];
    int nn = 0, kind = 0, marked = 0;
    for (; i < m; i++) {
        if (!kind && IN(r[i], TYPE)) {
            kind = IN(r[i], FOLDER) ? 1 : 2;
            int j = i + 1;
            while (j < m && IN(r[j], "called|named|titled|labelled|labeled|name|with|the|by|of|for|as|and|call|it|is|whose|me|onoma|a")) {
                if (IN(r[j], "called|named|titled|labelled|labeled|name|call|onoma")) marked = 1;
                j++;
            }
            i = j - 1;
            continue;
        }
        if (IN(r[i], "and|kai")) continue;
        if (nn == 8 || (!is_name(r[i]) && !(marked && !nn && strlen(r[i]) < MAX_NAME))) return op == 3 ? 0 : -1;
        name[nn++] = r[i];
    }
    if (op == 3 && !kind && !nn && np) kind = 1;    /* "show what is in the work folder" */
    if (!kind) return op == 3 ? 0 : -1;
    for (int k = 1; k < nn; k++) {                  /* several names need "and" or commas, not "school work" */
        int sep = 0;
        for (char *const *q = t; q < t + n; q++)
            if (*q == name[k]) sep = IN(q[-1], "and|kai") || comma[q - t - 1];
        if (!sep) return -1;
    }
    if (op != 3 && !nn) return -1;
    if (op == 3 && (kind != 1 || nn > 1)) return 0;

    /* where: the last place said is the outer one; "home" is always outermost */
    char base[96] = "";
    for (int k = 0; k < np; k++)
        if (!strcmp(place[k], "home") || !strcmp(place[k], "Home")) { scopy(base, "/home", 96); }
    for (int k = np - 1; k >= 0; k--) {
        char *p = place[k], path[96];
        if (!strcmp(p, "home") || !strcmp(p, "Home")) continue;
        if (IN(p, "it|there")) { if (!ctx->dir[0]) return -1; scopy(base, ctx->dir, 96); continue; }
        if (p[0] == '/') scopy(path, p, 96);
        else {
            scopy(path, base[0] ? base : "/home", 96); sadd(path, "/", 96); sadd(path, p, 96);
            if (contains(p, "/") && !strncmp(p, "home/", 5)) { scopy(path, "/", 96); sadd(path, p, 96); }
        }
        if (!dir_there(d, path) && !base[0] && p[0] != '/') { scopy(path, "/", 96); sadd(path, p, 96); }
        if (!dir_there(d, path)) return -1;         /* no such folder: do not invent one */
        scopy(base, path, 96);
    }
    int l = strlen(base);
    if (l > 1 && base[l - 1] == '/') base[l - 1] = 0;
    if (!base[0]) scopy(base, "/home", 96);

    for (int k = 0; k < (nn ? nn : 1); k++) {
        char path[200], c[220];
        scopy(path, base, 200);
        if (nn && name[k][0] == '/') scopy(path, name[k], 200);
        else if (nn && !(op == 3 && !np && !strcmp(name[k], "home"))) {
            if (strcmp(path, "/")) sadd(path, "/", 200);
            sadd(path, name[k], 200);
        }
        if (op != 1 && !(op == 2 && nn && name[k][0] == '/')) {   /* a bare name must exist, and be the kind said */
            int f = fs_lookup(0, path);
            if (op == 3 && !dir_there(d, path)) return -1;
            if (op == 2 && (f <= 0 || files[f].is_dir != (kind == 1) || (kind == 1 && fs_count(f)) || !strcmp(path, "/home"))) return -1;
        }
        scopy(c, op == 3 ? "ls " : op == 2 ? "rm " : kind == 1 ? "mkdir " : "touch ", 220);
        sadd(c, path, 220);
        if (op == 2) *risky = 1;
        if (!rules_command(d, cap, c)) return -1;
    }
    return 1;
}

/* a numbered square in Mines, or a numbered line in Tasks: "open cell 2 3", "finish task 1" */
static int num_of(const char *s) { int v = 0; for (; *s >= '0' && *s <= '9' && v < 100; s++) v = v * 10 + *s - '0'; return *s && *s != '.' ? 0 : v; }
static int numbered(int i, char *d, int cap, int *risky) {
    if (i >= nw) return 0;
    int n = nw - i, x, y;
    const char *app;
    if (n == 4 && IN(w[i], "open|reveal|dig|anoixe") && IN(w[i + 1], "cell|square|keli")) {
        int row = num_of(w[i + 2]), col = num_of(w[i + 3]);
        if (row < 1 || row > 9 || col < 1 || col > 9) return 0;
        app = "mines"; x = 26 + 8 + (col - 1) * 24 + 12; y = 2 + 28 + (row - 1) * 24 + 12;
    } else if (n == 3 && IN(w[i], "tick|check|finish|complete|delete|remove") && IN(w[i + 1], "task|todo")) {
        int k = num_of(w[i + 2]);
        if (k < 1 || k > 11) return 0;
        app = "tasks"; y = 2 + 44 + (k - 1) * 22 + 11;
        x = 66;
        if (IN(w[i], "delete|remove")) x = 26 + 325, *risky = 1;
    } else return 0;
    char l[64] = "tap ", num[12];
    sadd(l, app, 64); sadd(l, " ", 64); itoa(x, num); sadd(l, num, 64); sadd(l, " ", 64); itoa(y, num); sadd(l, num, 64);
    why(d, cap, l); put_line(d, cap, "open ", app); put_line(d, cap, "wait 400", ""); put_line(d, cap, l, ""); put_line(d, cap, "wait 300", "");
    return 1;
}

int rules_step(const char *part, Ctx *c, char *d, int cap, int *risky, int *never) {
    ctx = c;
    split(part);
    int i = skip_fill(), r;
    if ((r = numbered(i, d, cap, risky))) return r;
    if ((r = folders(i, d, cap)) || (r = several_apps(i, d, cap))) return r;
    if ((r = bulk(i, d, cap, risky, never)) || (r = whole_folder(i, d, cap, risky, never))) return r;
    if (i < nw && IN(w[i], "close|kleise") && i + 2 < nw && IN(w[i + 1], "all|every|ola") && IN(w[i + 2], "windows|apps|programs|parathyra")
        && i + 3 == nw) {
        why(d, cap, "Kleinei ola ta parathyra");
        for (int k = 0; k < (int)(sizeof(apps_all) / sizeof(*apps_all)); k++) put_line(d, cap, "close ", apps_all[k]);
        return 1;
    }
    /* sweeping requests with no folder named are not guessed at */
    if (i + 1 < nw && ((IN(w[i], "delete|remove|erase") && IN(w[i + 1], "all|everything")) || IN(w[i], "format|wipe"))) return -1;
    for (int k = 0; k < (int)(sizeof(rules) / sizeof(*rules)); k++) {
        ncap = 0;
        if (!match(rules[k].pat, i)) continue;
        for (int j = 0; j < ncap; j++) unquote(cap_[j]);
        /* a folder cannot be written into like a file */
        if (!strncmp(rules[k].out, "write $2", 8) && ctx->dir[0] && !strcmp(cap_[1], ctx->dir)) return -1;
        char cmd[220];
        if (!fill(rules[k].out, cmd, sizeof(cmd))) return -1;
        if (contains(rules[k].flags, "R")) *risky = 1;
        if (contains(rules[k].flags, "N")) *never = 1;
        if (contains(rules[k].flags, "A")) { in_app(d, cap, cmd); return 1; }
        if (contains(rules[k].flags, "S")) { why(d, cap, cmd); put_line(d, cap, cmd, ""); return 1; }
        return rules_command(d, cap, cmd) ? 1 : -1;
    }
    if ((r = understand(i, d, cap, risky))) return r;
    if (i < nw && IN(w[i], "add") && !contains(part, "/") && !contains(part, "\"") && !contains(part, " note")) return -1;
    return 0;
}

/* the last path in each command becomes what "it" and "there" refer to */
void rules_remember(Ctx *c, const char *s) {
    while (*s) {
        char line[220]; int n = 0;
        for (; *s && *s != '\n'; s++) if (n < 219) line[n++] = *s;
        if (*s) s++;
        line[n] = 0;
        const char *cmd = !strncmp(line, "type ", 5) ? line + 5 : line;
        static const char *verbs[] = { "mkdir ", "cd ", "ls ", "write ", "append ", "touch ", "cat ", "cp ", "mv ", "head ", "tail ", "sort ", "wc " };
        for (int v = 0; v < 13; v++) {
            if (strncmp(cmd, verbs[v], strlen(verbs[v]))) continue;
            const char *p = cmd + strlen(verbs[v]);
            if (v == 7 || v == 8) { while (*p && *p != ' ') p++; while (*p == ' ') p++; }   /* cp, mv: the target */
            if (*p != '/') break;
            char path[96]; int m = 0;
            while (p[m] && p[m] != ' ' && m < 95) { path[m] = p[m]; m++; }
            path[m] = 0;
            c->last_is_dir = v < 3;
            scopy(c->last_is_dir ? c->dir : c->file, path, 96);
        }
    }
}
