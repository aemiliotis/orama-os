/* Assistant: TACT (tact.c) turns one request into a list of actions. It cannot chat or see results,
   so results are shown to the user. Destructive changes ask first unless autonomous mode is on.
   Studio uses the same model to turn a sentence into batch script lines.
   Demo mode runs an infinite human-paced productivity loop for client showcases. */
#include "os.h"
#include "tact.h"
static char *findstr(char *h, const char *n) {
    for (; *h; h++) {
        const char *a=h,*b=n;
        while (*a && *b && *a==*b) { a++; b++; }
        if (!*b) return h;
    }
    return 0;
}
#include "planner.h"
#include "verify.h"
#include "loom_atom.h"
extern const unsigned char _binary_atom_bin_start[], _binary_atom_bin_end[];

#include "web.h"

#define LOGN 200
#define LOGW 64
static char logl[LOGN][LOGW], input[600], last[600];
static int nlog, scroll, state, allow_all, studio, done_n, full, autonomous, demo_on, wait_auto, demo_i;
static uint32_t demo_pause, action_pause;
enum { NOMODEL, IDLE, THINKING, ASK, PAGE, ACTING };
static char tool[24], a1[256], a2[1500], result[4200], calls[3000], obj[2000];
static const char *next_call;
static const char *load_error = "No model was loaded at boot";
static void demo_kick(void);
/* model_job: a request is waiting for, or inside, tact_run; job_id changes when it is cancelled */
static int model_job, job_waiting;
static uint32_t job_id;
static void drop_job(void) {
    if (model_job) tact_cancel();
    model_job = job_waiting = 0;
    job_id++;
}

/* Short schemas → fewer encoder tokens per request (studio preloads system prompt once;
   Needle re-encodes tools every query, so size matters a lot). */
#define F(n, d, p) "{\"name\":\"" n "\",\"description\":\"" d "\",\"parameters\":{" p "}}"
#define P(n) "\"" n "\":{\"type\":\"string\"}"
static const char *TOOLS = "["
    F("list_files", "List folder", P("path")) ","
    F("read_file", "Read file", P("path")) ","
    F("write_file", "Write file", P("path") "," P("content")) ","
    F("append_file", "Append line", P("path") "," P("content")) ","
    F("delete_file", "Delete file", P("path")) ","
    F("make_folder", "Make folder", P("path")) ","
    F("move_file", "Move file", P("path") "," P("new_path")) ","
    F("open_app", "Open app: files term edit calc paint clock monitor settings browser network tasks piano wifi devices studio", P("app")) ","
    F("close_app", "Close app", P("app")) ","
    F("set_theme", "Theme: Blueprint Circuit Carbon Kiln", P("theme")) ","
    F("open_page", "Open URL", P("url")) ","
    F("run_script", "Run batch", P("name")) ","
    F("run_command", "Shell cmd", P("command")) ","
    F("type_text", "Type keys", P("text"))
    "]";
/* every action here becomes one line of a batch script */
static const char *STUDIO = "["
    F("open_app", "Open an app", P("app")) ","
    F("type_text", "Type text", P("text")) ","
    F("press_key", "Press enter, esc or backspace", P("key")) ","
    F("wait", "Wait", P("milliseconds")) ","
    F("click", "Click at a position", P("x") "," P("y")) ","
    F("move", "Move the pointer", P("x") "," P("y")) ","
    F("drag", "Drag from one position to another", P("x") "," P("y") "," P("x2") "," P("y2")) ","
    F("run_command", "Run a terminal command", P("command"))
    "]";

int ai_autonomous(void) { return autonomous; }
void ai_set_auto(int on) { autonomous = on ? 1 : 0; allow_all = autonomous; if (!on) full = 0; }

static void say(const char *who, const char *s) {
    char l[LOGW];
    scopy(l, who, LOGW);
    int n = strlen(l);
    for (;; s++) {
        if (*s == '\n' || !*s || n >= 58) {
            l[n] = 0;
            if (nlog == LOGN) { memmove(logl[0], logl[1], (LOGN - 1) * LOGW); nlog--; }
            scopy(logl[nlog++], l, LOGW);
            scopy(l, "  ", LOGW); n = 2;
            if (!*s) break;
            if (*s == '\n') { if (!s[1]) break; continue; }   /* no blank last line */
        }
        if ((unsigned char)*s >= 32) l[n++] = (unsigned char)*s < 127 ? *s : '?';
    }
    scroll = 0;
}
int ai_busy(void) { return state > IDLE || auto_busy() || demo_on; }
int ai_thinking(void) { return state == THINKING; }
void ai_report(const char *msg) { say("! ", msg); }
static void finish(const char *why) {
    if (why) say("", why);
    state = IDLE;
    if (!autonomous) allow_all = 0;
    wait_auto = 0; action_pause = 0;
    if (studio) studio_done(why);
    else if (demo_on) { demo_pause = ticks + 8; gui_open(A_AI); }   /* next Needle job almost immediately */
    else gui_open(A_AI);
}
void ai_stop(void) {
    drop_job();
    agent_stop();
    if (full) { full = autonomous = allow_all = 0; say("", "Full control OFF"); }
    if (demo_on) { demo_on = 0; autonomous = allow_all = 0; auto_stop(); say("", "Demo stopped."); state = IDLE; return; }
    if (state > IDLE || auto_busy()) { auto_stop(); finish("Stopped."); }
}

