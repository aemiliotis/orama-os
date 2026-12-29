#include "os.h"
#include "net.h"
#include "tls.h"

NetInfo net;
int http_state, http_len, http_status;
char http_buf[HTTP_MAX + 1];
const char *http_error = "", *http_body = "";

static uint16_t get16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static uint32_t get32(const uint8_t *p) { return (uint32_t)get16(p) << 16 | get16(p + 2); }
static void put16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v >> 16); put16(p + 2, v); }
static uint32_t getip(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

static uint32_t sum16(const uint8_t *p, int n, uint32_t s) {
    for (; n > 1; n -= 2, p += 2) s += get16(p);
    if (n) s += p[0] << 8;
    return s;
}
static uint16_t fold(uint32_t s) { while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return ~s; }

void net_ip_str(uint32_t ip, char *o) {
    o[0] = 0;
    for (int i = 0; i < 4; i++) { saddn(o, (ip >> (8 * i)) & 255, 16); if (i < 3) sadd(o, ".", 16); }
}
int net_parse_ip(const char *s, uint32_t *ip) {
    uint32_t r = 0;
    for (int i = 0; i < 4; i++) {
        int v = 0, n = 0;
        while (*s >= '0' && *s <= '9' && n < 4) { v = v * 10 + *s++ - '0'; n++; }
        if (!n || v > 255 || *s != (i < 3 ? '.' : 0)) return 0;
        if (i < 3) s++;
        r |= (uint32_t)v << (8 * i);
    }
    *ip = r;
    return 1;
}

/* ---------- ethernet, ARP ---------- */
static uint8_t txf[1600];
static struct { uint32_t ip; uint8_t mac[6]; } arp[8];
static int arp_next;
static const uint8_t bcast[6] = { 255, 255, 255, 255, 255, 255 };

static void eth_send(const uint8_t *dst, int type, int len) {
    memcpy(txf, dst, 6); memcpy(txf + 6, net.mac, 6); put16(txf + 12, type);
    net.tx++;
    nic_send(txf, len + 14);
}
static const uint8_t *arp_find(uint32_t ip) {
    for (int i = 0; i < 8; i++) if (arp[i].ip == ip && ip) return arp[i].mac;
    return 0;
}
static void arp_learn(uint32_t ip, const uint8_t *mac) {
    int i = 0;
    while (i < 8 && arp[i].ip != ip) i++;
    if (i == 8) i = arp_next++ % 8;
    arp[i].ip = ip; memcpy(arp[i].mac, mac, 6);
}
static void arp_send(int op, uint32_t ip, const uint8_t *mac) {
    uint8_t *a = txf + 14;
    put16(a, 1); put16(a + 2, 0x0800); a[4] = 6; a[5] = 4; put16(a + 6, op);
    memcpy(a + 8, net.mac, 6); memcpy(a + 14, &net.ip, 4);
    if (op == 2) memcpy(a + 18, mac, 6); else memset(a + 18, 0, 6);
    memcpy(a + 24, &ip, 4);
    eth_send(op == 2 ? mac : bcast, 0x0806, 28);
}

/* ---------- IPv4 ---------- */
/* Payload must already be at txf+34. Returns 0 if ARP is still pending (caller retries). */
static int ip_send(uint32_t dst, int proto, int len) {
    const uint8_t *mac = bcast;
    if (dst != 0xFFFFFFFFu) {
        uint32_t hop = ((dst ^ net.ip) & net.mask) ? net.gateway : dst;
        mac = arp_find(hop);
        if (!mac) { arp_send(1, hop, 0); return 0; }
    }
    uint8_t *h = txf + 14;
    static uint16_t id;
    h[0] = 0x45; h[1] = 0; put16(h + 2, 20 + len); put16(h + 4, id++); put16(h + 6, 0x4000);
    h[8] = 64; h[9] = proto; put16(h + 10, 0);
    memcpy(h + 12, &net.ip, 4); memcpy(h + 16, &dst, 4);
    put16(h + 10, fold(sum16(h, 20, 0)));
    eth_send(mac, 0x0800, 20 + len);
    return 1;
}
static uint16_t pseudo(uint32_t a, uint32_t b, int proto, const uint8_t *p, int len) {
    uint32_t s = sum16((uint8_t *)&a, 4, 0);
    s = sum16((uint8_t *)&b, 4, s);
    return fold(sum16(p, len, s + proto + len));
}
static int udp_send(uint32_t dst, int sport, int dport, const void *data, int len) {
    uint8_t *u = txf + 34;
    memcpy(u + 8, data, len);
    put16(u, sport); put16(u + 2, dport); put16(u + 4, len + 8); put16(u + 6, 0);
    uint16_t c = pseudo(net.ip, dst, 17, u, len + 8);
    put16(u + 6, c ? c : 0xFFFF);
    return ip_send(dst, 17, len + 8);
}

/* ---------- DHCP ---------- */
static int dhcp_state;                          /* 0 idle, 1 discovering, 2 requesting */
static uint32_t dhcp_at, dhcp_tries, offer, server;
#define XID 0x4D696E69

static void dhcp_send(void) {
    uint8_t m[300];
    memset(m, 0, sizeof(m));
    m[0] = 1; m[1] = 1; m[2] = 6; put32(m + 4, XID); put16(m + 10, 0x8000);
    memcpy(m + 28, net.mac, 6); put32(m + 236, 0x63825363);
    int n = 240;
    m[n++] = 53; m[n++] = 1; m[n++] = dhcp_state == 1 ? 1 : 3;
    if (dhcp_state == 2) {
        m[n++] = 50; m[n++] = 4; memcpy(m + n, &offer, 4); n += 4;
        m[n++] = 54; m[n++] = 4; memcpy(m + n, &server, 4); n += 4;
    }
    m[n++] = 55; m[n++] = 3; m[n++] = 1; m[n++] = 3; m[n++] = 6;
    m[n++] = 255;
    udp_send(0xFFFFFFFFu, 68, 67, m, sizeof(m));
    dhcp_at = ticks;
}
void net_dhcp(void) {
    if (!net.present) return;
    net.configured = 0; net.ip = net.mask = net.gateway = net.dns = 0;
    dhcp_state = 1; dhcp_tries = 0;
    dhcp_send();
}
static int memcmp6(const uint8_t *a, const uint8_t *b) { for (int i = 0; i < 6; i++) if (a[i] != b[i]) return 1; return 0; }
static void dhcp_recv(const uint8_t *m, int len) {
    if (!dhcp_state || len < 244 || m[0] != 2 || get32(m + 4) != XID || memcmp6(m + 28, net.mac)) return;
    int type = 0; uint32_t mask = 0, gw = 0, dns = 0, sid = 0;
    for (int i = 240; i < len && m[i] != 255; ) {
        int o = m[i++];
        if (!o) continue;
        if (i >= len) break;
        int l = m[i++];
        if (i + l > len) break;
        if (o == 53 && l) type = m[i];
        if (l >= 4) {
            if (o == 1) mask = getip(m + i);
            if (o == 3) gw = getip(m + i);
            if (o == 6) dns = getip(m + i);
            if (o == 54) sid = getip(m + i);
        }
        i += l;
    }
    if (type == 2 && dhcp_state == 1) {
        offer = getip(m + 16); server = sid; dhcp_state = 2; dhcp_send();
    } else if (type == 5 && dhcp_state == 2) {
        net.ip = getip(m + 16); net.mask = mask; net.gateway = gw; net.dns = dns;
        net.configured = 1; dhcp_state = 0;
    }
}

/* ---------- ping ---------- */
static uint32_t ping_ip, ping_at, ping_sent_at;
static int ping_res = -2, ping_sent;
static uint16_t ping_seq;
static void ping_try(void) {
    uint8_t *i = txf + 34;
    i[0] = 8; i[1] = 0; put16(i + 2, 0); put16(i + 4, 0x4D4F); put16(i + 6, ping_seq);
    memset(i + 8, 'm', 32);
    put16(i + 2, fold(sum16(i, 40, 0)));
    if (ip_send(ping_ip, 1, 40)) { ping_sent = 1; ping_sent_at = ticks; }
}
void net_ping(uint32_t ip) {
    if (!net.configured) { ping_res = -2; return; }
    ping_ip = ip; ping_res = -1; ping_sent = 0; ping_seq++; ping_at = ticks;
    ping_try();
}
int net_ping_result(void) { return ping_res; }

/* ---------- DNS ---------- */
static char dns_name[96];
static uint32_t dns_ip, dns_at, dns_last;
static int dns_res = -1;
static uint16_t dns_id = 100;
static void dns_send(void) {
    uint8_t q[160];
    memset(q, 0, 12);
    put16(q, dns_id); q[2] = 1; q[5] = 1;
    int n = 12;
    for (const char *p = dns_name; *p; ) {
        int l = 0;
        while (p[l] && p[l] != '.') l++;
        if (l > 63) l = 63;
        q[n++] = l; memcpy(q + n, p, l); n += l; p += l;
        if (*p == '.') p++;
    }
    q[n++] = 0; put16(q + n, 1); put16(q + n + 2, 1);
    int sent = udp_send(net.dns, 5353, 53, q, n + 4);
    dns_last = sent ? ticks : ticks - 80;         /* ARP pending: retry soon */
}
void net_resolve(const char *name) {
    if (net_parse_ip(name, &dns_ip)) { dns_res = 1; return; }
    if (!net.configured || !net.dns || strlen(name) >= sizeof(dns_name)) { dns_res = -1; return; }
    scopy(dns_name, name, sizeof(dns_name));
    dns_res = 0; dns_id++; dns_at = ticks;
    dns_send();
}
int net_resolve_result(uint32_t *ip) { if (dns_res == 1) *ip = dns_ip; return dns_res; }
static int skip_name(const uint8_t *m, int len, int p) {
    while (p < len) {
        if (!m[p]) return p + 1;
        if ((m[p] & 0xC0) == 0xC0) return p + 2;
        p += m[p] + 1;
    }
    return len;
}
static void dns_recv(const uint8_t *m, int len) {
    if (dns_res || len < 12 || get16(m) != dns_id || !(m[2] & 0x80)) return;
    int p = 12;
    for (int i = get16(m + 4); i > 0 && p < len; i--) p = skip_name(m, len, p) + 4;
    for (int i = get16(m + 6); i > 0; i--) {
        p = skip_name(m, len, p);
        if (p + 10 > len) break;
        int type = get16(m + p), l = get16(m + p + 8);
        p += 10;
        if (type == 1 && l == 4 && p + 4 <= len) { dns_ip = getip(m + p); dns_res = 1; return; }
        p += l;
    }
    dns_res = -1;
}

/* ---------- TCP client ---------- */
#define OUTMAX 6144
static struct { uint32_t ip, seq, ack, last; int rport, lport, open, tries, up; } tc;   /* seq = first unacked byte */
static uint8_t outq[OUTMAX];
static int outlen;
static char host[96], req[420];
static int port, req_sent;
static uint32_t started;
int http_secure;
static const uint8_t *up;
static int up_len, up_sent;
static uint32_t limit;

enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };
static void tcp_out(int flags, uint32_t seq, const void *data, int len) {
    uint8_t *t = txf + 34;
    int hl = (flags & SYN) ? 24 : 20;
    if (len) memcpy(t + hl, data, len);
    put16(t, tc.lport); put16(t + 2, tc.rport); put32(t + 4, seq); put32(t + 8, tc.ack);
    t[12] = hl << 2; t[13] = flags; put16(t + 14, 5840); put16(t + 16, 0); put16(t + 18, 0);
    if (flags & SYN) { t[20] = 2; t[21] = 4; put16(t + 22, 1460); }
    put16(t + 16, pseudo(net.ip, tc.ip, 6, t, hl + len));
    ip_send(tc.ip, 6, hl + len);
}
static void tcp_flush(int from) {
    for (int off = from; off < outlen; off += 1400)
        tcp_out(PSH | ACK, tc.seq + off, outq + off, outlen - off > 1400 ? 1400 : outlen - off);
    tc.last = ticks;
}
static void tcp_write(const void *d, int n) {
    if (!tc.open || n > OUTMAX - outlen) return;
    int old = outlen;
    memcpy(outq + outlen, d, n); outlen += n;
    tcp_flush(old);
}
static void tcp_shut(int flags) { if (tc.open) { tcp_out(flags, tc.seq + outlen, 0, 0); tc.open = 0; } }

