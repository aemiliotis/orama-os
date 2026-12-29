#include "os.h"
#include "verify.h"

enum { C_NONE, C_MKDIR, C_WRITE, C_RM, C_CP, C_MV, C_LOOK, C_APPEND, C_TOUCH };
static int cmd, app, shut, theme, had;
static char pa[128], pb[128], text[256];

static const char *word(const char *s, char *out, int cap) {
    int n = 0;
    while (*s == ' ') s++;
    for (; *s && *s != ' '; s++) if (n < cap - 1) out[n++] = *s;
    out[n] = 0;
    while (*s == ' ') s++;
    return s;
}
static int is_file(int n) { return n > 0 && !files[n].is_dir; }
static void reset(void) { cmd = C_NONE; app = theme = -1; shut = -1; had = 0; }

/* only absolute paths are checked: the terminal's current folder is its own business */
static void command(const char *s) {
    static const char *names[] = { "mkdir", "write", "rm", "cp", "mv", "cat", "ls", "append", "touch" };
    static const int kind[] = { C_MKDIR, C_WRITE, C_RM, C_CP, C_MV, C_LOOK, C_LOOK, C_APPEND, C_TOUCH };
    char w[12];
    const char *rest = word(s, w, sizeof(w));
    for (int i = 0; i < 9; i++) {
        if (strcmp(w, names[i])) continue;
        rest = word(rest, pa, sizeof(pa));
        if (pa[0] != '/') return;
        if (kind[i] == C_WRITE || kind[i] == C_APPEND) scopy(text, rest, sizeof(text));
        if (kind[i] == C_CP || kind[i] == C_MV) { word(rest, pb, sizeof(pb)); if (pb[0] != '/') return; }
        cmd = kind[i];
        int n = fs_lookup(0, pa);
        had = cmd == C_CP ? is_file(n) : n > 0;
        /* moving or copying into a folder keeps the name */
        if ((cmd == C_CP || cmd == C_MV) && (n = fs_lookup(0, pb)) >= 0 && files[n].is_dir) {
            const char *base = pa;
            for (const char *p = pa; *p; p++) if (*p == '/' && p[1]) base = p + 1;
            if (cmd == C_MV) { if (pb[strlen(pb) - 1] != '/') sadd(pb, "/", sizeof(pb)); sadd(pb, base, sizeof(pb)); }
        }
        return;
    }
}

void verify_command(const char *s) { reset(); command(s); }

void verify_begin(const char *s) {
    reset();
    int term = 0;
    while (*s && strncmp(s, "#> ", 3)) {
        char line[220], w[12];
        int n = 0;
        for (; *s && *s != '\n'; s++) if (n < (int)sizeof(line) - 1) line[n++] = *s;
        if (*s) s++;
        line[n] = 0;
        const char *a = word(line, w, sizeof(w));
        if (!strcmp(w, "open")) { app = shell_app(a); shut = -1; term = app == A_TERM; }
        else if (!strcmp(w, "close")) shut = shell_app(a);
        else if (!strcmp(w, "theme")) {
            for (int i = 0; i < THEME_COUNT; i++) {
                int k = 0; while (a[k] && (a[k] | 32) == (themes[i].name[k] | 32)) k++;
                if (!a[k] && !themes[i].name[k]) theme = i;
            }
        } else if (!strcmp(w, "type")) { if (term) command(a); }
        else command(line);                        /* a command given straight to the shell */
    }
}

const char *verify_end(void) {
    static char why[200];
    const char *bad = 0, *p = "";
    if (app >= 0 && app != A_AI && (!gui_is_open(app) || gui_active() != app)) bad = "the window is not in front";
    else if (shut >= 0 && shut != A_AI && gui_is_open(shut)) bad = "the window is still open";
    else if (theme >= 0 && theme_id != theme) bad = "the theme did not change";
    else if (cmd != C_NONE) {
        int a = fs_lookup(0, pa), b = fs_lookup(0, pb);
        p = pa;
        if (cmd == C_MKDIR && !(a >= 0 && files[a].is_dir)) bad = "the folder was not made: ";
        else if (cmd == C_LOOK && a < 0) bad = "there is no ";
        else if (cmd == C_RM && !had) bad = "there was nothing to delete at ";
        else if (cmd == C_RM && a >= 0) bad = "it is still there: ";
        else if (cmd == C_WRITE) {
            int len = strlen(text);
            if (!is_file(a) || files[a].size != len + 1 || strncmp(files[a].data, text, len)) bad = "the file does not hold the text: ";
        } else if (cmd == C_APPEND) {
            int len = strlen(text), at = is_file(a) ? files[a].size - len - 1 : -1;
            if (at < 0 || strncmp(files[a].data + at, text, len)) bad = "the line was not added to ";
        } else if (cmd == C_TOUCH && a < 0) bad = "the file was not made: ";
        else if (cmd == C_CP) {
            p = pb;
            if (!had) bad = "there was no file to copy to ";
            else {
                /* into a folder, this shell's cp does not work, so it fails here too */
                int same = is_file(b) && files[b].size == files[a].size;
                for (int i = 0; same && i < files[a].size; i++) same = files[a].data[i] == files[b].data[i];
                if (!same) bad = "the copy is missing or different: ";
            }
        } else if (cmd == C_MV && (!had || a >= 0 || b < 0)) bad = "it was not moved: ";
    }
    reset();
    if (!bad) return 0;
    scopy(why, bad, sizeof(why));
    if (contains(bad, ": ") || bad[strlen(bad) - 1] == ' ') sadd(why, p, sizeof(why));
    return why;
}

void screen_state(char *out, int cap) {
    int f = gui_active();
    scopy(out, "focus=", cap); sadd(out, f < 0 ? "none" : app_label(f), cap);
    sadd(out, " open=", cap);
    for (int i = 0, n = 0; i < APP_COUNT; i++)
        if (i != A_AI && gui_is_open(i)) { if (n++) sadd(out, ",", cap); sadd(out, app_label(i), cap); }
    if (gui_is_open(A_TERM)) { sadd(out, " term: ", cap); sadd(out, term_last(), cap); }
}