void ai_init(const void *model, uint32_t size, void *arena, uint32_t arena_size) {
    if (!model) return;
    const char *e = tact_load(model, size, arena, arena_size);
    if (e) { load_error = e; return; }
    /* Bind OS tool list once for TACT */
    static const char *TACT_TOOLS =
        "<tools>\nopen(app:string!) // open app\nrun(cmd:string!) // run shell\ntype(text:string!) // type text\nwrite_file(path:string!,content:string!) // write file\nread_file(path:string!) // read file\nmake_folder(path:string!) // create folder\nlist_files(path:string) // list dir\nbatch(name:string!) // run batch\nclose(app:string!) // close app\ndelete(path:string!) // delete file\nmove(path:string!,new_path:string!) // move file\nappend(path:string!,content:string!) // append line\ntheme(theme:string!) // set theme\nbrowse(url:string!) // open web page\npress(key:string!) // press key\nclick(x:string!,y:string!) // click\n";
    if (tact_bind(TACT_TOOLS) != 0) { load_error = "TACT bind failed"; return; }
    state = IDLE;
    gui_toast("TACT ready");
}
/* The planner decides first. Only a phrase it is not sure about goes to TACT. */
static char plan[MAX_SIZE];
const char *ai_ask_studio(const char *request) {
    if (state > IDLE) return "The assistant is busy";
    int risky, never;
    if (planner_plan(request, plan, sizeof(plan), &risky, &never)) { studio_insert(plan); studio_done(0); return 0; }
    if (state == NOMODEL) return "I did not understand (and TACT is not loaded)";
    scopy(last, request, sizeof(last));
    studio = 1; done_n = 0; state = THINKING;
    model_job = job_waiting = 1;
    return 0;
}

/* value of "key": a string with escapes resolved, or a bare number */
static int json_str(const char *j, const char *key, char *out, int cap) {
    char pat[24] = "\"";
    sadd(pat, key, sizeof(pat)); sadd(pat, "\":", sizeof(pat));
    out[0] = 0;
    const char *p = contains(j, pat);
    if (!p) return 0;
    p += strlen(pat);
    while (*p == ' ') p++;
    int quoted = *p == '"', n = 0;
    for (p += quoted; *p && n < cap - 1; p++) {
        char ch = *p;
        if (quoted ? ch == '"' : (ch == ',' || ch == '}')) break;
        if (quoted && ch == '\\' && p[1]) { ch = *++p; if (ch == 'n') ch = '\n'; else if (ch == 't') ch = ' '; }
        out[n++] = ch;
    }
    out[n] = 0;
    return 1;
}
/* copies the next {...} of the answer into obj; only complete objects count */
static int take_call(void) {
    const char *p = next_call;
    while (*p && *p != '{') p++;
    int depth = 0, str = 0, n = 0;
    for (; *p && n < (int)sizeof(obj) - 1; p++) {
        obj[n++] = *p;
        if (str) { if (*p == '\\' && p[1] && n < (int)sizeof(obj) - 1) obj[n++] = *++p; else if (*p == '"') str = 0; }
        else if (*p == '"') str = 1;
        else if (*p == '{') depth++;
        else if (*p == '}' && !--depth) { obj[n] = 0; next_call = p + 1; return 1; }
    }
    return 0;
}

static int is(const char *s) { return !strcmp(tool, s); }
static int secret(const char *s) { return contains(s, "ai.txt") != 0; }
/* 0 = safe, 1 = ask unless autonomous, 2 = always ask (reboot/shutdown) */
static int needs_ok(void) {
    if (is("run_command")) {
        static const char *safe[] = { "ls", "cat", "head", "pwd", "tree", "find", "grep", "wc", "date", "time", "uptime",
                                      "mem", "df", "ver", "help", "lspci", "ifconfig", "calc", "history", "echo", "mkdir",
                                      "touch", "write", "append", "cp", "mv", "rm", "cd", "cal", "ps", "du", "whoami" };
        if (!strncmp(a1, "reboot", 6) || !strncmp(a1, "shutdown", 8)) return 2;
        if (contains(a1, ">")) return autonomous ? 0 : 1;
        for (int i = 0; i < (int)(sizeof(safe) / sizeof(*safe)); i++) {
            int n = strlen(safe[i]);
            if (!strncmp(a1, safe[i], n) && (!a1[n] || a1[n] == ' ')) return 0;
        }
        return autonomous ? 0 : 1;
    }
    if (is("open_page")) return autonomous ? 0 : (contains(a1, "?") || strlen(a1) > 100);
    if (is("delete_file")) return autonomous ? 0 : 1;
    if (autonomous) return 0;                  /* fully autonomous: no prompts for ordinary writes/moves/types */
    return is("write_file") || is("append_file") || is("move_file") || is("run_script") || is("type_text")
        || is("press_key") || is("click") || is("drag");
}