/* feed the request body into the send queue as room appears */
static void upload(void) {
    while (up_sent < up_len && outlen + 1400 <= OUTMAX) {
        int n = up_len - up_sent > 1400 ? 1400 : up_len - up_sent;
        tcp_write(up + up_sent, n); up_sent += n;
    }
}

/* ---------- HTTP ---------- */
static void http_fail(const char *why) { http_error = why; http_state = H_ERROR; tcp_shut(RST | ACK); }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
const char *http_header(const char *name) {
    int n = strlen(name);
    for (const char *p = http_buf; p < http_body && *p; p++) {
        if (p != http_buf && p[-1] != '\n') continue;
        int i = 0;
        while (i < n && lower(p[i]) == lower(name[i])) i++;
        if (i == n && p[n] == ':') { p += n + 1; while (*p == ' ') p++; return p; }
    }
    return 0;
}
static int number(const char *p) { int v = 0; while (*p >= '0' && *p <= '9' && v < 100000000) v = v * 10 + *p++ - '0'; return v; }
static void dechunk(void) {
    char *r = (char *)http_body, *w = r, *end = http_buf + http_len;
    while (r < end) {
        int n = 0, d = 0;
        for (; r < end; r++, d++) {
            int c = lower(*r), v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (v < 0 || n > 0xFFFFFF) break;
            n = n * 16 + v;
        }
        while (r < end && *r != '\n') r++;
        if (r < end) r++;
        if (!d || !n) break;
        if (n > end - r) n = end - r;
        memmove(w, r, n); w += n; r += n + 2;
    }
    *w = 0; http_len = w - http_buf;
}
static void http_finish(void) {
    tcp_shut(FIN | ACK);
    http_buf[http_len] = 0;
    char *b = contains(http_buf, "\r\n\r\n");
    if (!b || strncmp(http_buf, "HTTP/", 5) || http_len < 12) { http_fail("The server sent an invalid reply"); return; }
    http_body = b + 4;
    http_status = (http_buf[9] - '0') * 100 + (http_buf[10] - '0') * 10 + (http_buf[11] - '0');
    const char *cl = http_header("content-length"), *te = http_header("transfer-encoding");
    if (cl && http_len < HTTP_MAX && number(cl) > http_len - (int)(http_body - http_buf)) { http_fail("The connection closed before the page was complete"); return; }
    if (te && !strncmp(te, "chunked", 7)) dechunk();
    http_state = H_DONE;
}
static void body_data(const uint8_t *d, int n) {
    int room = HTTP_MAX - http_len, take = n < room ? n : room;
    memcpy(http_buf + http_len, d, take);
    http_len += take; http_buf[http_len] = 0;
}
static int complete(void) {                      /* enough bytes to stop early? */
    char *b = contains(http_buf, "\r\n\r\n");
    if (http_len >= HTTP_MAX) return 1;
    if (!b) return 0;
    http_body = b + 4;
    const char *cl = http_header("content-length");
    return cl && http_len - (int)(http_body - http_buf) >= number(cl);
}
void tls_tx(const u8 *d, int n) { tcp_write(d, n); }
void tls_data(const u8 *d, int n) { body_data(d, n); }

