/* Web browser, network tools, tasks and piano */
#include "os.h"
#include "net.h"
#include "web.h"
#include "wlan.h"

int http_owner;

/* ---------- browser ---------- */
#define ULEN 256
static char url[ULEN] = "about:home", edit[ULEN], hist[12][ULEN], title[64];
static const char *page = "", *message = "";
static int nhist, scroll, total, typing, loading, redirects, plain;
static struct { int x, y, w, h; const char *href; int len; } links[64];
static int nlinks;
static char filepage[MAX_SIZE], webpage[HTTP_MAX + 1];    /* own copy: the connection is shared */

static const char home[] =
    "<title>Home</title><h1>Welcome to the web</h1><p>Type an address above and press Enter.</p>"
    "<h2>Try these</h2><ul><li><a href=\"https://example.com/\">example.com</a></li>"
    "<li><a href=\"http://info.cern.ch/\">info.cern.ch, the first website</a></li>"
    "<li><a href=\"http://neverssl.com/\">neverssl.com</a></li>"
    "<li><a href=\"file:/readme.txt\">Read the local readme</a></li></ul>"
    "<p>HTTPS certificates are checked. The browser shows text and links, not images or scripts.</p>";

static void load(void) {
    scroll = 0; title[0] = 0; plain = 0; loading = 0; message = ""; page = "";
    if (!strcmp(url, "about:home")) { page = home; return; }
    if (!strncmp(url, "file:", 5)) {
        int n = fs_lookup(0, url + 5);
        if (n <= 0 || files[n].is_dir) { message = "File not found"; return; }
        memcpy(filepage, files[n].data, files[n].size); filepage[files[n].size] = 0;
        page = filepage; plain = !contains(filepage, "<");
        return;
    }
    http_owner = 1; loading = 1; http_get(url);
}
static void visit(const char *u) {
    if (nhist == 12) { memmove(hist[0], hist[1], 11 * ULEN); nhist--; }
    scopy(hist[nhist++], url, ULEN);
    redirects = 0;
    scopy(url, u, ULEN); load();
}
/* turn a link into an absolute address; u may point into the page buffer */
static void absolute(char *out, const char *u, int len) {
    char rel[ULEN];
    if (len > ULEN - 1) len = ULEN - 1;
    memcpy(rel, u, len); rel[len] = 0;
    char *hash = contains(rel, "#"); if (hash) *hash = 0;
    if (contains(rel, "://") || !strncmp(rel, "about:", 6) || !strncmp(rel, "file:", 5)) { scopy(out, rel, ULEN); return; }
    if (rel[0] == '/' && rel[1] == '/') { scopy(out, contains(url, "https:") == url ? "https:" : "http:", ULEN); sadd(out, rel, ULEN); return; }
    char base[ULEN]; scopy(base, url, ULEN);
    if (!strncmp(base, "http://", 7) || !strncmp(base, "https://", 8)) {
        char *s = base + (base[4] == 's' ? 8 : 7); while (*s && *s != '/' && *s != '?') s++;
        if (rel[0] == '/') *s = 0;
        else if (rel[0]) {
            char *q = contains(s, "?"); if (q) *q = 0;
            char *last = 0; for (char *p = s; *p; p++) if (*p == '/') last = p;
            if (last) last[1] = 0; else { s[0] = '/'; s[1] = 0; }
        }
    }
    scopy(out, base, ULEN); sadd(out, rel, ULEN);
}
void browser_go(const char *u) {
    char full[ULEN];
    if (contains(u, "://") || !strncmp(u, "about:", 6) || !strncmp(u, "file:", 5)) scopy(full, u, ULEN);
    else { scopy(full, "https://", ULEN); sadd(full, u, ULEN); }
    typing = 0; visit(full);
}
static void back(void) { if (nhist) { scopy(url, hist[--nhist], ULEN); redirects = 0; load(); } }
static int web_tick(void) {
    if (!loading) return 0;
    if (http_owner != 1) { loading = 0; message = "Loading was interrupted by a download"; return 1; }
    if (http_state < H_DONE) return 0;
    loading = 0;
    if (http_state == H_ERROR) { message = http_error; return 1; }
    const char *loc = http_header("location");
    if (http_status >= 300 && http_status < 400 && loc) {
        int n = 0; while (loc[n] && loc[n] != '\r' && loc[n] != '\n') n++;
        char next[ULEN]; absolute(next, loc, n);
        scopy(url, next, ULEN);
        if (++redirects > 5) message = "Too many redirects";
        else load();
        return 1;
    }
    const char *type = http_header("content-type");
    plain = type && !strncmp(type, "text/plain", 10);
    scopy(webpage, http_body, sizeof(webpage));
    page = webpage;
    return 1;
}
static int tag_is(const char *t, const char *name);
static void absolute(char *out, const char *u, int len);
static int web_tick(void);
/* the page as plain text with link targets, for the assistant */
int browser_text(char *o, int cap) {
    web_tick();
    if (loading) return 0;
    if (message[0]) { scopy(o, "Cannot open the page: ", cap); sadd(o, message, cap); return 1; }
    int n = 0, skip = 0, space = 0;
    char href[ULEN]; href[0] = 0;
    for (const char *p = page; *p && n < cap - ULEN - 8; ) {
        if (*p == '<' && !plain) {
            const char *t = p + 1; int close = *t == '/'; t += close;
            const char *e = t; while (*e && *e != '>') e++;
            if (tag_is(t, "script") || tag_is(t, "style")) skip = !close;
            else if (tag_is(t, "a") && !close) {
                href[0] = 0;
                for (const char *a = t; a + 6 < e; a++) if (tag_is(a, "href") && a[4] == '=') {
                    const char *v = a + 5; char q = (*v == '"' || *v == '\'') ? *v++ : 0;
                    const char *z = v; while (z < e && (q ? *z != q : *z != ' ')) z++;
                    absolute(href, v, z - v); break;
                }
            } else if (tag_is(t, "a") && href[0]) { o[n++] = ' '; o[n++] = '['; for (char *h = href; *h; h++) o[n++] = *h; o[n++] = ']'; href[0] = 0; }
            space = 1; p = *e ? e + 1 : e; continue;
        }
        if (!skip) {
            if (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') space = 1;
            else { if (space && n) o[n++] = ' '; space = 0; o[n++] = *p; }
        }
        p++;
    }
    o[n] = 0;
    if (!n) scopy(o, "(the page has no text)", cap);
    return 1;
}
static int tag_is(const char *t, const char *name) {
    while (*name) if ((*t++ | 32) != *name++) return 0;
    return !((*t | 32) >= 'a' && (*t | 32) <= 'z');
}
/* lay out the page and draw the visible lines; returns total height */
static int render(int x, int y, int w, int h) {
    int cx = 0, cy = 8, sc = 1, pre = plain, skip = 0, intitle = 0, space = 0, llen = 0;
    const char *href = 0, *p = page;
    nlinks = 0; title[0] = 0;
    #define BREAK(extra) do { if (cx) { cy += 8 * sc + 6; cx = 0; } cy += (extra); space = 0; } while (0)
    #define VISIBLE (cy - scroll >= 0 && cy - scroll < h - 12)
    while (*p) {
        if (*p == '<' && !plain) {
            if (!strncmp(p, "<!--", 4)) { char *e = contains(p + 4, "-->"); p = e ? e + 3 : p + strlen(p); continue; }
            const char *t = p + 1;
            int close = *t == '/'; t += close;
            const char *end = t; while (*end && *end != '>') end++;
            if (tag_is(t, "script") || tag_is(t, "style")) skip = !close;
            else if (tag_is(t, "title")) intitle = !close;
            else if (tag_is(t, "h1")) { BREAK(6); sc = close ? 1 : 2; }
            else if (tag_is(t, "h2") || tag_is(t, "h3") || tag_is(t, "p") || tag_is(t, "ul") || tag_is(t, "ol")) BREAK(6);
            else if (tag_is(t, "br") || tag_is(t, "div") || tag_is(t, "tr")) BREAK(0);
            else if (tag_is(t, "li") && !close) { BREAK(0); if (VISIBLE) fb_round(x + 14, y + cy - scroll + 2, 5, 5, 2, T.accent, 256); cx = 16; }
            else if (tag_is(t, "pre")) { BREAK(4); pre = !close; }
            else if (tag_is(t, "a")) {
                href = 0;
                if (!close) for (const char *a = t; a + 6 < end; a++)
                    if (tag_is(a, "href") && a[4] == '=') {
                        const char *v = a + 5; char q = (*v == '"' || *v == '\'') ? *v++ : 0;
                        const char *e = v; while (e < end && (q ? *e != q : *e != ' ')) e++;
                        href = v; llen = e - v; break;
                    }
            }
            p = *end ? end + 1 : end; continue;
        }
        if (skip) { p++; continue; }
        /* collect one word or one whitespace character */
        char word[64]; int n = 0;
        while (*p && n < 62) {
            unsigned char c = *p;
            if ((c == ' ' || c == '\n' || c == '\t' || c == '\r') || (c == '<' && !plain)) break;
            if (c == '&' && !plain) {
                static const struct { const char *e; char c; } ent[] = { {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'},
                    {"&quot;", '"'}, {"&#39;", '\''}, {"&apos;", '\''}, {"&nbsp;", ' '}, {"&mdash;", '-'}, {"&copy;", 'c'} };
                int i = 0; while (i < 9 && strncmp(p, ent[i].e, strlen(ent[i].e))) i++;
                if (i < 9) { word[n++] = ent[i].c; p += strlen(ent[i].e); continue; }
            }
            if (c >= 128) { if (c >= 0xC0) word[n++] = '?'; p++; continue; }
            word[n++] = c; p++;
        }
        word[n] = 0;
        if (n) {
            if (intitle) { if (title[0]) sadd(title, " ", 64); sadd(title, word, 64); continue; }
            int cw = 8 * sc, gap = space && cx && !pre ? cw : 0;
            if (cx && cx + gap + n * cw > w - 24) { BREAK(0); gap = 0; }
            cx += gap;
            for (int i = 0; i < n; i++) {
                if (cx + cw > w - 24) { BREAK(0); }
                if (VISIBLE) {
                    uint32_t col = href ? T.accent : T.text;
                    int px = x + 12 + cx, py = y + cy - scroll;
                    fb_char(px, py, word[i], col, sc);
                    if (href) {
                        fb_rect(px, py + 8 * sc + 2, cw, 1, col);
                        if (nlinks && links[nlinks - 1].href == href && links[nlinks - 1].y == py) links[nlinks - 1].w = px + cw - links[nlinks - 1].x;
                        else if (nlinks < 64) { links[nlinks].x = px; links[nlinks].y = py; links[nlinks].w = cw; links[nlinks].h = 8 * sc + 4; links[nlinks].href = href; links[nlinks].len = llen; nlinks++; }
                    }
                }
                cx += cw;
            }
            space = 0;
        } else if (*p && *p != '<') {
            if (pre && *p == '\n') { if (!cx) cy += 14; BREAK(0); }
            else if (pre && *p == ' ') cx += 8 * sc;
            else space = 1;
            p++;
        } else if (*p == '<' && plain) { if (VISIBLE) fb_char(x + 12 + cx, y + cy - scroll, '<', T.text, 1); cx += 8; p++; }
    }
    return cy + 24;
}
static int ox, oy;                               /* client origin, for link hit tests */
static void btn(int x, int y, int w, const char *s, uint32_t c) {
    fb_round(x, y, w, 22, 8, c, 256);
    fb_text(x + (w - (int)strlen(s) * 8) / 2, y + 7, s, 0xFFFFFF);
}
static void web_draw(int x, int y, int w, int h) {
    ox = x; oy = y;
    fb_rect(x, y, w, h, T.win);
    btn(x + 8, y + 6, 28, "<", nhist ? T.accent : 0x94A3B8);
    btn(x + 40, y + 6, 28, "R", T.accent);
    btn(x + 72, y + 6, 28, "H", T.accent);
    fb_round(x + 106, y + 6, w - 114, 22, 10, typing ? T.accent : 0x94A3B8, 90);
    const char *u = typing ? edit : url;
    int cols = (w - 132) / 8, off = (int)strlen(u) - cols;
    fb_text(x + 116, y + 13, u + (typing && off > 0 ? off : 0), T.text);
    if (typing) fb_rect(x + 116 + (int)(strlen(u) - (off > 0 ? off : 0)) * 8, y + 11, 2, 12, T.accent);
    fb_rect(x, y + 34, w, 1, 0x94A3B8);
    int vy = y + 36, vh = h - 56;
    if (loading) fb_text(x + 16, vy + 16, http_state == H_DNS ? "Looking up the host..." : http_state == H_CONNECT ? "Connecting..." : http_state == H_TLS ? "Securing the connection..." : "Receiving...", T.dim);
    else if (message[0]) {
        fb_text_big(x + 16, vy + 16, "Can't open page", T.text, 2);
        char line[80]; scopy(line, message, (w - 32) / 8 + 1); fb_text(x + 16, vy + 48, line, T.dim);
    } else {
        fb_clip(x, vy, w - 8, vh);
        total = render(x, vy, w - 8, vh);
        fb_noclip();
        if (total > vh) {
            int th = vh * vh / total < 20 ? 20 : vh * vh / total, max = total - vh;
            fb_round(x + w - 7, vy + (vh - th) * (scroll < max ? scroll : max) / max, 5, th, 2, T.accent, 180);
        }
    }
    fb_rect(x, y + h - 20, w, 1, 0x94A3B8);
    char s[96] = "";
    if (http_status && !strncmp(url, "http", 4)) { scopy(s, url[4] == 's' ? "Secure  HTTP " : "Not secure  HTTP ", 96); saddn(s, http_status, 96); sadd(s, "  ", 96); }
    sadd(s, title, 96); sadd(s, "", 96); s[(w - 16) / 8] = 0;
    fb_text(x + 8, y + h - 12, s, T.dim);
}
static void scroll_by(int d) {
    int max = total - 340;
    scroll += d;
    if (scroll > max) scroll = max;
    if (scroll < 0) scroll = 0;
}
static void web_click(int cx, int cy, int b) {
    (void)b;
    if (cy >= 6 && cy < 28) {
        typing = 0;
        if (cx >= 8 && cx < 36) back();
        else if (cx >= 40 && cx < 68) load();
        else if (cx >= 72 && cx < 100) visit("about:home");
        else if (cx >= 106) { typing = 1; edit[0] = 0; }
        return;
    }
    typing = 0;
    if (loading || message[0]) return;
    for (int i = 0; i < nlinks; i++)
        if (cx + ox >= links[i].x && cx + ox < links[i].x + links[i].w && cy + oy >= links[i].y - 2 && cy + oy < links[i].y + links[i].h) {
            char next[ULEN]; absolute(next, links[i].href, links[i].len);
            visit(next); return;
        }
}
static void web_key(int k) {
    if (typing) {
        int n = strlen(edit);
        if (k == 27) typing = 0;
        else if (k == '\b') { if (n) edit[n - 1] = 0; }
        else if (k == '\n') { if (n) browser_go(edit); typing = 0; }
        else if (k > 32 && k < 127 && n < ULEN - 10) { edit[n] = k; edit[n + 1] = 0; }
        return;
    }
    if (k == CTRL('l') || k == '/') { typing = 1; edit[0] = 0; }
    else if (k == K_UP) scroll_by(-28);
    else if (k == K_DOWN) scroll_by(28);
    else if (k == K_PGUP) scroll_by(-300);
    else if (k == K_PGDN || k == ' ') scroll_by(300);
    else if (k == '\b') back();
    else if (k == CTRL('s') && page[0]) {
        int n = fs_lookup(0, "/home/page.txt");
        if (n < 0) n = fs_make(0, "/home/page.txt", 0);
        if (n > 0 && fs_write(n, page, strlen(page)) >= 0) gui_toast("Saved to /home/page.txt");
    }
}
static void web_open(void) { if (!page[0] && !loading) load(); }
const App app_web = { "Browser", "", 0x0EA5E9, 640, 440, web_open, web_draw, web_key, web_click, 0, web_tick };

/* ---------- network tools ---------- */
static char host[64] = "example.com", out[6][56];
static int njob;
static void say(const char *a, const char *b) {
    memmove(out[0], out[1], 5 * 56);
    scopy(out[5], a, 56); sadd(out[5], b, 56);
}
static void net_act(int a) {
    if (a == 2) { net_dhcp(); say("Asking for a new address...", ""); return; }
    if (!host[0]) return;
    njob = a == 0 ? 1 : 2;
    net_resolve(host); say(a == 0 ? "Ping " : "Lookup ", host);
}
static int net_tick(void) {
    uint32_t ip; char s[24];
    if (njob == 1 || njob == 2) {
        int r = net_resolve_result(&ip);
        if (!r) return 0;
        if (r < 0) { say("  Host not found", ""); njob = 0; return 1; }
        net_ip_str(ip, s); say("  Address ", s);
        if (njob == 1) { net_ping(ip); njob = 3; } else njob = 0;
        return 1;
    }
    if (njob == 3) {
        int r = net_ping_result();
        if (r == -1) return 0;
        if (r < 0) say("  No reply", ""); else { s[0] = 0; saddn(s, r, 24); sadd(s, " ms", 24); say("  Reply in ", s); }
        njob = 0; return 1;
    }
    return 0;
}
static void info(int x, int y, const char *k, const char *v) { fb_text(x, y, k, T.dim); fb_text(x + 96, y, v, T.text); }
static void net_draw(int x, int y, int w, int h) {
    (void)h;
    char s[24];
    fb_round(x + 12, y + 14, 10, 10, 5, net.configured ? 0x22C55E : 0xF59E0B, 256);
    fb_text(x + 30, y + 16, !net.present ? "No supported network card" : net.configured ? "Connected" : "Waiting for an address", T.text);
    net_ip_str(net.ip, s); info(x + 12, y + 36, "Address", s);
    net_ip_str(net.gateway, s); info(x + 12, y + 52, "Gateway", s);
    net_ip_str(net.dns, s); info(x + 12, y + 68, "DNS", s);
    for (int i = 0; i < 6; i++) { s[i * 3] = "0123456789ABCDEF"[net.mac[i] >> 4]; s[i * 3 + 1] = "0123456789ABCDEF"[net.mac[i] & 15]; s[i * 3 + 2] = i < 5 ? ':' : 0; }
    info(x + 12, y + 84, "Hardware", s);
    s[0] = 0; saddn(s, net.rx, 24); sadd(s, " / ", 24); saddn(s, net.tx, 24); info(x + 12, y + 100, "Rx / Tx", s);
    fb_round(x + 12, y + 122, w - 24, 24, 8, 0x94A3B8, 90);
    fb_text(x + 20, y + 130, host, T.text);
    fb_rect(x + 20 + (int)strlen(host) * 8, y + 128, 2, 12, T.accent);
    btn(x + 12, y + 154, 90, "Ping", T.accent);
    btn(x + 108, y + 154, 90, "Look up", T.accent);
    btn(x + 204, y + 154, 120, "Renew DHCP", T.accent);
    for (int i = 0; i < 6; i++) fb_text(x + 12, y + 188 + i * 15, out[i], T.text);
}
static void net_click(int cx, int cy, int b) {
    (void)b;
    if (cy >= 154 && cy < 176) { if (cx >= 12 && cx < 102) net_act(0); else if (cx >= 108 && cx < 198) net_act(1); else if (cx >= 204 && cx < 324) net_act(2); }
}
static void net_key(int k) {
    int n = strlen(host);
    if (k == '\b') { if (n) host[n - 1] = 0; }
    else if (k == '\n') net_act(0);
    else if (k > 32 && k < 127 && n < 36) { host[n] = k; host[n + 1] = 0; }
}
const App app_net = { "Network", "", 0x2563EB, 340, 316, 0, net_draw, net_key, net_click, 0, net_tick };

/* ---------- Wi-Fi ---------- */
static int wsel = -1, wtop;
static char wpass[64];
static void wifi_open(void) { wpass[0] = 0; wsel = -1; wtop = 0; }
static int wifi_tick(void) {
    static uint32_t last; static int state, count;
    if (state == wifi_state && count == wifi_count && ticks - last < 50) return 0;
    state = wifi_state; count = wifi_count; last = ticks;
    return 1;
}
static void wifi_draw(int x, int y, int w, int h) {
    (void)h;
    btn(x + 10, y + 8, 80, "Scan", T.accent);
    btn(x + 96, y + 8, 112, "Disconnect", wifi_state >= W_AUTH ? T.accent : 0x94A3B8);
    char s[64]; scopy(s, wifi_msg, (w - 20) / 8); fb_text(x + 10, y + 40, s, T.text);
    for (int i = wtop; i < wifi_count && i < wtop + 9; i++) {
        WifiNet *n = &wifi_nets[i];
        int ry = y + 58 + (i - wtop) * 20;
        if (i == wsel) fb_round(x + 6, ry, w - 12, 19, 6, T.accent, 256);
        uint32_t c = i == wsel ? 0xFFFFFF : T.text;
        fb_text(x + 12, ry + 6, n->ssid, c);
        s[0] = 0; saddn(s, n->chan, 64); fb_text(x + w - 120, ry + 6, s, c);
        fb_text(x + w - 92, ry + 6, n->sec == 0 ? "open" : n->sec == 1 ? "WPA2" : "n/a", c);
        for (int b = 0; b < 4; b++) fb_rect(x + w - 44 + b * 7, ry + 13 - b * 3, 5, 3 + b * 3, n->rssi > 8 + b * 10 ? (i == wsel ? 0xFFFFFF : T.accent) : 0x94A3B8);
    }
    if (wsel >= 0 && wsel < wifi_count && wifi_nets[wsel].sec == 1) {
        fb_text(x + 10, y + 250, "Password, then Enter:", T.dim);
        fb_round(x + 10, y + 262, w - 20, 22, 8, 0x94A3B8, 90);
        int i = 0; for (; wpass[i]; i++) s[i] = '*'; s[i] = 0;
        s[(w - 36) / 8] = 0; fb_text(x + 18, y + 269, s, T.text);
    } else fb_text(x + 10, y + 250, "Click a network twice to join", T.dim);
}
static void wifi_click(int cx, int cy, int b) {
    (void)b;
    if (cy >= 8 && cy < 30) {
        if (cx >= 10 && cx < 90) { wsel = -1; wtop = 0; wifi_scan(); }
        else if (cx >= 96 && cx < 208) wifi_disconnect();
        return;
    }
    if (cy < 58 || cy >= 58 + 9 * 20) return;
    int i = wtop + (cy - 58) / 20;
    if (i >= wifi_count || wifi_state == W_SCAN) return;
    if (i == wsel && wifi_nets[i].sec == 0) wifi_connect(i, "");
    if (i != wsel) wpass[0] = 0;
    wsel = i;
}
static void wifi_key(int k) {
    int n = strlen(wpass);
    if (k == K_UP && wtop) wtop--;
    else if (k == K_DOWN && wtop + 9 < wifi_count) wtop++;
    else if (k == '\b') { if (n) wpass[n - 1] = 0; }
    else if (k == '\n') { if (wsel >= 0) wifi_connect(wsel, wpass); }
    else if (k >= 32 && k < 127 && n < 63) { wpass[n] = k; wpass[n + 1] = 0; }
}
const App app_wifi = { "Wi-Fi", "", 0x0891B2, 344, 328, wifi_open, wifi_draw, wifi_key, wifi_click, 0, wifi_tick };

/* ---------- tasks, kept in /home/todo.txt ---------- */
#define TMAX 12
static struct { char text[36]; int done; } task[TMAX];
static int ntask;
static char entry[36];
static void todo_save(void) {
    int n = fs_lookup(0, "/home/todo.txt");
    if (n < 0) n = fs_make(0, "/home/todo.txt", 0);
    if (n <= 0) return;
    fs_write(n, "", 0);
    for (int i = 0; i < ntask; i++) {
        fs_append(n, task[i].done ? "x " : "- ", 2);
        fs_append(n, task[i].text, strlen(task[i].text)); fs_append(n, "\n", 1);
    }
}
static void todo_open(void) {
    int n = fs_lookup(0, "/home/todo.txt");
    ntask = 0; entry[0] = 0;
    if (n <= 0) return;
    for (const char *p = files[n].data; *p && ntask < TMAX; ) {
        int i = 0;
        task[ntask].done = *p == 'x';
        if ((*p == 'x' || *p == '-') && p[1] == ' ') p += 2;
        while (*p && *p != '\n') { if (i < 35) task[ntask].text[i++] = *p; p++; }
        if (*p) p++;
        task[ntask].text[i] = 0;
        if (i) ntask++;
    }
}
static void todo_draw(int x, int y, int w, int h) {
    (void)h;
    fb_round(x + 10, y + 8, w - 20, 26, 8, 0x94A3B8, 90);
    fb_text(x + 18, y + 17, entry[0] ? entry : "Type a task, press Enter", entry[0] ? T.text : T.dim);
    for (int i = 0; i < ntask; i++) {
        int ry = y + 44 + i * 22;
        fb_round(x + 12, ry, 14, 14, 4, task[i].done ? 0x22C55E : 0x94A3B8, 256);
        if (task[i].done) fb_char(x + 15, ry + 3, 'v', 0xFFFFFF, 1);
        fb_text(x + 36, ry + 3, task[i].text, task[i].done ? T.dim : T.text);
        if (task[i].done) fb_rect(x + 36, ry + 7, strlen(task[i].text) * 8, 1, T.dim);
        fb_text(x + w - 24, ry + 3, "x", T.dim);
    }
}
static void todo_click(int cx, int cy, int b) {
    (void)b;
    if (cy < 44) return;
    int i = (cy - 44) / 22;
    if (i >= ntask) return;
    if (cx > 316) { memmove(&task[i], &task[i + 1], (ntask - i - 1) * sizeof(task[0])); ntask--; }
    else task[i].done = !task[i].done;
    todo_save();
}
static void todo_key(int k) {
    int n = strlen(entry);
    if (k == '\b') { if (n) entry[n - 1] = 0; }
    else if (k == '\n' && n) {
        if (ntask == TMAX) { gui_toast("The list is full"); return; }
        scopy(task[ntask].text, entry, 36); task[ntask++].done = 0; entry[0] = 0; todo_save();
    } else if (k >= 32 && k < 127 && n < 33) { entry[n] = k; entry[n + 1] = 0; }
}
const App app_todo = { "Tasks", "", 0x16A34A, 344, 344, todo_open, todo_draw, todo_key, todo_click, 0, 0 };

/* ---------- piano ---------- */
static const char pkeys[] = "asdfghjk", skeys[] = "we tyu";
static const int white[8] = { 262, 294, 330, 349, 392, 440, 494, 523 }, black[6] = { 277, 311, 0, 370, 415, 466 };
static int lit;
static void play(int hz) { lit = hz; tone(hz); }
static void piano_draw(int x, int y, int w, int h) {
    (void)w; (void)h;
    fb_text(x + 12, y + 12, "Click, or play A S D F G H J K", T.dim);
    for (int i = 0; i < 8; i++) {
        fb_round(x + 12 + i * 40, y + 32, 37, 130, 6, lit == white[i] ? T.accent : 0xFFFFFF, 256);
        fb_char(x + 27 + i * 40, y + 144, pkeys[i] - 32, 0x475569, 1);
    }
    for (int i = 0; i < 6; i++) if (black[i]) fb_round(x + 38 + i * 40, y + 32, 26, 78, 5, lit == black[i] ? T.accent : 0x0F172A, 256);
}
static void piano_click(int cx, int cy, int b) {
    (void)b;
    if (cy < 32 || cy > 162) return;
    for (int i = 0; i < 6; i++) if (cy < 110 && black[i] && cx >= 38 + i * 40 && cx < 64 + i * 40) { play(black[i]); return; }
    if (cx >= 12 && cx < 332) play(white[(cx - 12) / 40]);
}
static void piano_key(int k) {
    for (int i = 0; i < 8; i++) if (k == pkeys[i]) play(white[i]);
    for (int i = 0; i < 6; i++) if (k == skeys[i] && black[i]) play(black[i]);
}
const App app_piano = { "Piano", "", 0x7C3AED, 348, 202, 0, piano_draw, piano_key, piano_click, 0, 0 };