static void shown(const char *s) { say("  ", s); }
static void next(void);
static void act(void) {
    result[0] = 0;
    if (secret(a1) || secret(a2)) { shown("That file is private."); next(); return; }
    int n = fs_lookup(0, a1);
    const char *bad = 0;                           /* set when the action did not happen */
    state = THINKING;
    if (is("list_files")) {
        if (n < 0 || !files[n].is_dir) scopy(result, "No such folder", sizeof(result));
        else for (int i = 0, c; (c = fs_child(n, i)) >= 0; i++) { sadd(result, files[c].name, sizeof(result)); sadd(result, files[c].is_dir ? "/\n" : "\n", sizeof(result)); }
    } else if (is("read_file")) {
        scopy(result, n <= 0 || files[n].is_dir ? "No such file" : files[n].data, sizeof(result));
    } else if (is("write_file") || is("append_file")) {
        if (n < 0) n = fs_make(0, a1, 0);
        int len = strlen(a2), ok = n > 0 && !files[n].is_dir;
        if (ok && is("write_file")) ok = fs_write(n, a2, len) >= 0;
        else if (ok) ok = fs_append(n, a2, len) >= 0 && fs_append(n, "\n", 1) >= 0;
        scopy(result, ok ? "Written" : "Cannot write there", sizeof(result));
    } else if (is("delete_file")) {
        scopy(result, n > 0 && !fs_remove(n) ? "Deleted" : "Could not delete (missing, or a folder that is not empty)", sizeof(result));
    } else if (is("make_folder")) {
        scopy(result, fs_make(0, a1, 1) > 0 ? "Folder made" : "Cannot create it", sizeof(result));
    } else if (is("move_file")) {
        scopy(result, n > 0 && !fs_move(n, 0, a2) ? "Moved" : "Cannot move it there", sizeof(result));
    } else if (is("run_command")) {
        verify_command(a1);
        shell_exec(a1, result, sizeof(result));
        bad = verify_end();
    } else if (is("set_theme")) {
        int i = 0; while (i < THEME_COUNT && (a1[0] | 32) != (themes[i].name[0] | 32)) i++;
        if (i == 1 && (a1[1] | 32) == 'a') i = 2;                     /* Circuit / Carbon */
        if (i == THEME_COUNT) scopy(result, "No such theme", sizeof(result));
        else { theme_id = i; scopy(result, "Theme changed", sizeof(result)); }
    } else if (is("open_app") || is("close_app")) {
        int a = shell_app(a1);
        if (a < 0 || a == A_AI) scopy(result, "No such app", sizeof(result));
        else if (tool[0] == 'o') { gui_open(a); scopy(result, "Opened", sizeof(result)); }
        else { gui_close(a); scopy(result, "Closed", sizeof(result)); }
    } else if (is("run_script")) {
        gui_minimize(A_AI);
        int ok = batch_run(a1);
        scopy(result, ok ? "Started" : "Could not do that", sizeof(result));
    } else if (is("type_text")) {
        /* human-paced typing: hand off to the automation engine */
        gui_minimize(A_AI);
        if (auto_type(a1)) {
            scopy(result, "Typing...", sizeof(result));
            shown(result);
            state = ACTING; wait_auto = 1; action_pause = ticks + 4;
            return;                            /* resume next() when typing finishes */
        }
        /* fallback: instant if automation is busy */
        for (const char *p = a1; *p; p++) gui_key((unsigned char)*p);
        scopy(result, "Typed", sizeof(result));
    } else if (is("press_key") || is("wait") || is("click") || is("move") || is("drag")) {
        char l[80], v[8];
        scopy(l, is("press_key") ? "press" : tool, sizeof(l));
        if (is("press_key") || is("wait")) { sadd(l, " ", sizeof(l)); sadd(l, a1, sizeof(l)); }
        else {
            static const char *keys[] = { "x", "y", "x2", "y2" };
            const char *args = contains(obj, "\"arguments\"");
            for (int i = 0; i < (tool[0] == 'd' ? 4 : 2); i++) { json_str(args, keys[i], v, sizeof(v)); sadd(l, " ", sizeof(l)); sadd(l, v, sizeof(l)); }
        }
        for (char *p = l; *p; p++) if (*p == '\n') *p = ' ';    /* one call, one batch line */
        gui_minimize(A_AI);
        if (auto_start(l)) { state = ACTING; wait_auto = 1; action_pause = ticks + 4; return; }
        scopy(result, "Could not do that", sizeof(result));
    } else if (is("open_page")) {
        gui_open(A_WEB); browser_go(a1); state = PAGE; return;
    } else scopy(result, "Unknown action", sizeof(result));
    shown(result[0] ? result : "(nothing)");
    static const char *failed[] = { "Cannot write there", "Could not delete", "Cannot create it", "Cannot move it",
                                    "No such theme", "No such app", "Could not do that", "Unknown action" };
    if (!is("run_command") && !is("read_file") && !is("list_files"))
        for (int i = 0; i < 8; i++) if (!strncmp(result, failed[i], strlen(failed[i]))) bad = result;
    if (is("make_folder") && n >= 0 && files[n].is_dir) bad = 0;       /* already there is fine */
    if ((is("read_file") || is("list_files")) && n < 0) bad = "There is nothing at that path";
    if (bad) {                                     /* later actions may depend on this one */
        if (bad != result) say("! ", bad);
        finish("Stopped, that step failed.");
        return;
    }
    /* short human pause between actions so the desktop is readable */
    action_pause = ticks + (autonomous || demo_on ? 4 : 8);
    state = ACTING;
}

static void studio_line(void) {
    char l[260] = "", x[8], y[8], x2[8], y2[8];
    const char *args = contains(obj, "\"arguments\"");
    if (is("open_app")) { scopy(l, "open ", 260); sadd(l, a1, 260); }
    else if (is("type_text")) {
        scopy(l, "type ", 260);
        for (const char *p = a1; *p; p++) {
            if (*p == '\n') { studio_insert(l); studio_insert("press enter"); scopy(l, "type ", 260); }
            else { char c[2] = { *p, 0 }; sadd(l, c, 260); }
        }
        if (!l[5]) return;
    } else if (is("press_key")) { scopy(l, "press ", 260); sadd(l, a1, 260); }
    else if (is("wait")) { scopy(l, "wait ", 260); sadd(l, a1, 260); }
    else if (is("run_command")) scopy(l, a1, 260);
    else if (is("make_folder")) { scopy(l, "mkdir ", 260); sadd(l, a1, 260); }
    else if (is("read_file")) { scopy(l, "cat ", 260); sadd(l, a1, 260); }
    else if (is("list_files")) { scopy(l, "ls ", 260); sadd(l, a1, 260); }
    else if (is("run_script")) { scopy(l, "batch ", 260); sadd(l, a1, 260); }
    else if (is("write_file")) { scopy(l, "write ", 260); sadd(l, a1, 260); sadd(l, " ", 260); sadd(l, a2, 260); }
    else if (is("click") || is("move") || is("drag")) {
        json_str(args, "x", x, 8); json_str(args, "y", y, 8); json_str(args, "x2", x2, 8); json_str(args, "y2", y2, 8);
        scopy(l, tool, 260);
        const char *v[4] = { x, y, x2, y2 };
        for (int i = 0; i < (tool[0] == 'd' ? 4 : 2); i++) { sadd(l, " ", 260); sadd(l, v[i], 260); }
    } else return;
    for (char *p = l; *p; p++) if (*p == '\n') *p = ' ';
    studio_insert(l);
}