static void stream_in(const uint8_t *d, int n) {
    if (!http_secure) body_data(d, n);
    else if (tls_feed(d, n)) { http_fail(tls_error); return; }
    else if (tls_ready && !req_sent) { req_sent = 1; http_state = H_RECV; tls_write((const u8 *)req, strlen(req)); }
    if (http_state == H_RECV && (complete() || (http_secure && tls_closed))) http_finish();
}
static void stream_end(void) {
    if (http_state == H_TLS) http_fail("The server closed the secure connection");
    else if (http_state == H_RECV) http_finish();
}

static void request(const char *url, const char *headers) {
    tcp_shut(RST | ACK);
    http_len = 0; http_status = 0; http_buf[0] = 0; http_body = http_buf; outlen = 0; req_sent = 0;
    if (!net.present) { http_fail("No network card found"); return; }
    if (!net.configured) { http_fail("Network is not configured yet. Try again, or renew DHCP."); return; }
    if (!strncmp(url, "https://", 8)) { http_secure = 1; url += 8; port = 443; }
    else if (!strncmp(url, "http://", 7)) { http_secure = 0; url += 7; port = 80; }
    else { http_fail("Only http:// and https:// addresses are supported"); return; }
    int dflt = port;
    int n = 0;
    while (*url && *url != '/' && *url != ':' && *url != '?' && n < 95) host[n++] = *url++;
    host[n] = 0;
    if (*url == ':') { port = 0; for (url++; *url >= '0' && *url <= '9' && port < 65536; url++) port = port * 10 + *url - '0'; }
    if (!n || (*url && *url != '/' && *url != '?') || strlen(url) > 250) { http_fail("That address is not valid"); return; }
    for (const char *p = url; *p; p++) if ((unsigned char)*p <= ' ') { http_fail("That address is not valid"); return; }
    scopy(req, up ? "POST " : "GET ", sizeof(req)); if (*url != '/') sadd(req, "/", sizeof(req)); sadd(req, url, sizeof(req));
    sadd(req, " HTTP/1.0\r\nHost: ", sizeof(req)); sadd(req, host, sizeof(req));
    if (port != dflt) { sadd(req, ":", sizeof(req)); saddn(req, port, sizeof(req)); }
    sadd(req, "\r\nUser-Agent: OramaOS/4\r\nAccept: text/html,text/plain\r\nAccept-Encoding: identity\r\nConnection: close\r\n", sizeof(req));
    if (headers) sadd(req, headers, sizeof(req));
    if (up) { sadd(req, "Content-Type: application/octet-stream\r\nContent-Length: ", sizeof(req)); saddn(req, up_len, sizeof(req)); sadd(req, "\r\n", sizeof(req)); }
    sadd(req, "\r\n", sizeof(req));
    http_state = H_DNS; started = ticks;
    net_resolve(host);
}
void http_get(const char *url) { up = 0; up_len = 0; limit = 3000; request(url, 0); }
void http_post(const char *url, const char *headers, const uint8_t *body, int len) {
    up = body; up_len = len; up_sent = 0; limit = 30000;                    /* a model may take minutes */
    if (strncmp(url, "http://", 7)) { http_fail("Uploads use plain http only"); return; }
    request(url, headers);
}
void http_cancel(void) { tcp_shut(RST | ACK); http_state = H_IDLE; }
static void tcp_recv_seg(uint32_t src, const uint8_t *t, int len) {
    if (!tc.open || src != tc.ip || len < 20 || get16(t) != tc.rport || get16(t + 2) != tc.lport) return;
    if (pseudo(src, net.ip, 6, t, len)) return;          /* bad checksum */
    uint32_t seq = get32(t + 4), ack = get32(t + 8);
    int flags = t[13], hl = (t[12] >> 4) * 4, n = len - hl;
    if (hl < 20 || n < 0) return;
    if (flags & RST) { tc.open = 0; http_fail("Connection refused or reset"); return; }
    if (!tc.up) {
        if ((flags & (SYN | ACK)) != (SYN | ACK) || ack != tc.seq) return;
        tc.ack = seq + 1; tc.up = 1; tc.last = ticks;
        tcp_out(ACK, tc.seq, 0, 0);
        if (http_secure) { http_state = H_TLS; tls_start(host); }
        else { http_state = H_RECV; req_sent = 1; tcp_write(req, strlen(req)); upload(); }
        return;
    }
    if (flags & ACK) {
        uint32_t done = ack - tc.seq;
        if (done && done <= (uint32_t)outlen) { memmove(outq, outq + done, outlen - done); outlen -= done; tc.seq += done; tc.last = ticks; if (req_sent && up) upload(); }
    }
    if (flags & SYN) { tcp_out(ACK, tc.seq + outlen, 0, 0); return; }
    if (seq == tc.ack) {
        tc.ack += n + ((flags & FIN) != 0);
        if (n || (flags & FIN)) tcp_out(ACK, tc.seq + outlen, 0, 0);
        if (n) stream_in(t + hl, n);
        if ((flags & FIN) && tc.open) stream_end();
    } else if (n || (flags & FIN)) tcp_out(ACK, tc.seq + outlen, 0, 0);   /* ask for the missing data */
}
static void http_poll(void) {
    if (http_state < H_DNS || http_state > H_RECV) return;
    if (ticks - started > limit) { http_fail("The request timed out"); return; }
    if (http_state == H_DNS) {
        if (dns_res < 0) http_fail("Could not find that host name");
        else if (dns_res == 1) {
            static int lp;
            tc.ip = dns_ip; tc.rport = port; tc.lport = 49152 + (ticks + 7 * lp++) % 16000;
            u32 isn; rng_bytes((u8 *)&isn, 4);
            tc.seq = isn + 1; tc.ack = 0; tc.open = 1; tc.up = 0; tc.tries = 0; tc.last = ticks - 100;
            http_state = H_CONNECT;
        }
    } else if (http_state == H_CONNECT && !tc.up) {
        uint32_t hop = ((tc.ip ^ net.ip) & net.mask) ? net.gateway : tc.ip;
        if (!arp_find(hop)) {
            if (ticks - tc.last >= 20) { tc.last = ticks; arp_send(1, hop, 0); }
        } else if (!tc.tries || ticks - tc.last >= 100) {
            tc.tries++; tc.last = ticks; tcp_out(SYN, tc.seq - 1, 0, 0);
        }
    } else if (outlen && ticks - tc.last >= 100) tcp_flush(0);
}