static void next(void) {
    state = THINKING;
    if (!take_call()) {
        if (!done_n && !studio) say("AI: ", "I could not turn that into an action. Try naming the file or app.");
        finish(done_n ? 0 : studio ? "No script lines came out of that" : 0);
        return;
    }
    done_n++;
    a1[0] = a2[0] = 0;
    const char *args = contains(obj, "\"arguments\"");
    if (!json_str(obj, "name", tool, sizeof(tool)) || !args) { finish("The model wrote a request I could not read."); return; }
    static const char *first[] = { "path", "command", "app", "url", "name", "theme", "text", "key", "milliseconds" };
    for (int i = 0; i < 9; i++) if (json_str(args, first[i], a1, sizeof(a1))) break;
    if (!json_str(args, "content", a2, sizeof(a2))) json_str(args, "new_path", a2, sizeof(a2));
    if (studio) { studio_line(); next(); return; }
    char l[64]; scopy(l, tool, 64); sadd(l, " ", 64); say("> ", l);
    if (a1[0]) say("    ", a1);
    if (a2[0]) say("    ", a2);                      /* shown before approval */
    int risk = needs_ok();
    if (risk == 2 && full && disk_save() == 1) risk = 0;
    if (risk == 2 || (risk && !allow_all && !autonomous)) {
        state = ASK; gui_open(A_AI);
        say("? ", "Allow this? y = yes, n = no, a = yes for all of them");
        return;
    }
    act();
}
void ai_poll(void) {
    if (model_job) return;                          /* ai_work() handles it */
    if (state == PAGE && browser_text(result, sizeof(result))) {
        shown("Page opened");
        action_pause = ticks + 12;
        state = ACTING;
    } else if (state == ACTING) {
        if (wait_auto) {
            if (auto_busy()) return;
            wait_auto = 0;
            shown("Done");
            action_pause = ticks + 10;
        }
        if (ticks < action_pause) return;
        next();
    } else if (demo_on && state == IDLE) {
        demo_kick();                               /* next Needle job in the loop */
    }
}


/* ---------- Instant planner: map clear English → tool JSON with zero model latency.
   Needle remains fallback for anything this cannot parse. ---------- */
static int starts(const char *s, const char *p) {
    while (*p && (*s | 32) == (*p | 32)) { s++; p++; }
    return !*p;
}
static const char *skip_ws(const char *s) { while (*s == ' ') s++; return s; }
static void jesc(char *d, const char *s, int cap) {
    int n = 0;
    for (; *s && n < cap - 2; s++) {
        if (*s == '"' || *s == '\\') { if (n < cap - 3) { d[n++] = '\\'; d[n++] = *s; } }
        else if ((unsigned char)*s >= 32) d[n++] = *s;
    }
    d[n] = 0;
}
static void jcall(char *out, int cap, const char *name, const char *k1, const char *v1, const char *k2, const char *v2) {
    char e1[400], e2[1200];
    jesc(e1, v1 ? v1 : "", sizeof(e1));
    jesc(e2, v2 ? v2 : "", sizeof(e2));
    sadd(out, "{\"name\":\"", cap); sadd(out, name, cap); sadd(out, "\",\"arguments\":{", cap);
    if (k1) { sadd(out, "\"", cap); sadd(out, k1, cap); sadd(out, "\":\"", cap); sadd(out, e1, cap); sadd(out, "\"", cap); }
    if (k2) { sadd(out, ",\"", cap); sadd(out, k2, cap); sadd(out, "\":\"", cap); sadd(out, e2, cap); sadd(out, "\"", cap); }
    sadd(out, "}}", cap);
}
static int app_name(const char *s, char *out, int cap) {
    static const char *names[] = {
        "files","term","edit","calc","paint","clock","monitor","settings","snake","mines","2048",
        "help","browser","network","tasks","piano","wifi","devices","studio","terminal","editor","calculator"
    };
    static const char *map[] = {
        "files","term","edit","calc","paint","clock","monitor","settings","snake","mines","2048",
        "help","browser","network","tasks","piano","wifi","devices","studio","term","edit","calc"
    };
    for (int i = 0; i < 22; i++) {
        int n = strlen(names[i]);
        if (!strncmp(s, names[i], n) && (s[n] == 0 || s[n] == ' ')) { scopy(out, map[i], cap); return 1; }
    }
    return 0;
}
/* returns 1 and fills out with one or more concatenated {"name":...} objects */
static int plan_instant(const char *q, char *out, int cap) {
    char buf[240]; scopy(buf, q, sizeof(buf));
    for (char *p = buf; *p; p++) if (*p >= 'A' && *p <= 'Z') *p |= 32;
    const char *s = skip_ws(buf);
    out[0] = 0;

    /* open / close app */
    if (starts(s, "open the ") || starts(s, "open ")) {
        s = skip_ws(s + (starts(s, "open the ") ? 9 : 5));
        char app[24]; if (!app_name(s, app, sizeof(app))) return 0;
        jcall(out, cap, "open_app", "app", app, 0, 0); return 1;
    }
    /* natural: "i need to calculate", "calculate", "open snake" already covered */
    if (contains(s, "calcul")) {
        jcall(out, cap, "open_app", "app", "calc", 0, 0); return 1;
    }
    if (starts(s, "snake") || contains(s, "play snake")) {
        jcall(out, cap, "open_app", "app", "snake", 0, 0); return 1;
    }
    if (starts(s, "close the ") || starts(s, "close ")) {
        s = skip_ws(s + (starts(s, "close the ") ? 10 : 6));
        char app[24]; if (!app_name(s, app, sizeof(app))) return 0;
        jcall(out, cap, "close_app", "app", app, 0, 0); return 1;
    }
    /* theme */
    if (starts(s, "switch to the ") || starts(s, "set theme ") || starts(s, "theme ")) {
        if (starts(s, "switch to the ")) s += 14;
        else if (starts(s, "set theme ")) s += 10;
        else s += 6;
        s = skip_ws(s);
        char th[24]; int i = 0;
        while (s[i] && s[i] != ' ' && i < 22) { th[i] = s[i]; i++; } th[i] = 0;
        if (!th[0]) return 0;
        jcall(out, cap, "set_theme", "theme", th, 0, 0); return 1;
    }
    /* run command */
    if (starts(s, "run command ")) {
        jcall(out, cap, "run_command", "command", skip_ws(s + 12), 0, 0); return 1;
    }
    if (starts(s, "run ")) {
        jcall(out, cap, "run_command", "command", skip_ws(s + 4), 0, 0); return 1;
    }
    /* list / read */
    if (starts(s, "list files in ")) {
        jcall(out, cap, "list_files", "path", skip_ws(s + 14), 0, 0); return 1;
    }
    if (starts(s, "list ")) {
        jcall(out, cap, "list_files", "path", skip_ws(s + 5), 0, 0); return 1;
    }
    if (starts(s, "read file ")) {
        jcall(out, cap, "read_file", "path", skip_ws(s + 10), 0, 0); return 1;
    }
    if (starts(s, "read ")) {
        jcall(out, cap, "read_file", "path", skip_ws(s + 5), 0, 0); return 1;
    }
    /* type */
    if (starts(s, "type ")) {
        jcall(out, cap, "type_text", "text", s + 5, 0, 0); return 1;
    }
    /* make folder(s) – one or many paths starting with / */
    if (starts(s, "make folders ") || starts(s, "make folder ") || starts(s, "mkdir ")) {
        const char *p = s;
        if (starts(p, "make folders ")) p += 13;
        else if (starts(p, "make folder ")) p += 12;
        else p += 6;
        p = skip_ws(p);
        int n = 0;
        while (*p) {
            while (*p && *p != '/') p++;
            if (!*p) break;
            char path[128]; int i = 0;
            while (*p && *p != ' ' && *p != ',' && i < 126) path[i++] = *p++;
            path[i] = 0;
            if (path[0] == '/') { jcall(out, cap, "make_folder", "path", path, 0, 0); n++; }
            while (*p == ' ' || *p == ',' || (*p && starts(p, "and "))) {
                if (starts(p, "and ")) p += 4; else p++;
            }
        }
        return n > 0;
    }
    /* write CONTENT in PATH  OR  write PATH CONTENT (path starts with /) */
    if (starts(s, "write ")) {
        const char *rest = s + 6;
        const char *in = contains(rest, " in /");
        if (in) {
            char content[900], path[128];
            int cl = (int)(in - rest); if (cl > 898) cl = 898;
            memcpy(content, rest, cl); content[cl] = 0;
            while (cl > 0 && content[cl - 1] == ' ') content[--cl] = 0;
            scopy(path, in + 4, sizeof(path));
            jcall(out, cap, "write_file", "path", path, "content", content); return 1;
        }
        /* write /path content... */
        rest = skip_ws(rest);
        if (rest[0] == '/') {
            char path[128], content[900]; int i = 0;
            while (rest[i] && rest[i] != ' ' && i < 126) { path[i] = rest[i]; i++; }
            path[i] = 0;
            scopy(content, skip_ws(rest + i), sizeof(content));
            if (content[0]) { jcall(out, cap, "write_file", "path", path, "content", content); return 1; }
        }
    }
    /* natural productivity phrases → multi-tool without Needle/TACT */
    if (contains(s, "organize") || contains(s, "project files") || contains(s, "set up") || contains(s, "workspace")) {
        const char *path = contains(s, "/home") ? contains(s, "/home") : "/home/work";
        char folder[128]; scopy(folder, path, sizeof(folder));
        /* trim trailing words after path */
        for (char *p = folder; *p; p++) if (*p == ' ') { *p = 0; break; }
        jcall(out, cap, "make_folder", "path", folder, 0, 0);
        char note[128]; scopy(note, folder, sizeof(note)); sadd(note, "/status.txt", sizeof(note));
        jcall(out, cap, "write_file", "path", note, "content", "Status: workspace ready. Next: pilot checklist.");
        return 1;
    }
    if (contains(s, "status note") || contains(s, "status report") || (contains(s, "status") && contains(s, "/home"))) {
        const char *path = "/home/work/status.txt";
        if (contains(s, "/home")) {
            /* prefer explicit path if present */
            static char buf[128];
            const char *h = contains(s, "/home");
            int i=0; while (h[i] && h[i]!=' ' && i<120) { buf[i]=h[i]; i++; } buf[i]=0;
            if (buf[0]) { /* if no .txt, append */
                if (!contains(buf, ".txt")) sadd(buf, "/status.txt", sizeof(buf));
                path = buf;
            }
        }
        jcall(out, cap, "write_file", "path", path, "content", "Status note: demo stable. Next steps: pilot USB, collect feedback.");
        return 1;
    }
    return 0;
}