/* ---------- receive ---------- */
static void handle(const uint8_t *f, int len) {
    if (len < 42) return;
    int type = get16(f + 12);
    const uint8_t *p = f + 14;
    if (type == 0x0806) {
        uint32_t sip = getip(p + 14);
        if (getip(p + 24) == net.ip && net.ip) {
            arp_learn(sip, p + 8);
            if (get16(p + 6) == 1) arp_send(2, sip, p + 8);
        }
        return;
    }
    if (type != 0x0800 || (p[0] >> 4) != 4) return;
    int ihl = (p[0] & 15) * 4, total = get16(p + 2);
    if (ihl < 20 || total > len - 14 || total < ihl + 8 || (get16(p + 6) & 0x3FFF)) return;
    uint32_t src = getip(p + 12), dst = getip(p + 16);
    if (net.configured && dst != net.ip && dst != 0xFFFFFFFFu) return;
    const uint8_t *d = p + ihl;
    int n = total - ihl;
    if (p[9] == 17) {
        int ul = get16(d + 4), sport = get16(d), dport = get16(d + 2);
        if (ul < 8 || ul > n) return;
        if (dport == 68 && sport == 67) dhcp_recv(d + 8, ul - 8);
        else if (dport == 5353 && sport == 53 && src == net.dns) dns_recv(d + 8, ul - 8);
    } else if (p[9] == 6) tcp_recv_seg(src, d, n);
    else if (p[9] == 1) {
        if (d[0] == 0 && src == ping_ip && get16(d + 6) == ping_seq && ping_res == -1) ping_res = (ticks - ping_sent_at) * 10;
        else if (d[0] == 8 && n <= 1400) {
            uint8_t *o = txf + 34;
            memcpy(o, d, n); o[0] = 0; put16(o + 2, 0); put16(o + 2, fold(sum16(o, n, 0)));
            ip_send(src, 1, n);
        }
    }
}
void net_start(void) {
    net.present = nic_init(net.mac);
    net_dhcp();
}
void net_poll(void) {
    static uint8_t rx[1600];
    if (!net.present) { http_poll(); return; }
    static int was_up = 1;
    int up = nic_link();
    if (up && !was_up && !net.configured) net_dhcp();       /* cable plugged in */
    was_up = up;
    for (int i = 0, n; i < 32 && (n = nic_recv(rx, sizeof(rx))) > 0; i++) { net.rx++; handle(rx, n); }
    if (dhcp_state && ticks - dhcp_at > 200) {
        if (++dhcp_tries > 5) dhcp_state = 0;
        else { dhcp_state = 1; dhcp_send(); }
    }
    if (ping_res == -1) {
        if (ticks - ping_at > 300) ping_res = -2;
        else if (!ping_sent && (ticks - ping_at) % 20 == 0) ping_try();
    }
    if (dns_res == 0) {
        if (ticks - dns_at > 500) dns_res = -1;
        else if (ticks - dns_last >= 100) dns_send();
    }
    http_poll();
}