static void run_planned(void) {
    next_call = calls;
    done_n = 0;
    next();
}

/* True only for pure chat with no action intent – Atom <none> is advisory. */
static int looks_like_action(const char *s) {
    static const char *kw[] = {
        "open", "close", "write", "read", "run", "list", "make", "mkdir", "create",
        "type", "click", "move", "calc", "calcul", "terminal", "editor", "files",
        "folder", "file", "command", "theme", "snake", "paint", "clock", "browse",
        "delete", "copy", "rename", "tree", "save", "show", "start", "stop",
        "demo", "help", "search", "go to", "launch", "install", "download"
    };
    char b[240]; scopy(b, s, sizeof(b));
    for (char *p = b; *p; p++) if (*p >= 'A' && *p <= 'Z') *p |= 32;
    for (int i = 0; i < (int)(sizeof(kw) / sizeof(kw[0])); i++)
        if (contains(b, kw[i])) return 1;
    return 0;
}

/* "wifi ...", "connect to wifi <name> password <pw>": handled here so that the name keeps its capitals and the
   password never reaches the log, the terminal history or the model */
static int wifi_request(void) {
    static const char *join[] = { "connect to wifi ", "connect to the wifi ", "sindesou sto wifi ", "syndesou sto wifi " };
    char cmd[200] = "", out[512];
    if (!strncmp(input, "wifi ", 5)) scopy(cmd, input, sizeof(cmd));
    else if (!strcmp(input, "disconnect wifi") || !strcmp(input, "disconnect from wifi")) scopy(cmd, "wifi off", sizeof(cmd));
    else for (int i = 0; i < 4; i++) {
        int n = strlen(join[i]);
        if (strncmp(input, join[i], n)) continue;
        char name[40], *pw = contains(input + n, " password ");
        if (!pw) pw = contains(input + n, " kodiko ");
        int len = pw ? (int)(pw - (input + n)) : (int)strlen(input + n);
        if (len < 1 || len > 32) return 0;
        memcpy(name, input + n, len); name[len] = 0;
        scopy(cmd, "wifi connect \"", sizeof(cmd)); sadd(cmd, name, sizeof(cmd)); sadd(cmd, "\"", sizeof(cmd));
        if (pw) { sadd(cmd, " ", sizeof(cmd)); sadd(cmd, contains(pw + 1, " ") + 1, sizeof(cmd)); }
        break;
    }
    if (!cmd[0]) return 0;
    say("You: ", !strncmp(cmd, "wifi connect ", 13) ? "wifi connect ..." : cmd);
    memset(input, 0, sizeof(input));
    shell_exec(cmd, out, sizeof(out));
    memset(cmd, 0, sizeof(cmd));
    say("AI: ", out[0] ? out : "Opened Wi-Fi");
    return 1;
}

static const char *after(const char *s, const char *p) { int n = strlen(p); return strncmp(s, p, n) ? 0 : s + n; }
/* "draw ...", "in 10 seconds ...", "every 2 minutes ...", "timers", "cancel timers" */
static int agent_request(void) {
    static const char *verbs[] = { "draw ", "paint a ", "zografise ", "zwgrafise ", "sketch ", "sxediase ", "ftiakse zografia " };
    char msg[400] = "";
    const char *rest = 0;
    for (int i = 0; i < 7 && !rest; i++) rest = after(input, verbs[i]);
    if (rest) draw_request(rest, msg, sizeof(msg));
    else if (!strcmp(input, "timers")) timer_list(msg, sizeof(msg));
    else if (!strcmp(input, "cancel timers")) { agent_stop(); scopy(msg, "Timers cancelled", sizeof(msg)); }
    else {
        const char *p = after(input, "in "); int repeat = 0, v = 0, risky = 0, never = 0;
        if (!p) p = after(input, "after ");
        if (!p) p = after(input, "se ");
        if (!p && (p = after(input, "every "))) repeat = 1;
        if (!p && (p = after(input, "kathe "))) repeat = 1;
        if (!p || *p < '0' || *p > '9') return 0;
        while (*p >= '0' && *p <= '9' && v < 90000) v = v * 10 + *p++ - '0';
        while (*p == ' ') p++;
        if (*p == 'm' || *p == 'l') v *= 60;                 /* minutes, lepta */
        else if (*p != 's' && *p != 'd') return 0;           /* seconds, deuterolepta */
        while (*p && *p != ' ') p++;
        while (*p == ' ') p++;
        const char *todo = 0;
        for (int i = 0; i < 7 && !todo; i++) if (after(p, verbs[i])) todo = after(p, verbs[i]);
        if (todo) { scopy(plan, "draw ", sizeof(plan)); sadd(plan, todo, sizeof(plan)); }
        else if (!planner_plan(p, plan, sizeof(plan), &risky, &never)) scopy(msg, "I did not understand what to do then", sizeof(msg));
        if (!msg[0]) {
            if (never || (risky && !autonomous)) scopy(msg, "That changes things: type full or auto first. Restarts are never timed", sizeof(msg));
            else scopy(msg, timer_add(v, repeat, plan) > 0 ? "Timer set (type timers to see it)" : "Cannot set that timer", sizeof(msg));
        }
    }
    say("You: ", input); input[0] = 0;
    say("AI: ", msg);
    return 1;
}

static void submit(void) {
    if (!input[0] || state > IDLE) return;
    /* whole words, not single letters: a phrase may start with d or m */
    if (!strcmp(input, "demo")) { input[0] = 0; demo_start(); return; }
    if (!strcmp(input, "auto")) {
        input[0] = 0; autonomous = !autonomous; allow_all = autonomous; full = 0;
        say("", autonomous ? "Autonomous mode ON - actions run without asking" : "Autonomous mode OFF - changes need approval");
        gui_toast(autonomous ? "Auto ON" : "Auto OFF");
        return;
    }
    if (!strcmp(input, "full")) {
        input[0] = 0; full = !full; autonomous = allow_all = full;
        say("", full ? "Full control ON: nothing asks first, reboot included. Esc stops" : "Full control OFF");
        gui_toast(full ? "Full control ON" : "Full control OFF");
        return;
    }
    if (wifi_request()) return;
    if (agent_request()) return;
    static char reply[MAX_SIZE];
    if (assist(input, autonomous, reply, sizeof(reply))) {
        say("You: ", input); input[0] = 0;
        say("AI: ", reply);
        if (contains(reply, "\n")) {                       /* the bar shows one line only: list it in Terminal */
            int n = fs_lookup(0, "/home/answer.txt");
            if (n <= 0) n = fs_make(0, "/home/answer.txt", 0);
            static char out[MAX_SIZE];
            if (n > 0 && fs_write(n, reply, strlen(reply)) >= 0) { gui_open(A_TERM); shell_exec("cat /home/answer.txt", out, sizeof(out)); }
        }
        return;
    }
    agent_snapshot();                                  /* "undo" returns the files to this point */
    say("You: ", input);
    studio = 0; done_n = 0;
    if (!autonomous) allow_all = 0;
    scopy(last, input, sizeof(last));
    input[0] = 0;
    int risky, never;
    if (planner_plan(last, plan, sizeof(plan), &risky, &never)) {
        int power = contains(plan, "reboot") || contains(plan, "shutdown");
        int go = full && (!power || disk_save() == 1);    /* never lose files to a restart */
        if (full && power && !go) say("! ", "Files could not be saved, so I will not restart by myself");
        if (!go && (never || (risky && !autonomous))) {   /* show it first; the person presses Run */
            gui_open(A_STUDIO); studio_insert(plan);
            say("AI: ", "Read the steps in Studio, then press Run."); gui_toast("Elegxe kai pata Run");
        } else if (auto_start(plan)) say("AI: ", "Planner: running the steps (Esc stops)");
        else say("AI: ", "Still busy with the previous steps");
        return;
    }
    if (!tact_ready()) { say("AI: ", load_error ? load_error : "TACT not loaded"); return; }
    say("AI: ", "Planner is not sure, asking TACT");
    say("  not understood: ", planner_miss());
    state = THINKING;
    gui_toast("TACT thinking…");
    model_job = job_waiting = 1;
}

/* TACT short names -> executor tool and argument ids */
static void map_names(char *buf, int cap) {
    /* Map TACT short names → executor tool ids */
    {
        static const char *map[][2] = {
            {"\"name\":\"open\"", "\"name\":\"open_app\""},
            {"\"name\":\"run\"", "\"name\":\"run_command\""},
            {"\"name\":\"type\"", "\"name\":\"type_text\""},
            {"\"name\":\"batch\"", "\"name\":\"run_script\""},
            {"\"name\":\"click\"", "\"name\":\"click\""},
            {"\"name\":\"close\"", "\"name\":\"close_app\""},
            {"\"name\":\"delete\"", "\"name\":\"delete_file\""},
            {"\"name\":\"move\"", "\"name\":\"move_file\""},
            {"\"name\":\"append\"", "\"name\":\"append_file\""},
            {"\"name\":\"theme\"", "\"name\":\"set_theme\""},
            {"\"name\":\"browse\"", "\"name\":\"open_page\""},
            {"\"name\":\"press\"", "\"name\":\"press_key\""},
            {"\"cmd\":", "\"command\":"},
            {0,0}
        };
        for (int i = 0; map[i][0]; i++) {
            char *at = buf;
            while ((at = findstr(at, map[i][0])) != 0) {
                int oldl = strlen(map[i][0]), newl = strlen(map[i][1]);
                if (newl != oldl) {
                    /* shift for different length */
                    int rest = strlen(at + oldl) + 1;
                    if ((int)strlen(buf) + (newl - oldl) < (int)cap) {
                        memmove(at + newl, at + oldl, rest);
                        memcpy(at, map[i][1], newl);
                    }
                    at += newl;
                } else {
                    memcpy(at, map[i][1], newl);
                    at += newl;
                }
            }
        }
    }
}

/* Called from the main loop, not from inside gui_step(), so the desktop can keep running. */
void ai_work(void) {
    if (!job_waiting) return;
    job_waiting = 0;
    uint32_t id = job_id;
    char buf[3000];
    int err = tact_run(last, buf, sizeof(buf));
    if (id != job_id) return;                       /* stopped meanwhile */
    model_job = 0;
    if (err) {
        say("AI: ", "TACT failed");
        state = IDLE;
        if (demo_on) demo_pause = ticks + 40;
        return;
    }
    map_names(buf, sizeof(buf));
    scopy(calls, buf, sizeof(calls));
    next_call = calls;
    say("TACT: ", calls);
    next();
}

static const char *demo_jobs[] = {
    "open terminal",
    "make folder /home/work",
    "write file /home/work/status.txt with content pilot ready",
    "open files",
    "list files in /home/work",
    "open calc",
};
#define DEMO_N (int)(sizeof(demo_jobs)/sizeof(demo_jobs[0]))

static void demo_kick(void) {
    if (!demo_on || state > IDLE || auto_busy()) return;
    if (demo_pause && ticks < demo_pause) return;
    demo_pause = 0;
    if (demo_i >= DEMO_N) {
        demo_i = 0;
        say("", "--- TACT cycle complete – next loop ---");
        demo_pause = ticks + 20;
        return;
    }
    const char *job = demo_jobs[demo_i++];
    say("You: ", job);
    studio = 0; done_n = 0; allow_all = 1; autonomous = 1;
    int risky, never;                                /* the planner first: TACT often gets app names wrong */
    if (planner_plan(job, plan, sizeof(plan), &risky, &never) && !never) { auto_start(plan); demo_pause = ticks + 40; return; }
    if (!tact_ready()) { say("! ", "TACT not ready"); demo_pause = ticks + 60; return; }
    scopy(last, job, sizeof(last));
    state = THINKING;
    gui_toast("TACT…");
    model_job = job_waiting = 1;
}

void demo_restart(void) {
    if (!demo_on) return;
    demo_i = 0;
    demo_pause = ticks + 40;
}

void demo_start(void) {
    drop_job();
    if (state > IDLE) { auto_stop(); state = IDLE; }
    auto_stop();
    demo_on = 1;
    full = 0;
    autonomous = 1;
    allow_all = 1;
    demo_i = 0;
    demo_pause = ticks + 15;
    say("You: ", "Start TACT productivity demo");
    say("AI: ", "TACT decides every action (Esc stops).");
    gui_open(A_AI);
    gui_toast("TACT demo – Esc stops");
    demo_kick();
}

static void key(int k) {
    int n = strlen(input);
    if (state == ASK) {
        if (k == 'y' || k == 'a') { allow_all = k == 'a' || autonomous; act(); }
        else if (k == 'n') finish("Cancelled. Nothing else was done.");
        return;
    }
    if (k == K_PGUP) { if (scroll < nlog - 5) scroll += 3; }
    else if (k == K_PGDN) scroll = scroll > 3 ? scroll - 3 : 0;
    else if (k == K_UP) scopy(input, last, sizeof(input));
    else if (k == K_DOWN) input[0] = 0;
    else if (k == '\b') { if (n) input[n - 1] = 0; }
    else if (k == '\n' || k == '\r') submit();
    else if (k >= 32 && k < 127 && n < (int)sizeof(input) - 2) { input[n] = k; input[n + 1] = 0; }
}
/* Single-line desktop command bar – no window, does not cover other apps */
static void draw(int x, int y, int w, int h) {
    (void)h;
    /* left badge */
    fb_round(x + 4, y + 5, 28, 20, 6, 0x22D3EE, 200);
    fb_text(x + 10, y + 11, "AI", 0x0F172A);

    /* status – thinking/acting always win over old log lines */
    char st[80];
    uint32_t scol = 0x94A3B8;
    if (state == NOMODEL) scopy(st, load_error, 70);
    else if (state == THINKING) {
        scopy(st, "Thinking ", 80); saddn(st, tact_progress(), 80); sadd(st, "%…", 80);
        scol = 0x22D3EE;
    } else if (state == ASK) { scopy(st, "Allow? y/n/a", 80); scol = 0xFBBF24; }
    else if (state == ACTING || auto_busy()) {
        scopy(st, demo_on ? "Demo running" : "Working…", 80); scol = 0x4ADE80;
    } else if (nlog) scopy(st, logl[nlog - 1], 52);
    else scopy(st, autonomous ? "Auto ready" : "Ready – type & Enter", 80);
    fb_text(x + 38, y + 4, st, scol);

    /* input field */
    int ix = x + 38, iy = y + 14, iw = w - 160;
    if (iw < 80) iw = 80;
    fb_round(ix, iy, iw, 14, 4, 0x1E293B, 256);
    int cols = iw / 8 - 1, off = (int)strlen(input) - cols;
    if (off < 0) off = 0;
    fb_text(ix + 4, iy + 3, input[0] ? input + off : "Ask…  (Enter)", input[0] ? 0xF8FAFC : 0x64748B);
    /* caret blink when focused looks active via status colour */

    /* compact action chips on the right */
    int bx = x + w - 112;
    fb_round(bx, y + 6, 36, 18, 4, 0x334155, 256);
    fb_text(bx + 6, y + 11, "demo", 0xE2E8F0);
    fb_round(bx + 40, y + 6, 36, 18, 4, autonomous ? 0x0B8F8C : 0x334155, 256);
    fb_text(bx + 46, y + 11, "auto", 0xE2E8F0);
    fb_round(bx + 80, y + 6, 28, 18, 4, 0x334155, 256);
    fb_text(bx + 86, y + 11, "esc", 0xE2E8F0);
}
static int tick(void) {
    static int was, was_busy;
    static uint32_t drawn;
    int busy = state > IDLE || auto_busy() || demo_on;
    int gap = state == THINKING ? 25 : 10;   /* redrawing takes time from the model */
    int r = was != state || was_busy != busy || (busy && ticks - drawn >= (uint32_t)gap);
    if (r) { was = state; was_busy = busy; drawn = ticks; }
    return r;
}
static void click(int x, int y, int button) {
    (void)y; (void)button;
    /* chips: demo | auto | esc – coords relative to bar client */
    int w = SCR_W - 88;
    int bx = w - 112;
    if (x >= bx && x < bx + 36) demo_start();
    else if (x >= bx + 40 && x < bx + 76) {
        autonomous = !autonomous;
        allow_all = autonomous;
        say("", autonomous ? "Autonomous mode ON" : "Autonomous mode OFF");
        gui_toast(autonomous ? "Auto ON" : "Auto OFF");
    } else if (x >= bx + 80) {
        ai_stop();
    }
}
const App app_ai = { "Assistant", "", 0x0F172A, SCR_W - 88, 30, 0, draw, key, click, 0, tick };
