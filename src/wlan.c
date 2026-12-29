/* 802.11 station: scanning, open and WPA2-PSK (CCMP) association, software encryption */
#include "os.h"
#include "tls.h"
#include "wlan.h"

WifiNet wifi_nets[24];
int wifi_count, wifi_state = W_OFF;
uint8_t wifi_mac[6];
const char *wifi_msg = "Press Scan to start";

/* ---------- SHA-1 / HMAC / PBKDF2 (only WPA2 needs them) ---------- */
typedef struct { u32 h[5]; u8 b[64]; u32 n; } Sha1;
#define ROL(x, n) ((x) << (n) | (x) >> (32 - (n)))
static void sha1_block(Sha1 *s) {
    u32 w[80], a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (int i = 0; i < 16; i++) w[i] = (u32)s->b[4*i] << 24 | s->b[4*i+1] << 16 | s->b[4*i+2] << 8 | s->b[4*i+3];
    for (int i = 16; i < 80; i++) { u32 x = w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16]; w[i] = ROL(x, 1); }
    for (int i = 0; i < 80; i++) {
        u32 f = i < 20 ? ((b & c) | (~b & d)) + 0x5A827999 : i < 40 ? (b ^ c ^ d) + 0x6ED9EBA1 :
                i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8F1BBCDC : (b ^ c ^ d) + 0xCA62C1D6;
        u32 t = ROL(a, 5) + f + e + w[i];
        e = d; d = c; c = ROL(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}
static void sha1_add(Sha1 *s, const u8 *p, int n) { while (n--) { s->b[s->n++ & 63] = *p++; if (!(s->n & 63)) sha1_block(s); } }
static void hmac_sha1(const u8 *key, int kl, const u8 *a, int al, const u8 *b, int bl, u8 *out) {
    u8 pad[64], inner[20];
    for (int pass = 0; pass < 2; pass++) {
        Sha1 s = { { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 }, { 0 }, 0 };
        for (int i = 0; i < 64; i++) pad[i] = (i < kl ? key[i] : 0) ^ (pass ? 0x5c : 0x36);
        sha1_add(&s, pad, 64);
        if (pass) sha1_add(&s, inner, 20); else { sha1_add(&s, a, al); sha1_add(&s, b, bl); }
        u32 bits = s.n * 8; u8 one = 0x80, zero = 0, len[8] = { 0, 0, 0, 0, bits >> 24, bits >> 16, bits >> 8, bits };
        sha1_add(&s, &one, 1);
        while ((s.n & 63) != 56) sha1_add(&s, &zero, 1);
        sha1_add(&s, len, 8);
        u8 *dst = pass ? out : inner;
        for (int i = 0; i < 20; i++) dst[i] = s.h[i / 4] >> (24 - 8 * (i % 4));
    }
}
static void pbkdf2(const char *pass, const char *ssid, u8 *pmk) {
    int pl = strlen(pass), sl = strlen(ssid);
    for (int block = 1; block <= 2; block++) {
        u8 ctr[4] = { 0, 0, 0, block }, u[20], t[20];
        hmac_sha1((const u8 *)pass, pl, (const u8 *)ssid, sl, ctr, 4, u);
        memcpy(t, u, 20);
        for (int i = 1; i < 4096; i++) { hmac_sha1((const u8 *)pass, pl, u, 20, 0, 0, u); for (int k = 0; k < 20; k++) t[k] ^= u[k]; }
        memcpy(pmk + (block - 1) * 20, t, block == 1 ? 20 : 12);
    }
}
static int differs(const u8 *a, const u8 *b, int n) { int d = 0; while (n--) d |= *a++ ^ *b++; return d; }

/* RFC 3394 key unwrap */
static int unwrap(const u8 *kek, const u8 *in, int len, u8 *out) {
    int n = len / 8 - 1;
    if (len % 8 || n < 2 || n > 32) return 0;
    u8 a[8], b[16];
    memcpy(a, in, 8); memcpy(out, in + 8, n * 8);
    aes_set_key(kek, 16);
    for (int j = 5; j >= 0; j--)
        for (int i = n; i >= 1; i--) {
            memcpy(b, a, 8); b[7] ^= n * j + i;
            memcpy(b + 8, out + (i - 1) * 8, 8);
            aes_decrypt(b, b);
            memcpy(a, b, 8); memcpy(out + (i - 1) * 8, b + 8, 8);
        }
    for (int i = 0; i < 8; i++) if (a[i] != 0xA6) return 0;
    return n * 8;
}

/* AES-CCM with 8 byte tag, as used by CCMP */
static void ccm(const u8 *key, const u8 *nonce, const u8 *aad, int al, u8 *d, int n, u8 *tag, int enc) {
    u8 x[16] = { 0x59 }, a[16] = { 0x01 }, s[16], block[32] = { 0 };
    aes_set_key(key, 16);
    memcpy(x + 1, nonce, 13); x[14] = n >> 8; x[15] = n;
    aes_encrypt(x, x);
    block[1] = al; memcpy(block + 2, aad, al);
    for (int off = 0; off < al + 2; off += 16) { for (int i = 0; i < 16; i++) x[i] ^= block[off + i]; aes_encrypt(x, x); }
    memcpy(a + 1, nonce, 13);
    for (int off = 0, c = 1; off < n; off += 16, c++) {
        int k = n - off > 16 ? 16 : n - off;
        a[14] = c >> 8; a[15] = c; aes_encrypt(a, s);
        if (!enc) for (int i = 0; i < k; i++) d[off + i] ^= s[i];
        for (int i = 0; i < k; i++) x[i] ^= d[off + i];
        aes_encrypt(x, x);
        if (enc) for (int i = 0; i < k; i++) d[off + i] ^= s[i];
    }
    a[14] = a[15] = 0; aes_encrypt(a, s);
    for (int i = 0; i < 8; i++) tag[i] = x[i] ^ s[i];
}

/* ---------- state ---------- */
static WifiNet cur;
static u8 pmk[32], ptk[48], gtk[4][16], anonce_ptk[32], snonce[32];
static int have_ptk, have_gtk[4], scan_chan, tries, seq, have_replay;
static uint32_t at, deadline;
static u64 tx_pn, rx_pn[17], grp_pn[4];
static u8 replay[8];
static u8 rxq[8][1600];
static int rxq_len[8], rq_head, rq_tail;
static const u8 rsn_ie[] = { 48, 20, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 2, 0, 0 };
static const u8 broadcast[6] = { 255, 255, 255, 255, 255, 255 };

int wifi_start(void) {
    if (wifi_state != W_OFF) return 1;
    if (!ath_attach(wifi_mac)) { wifi_msg = "The radio could not be started (see Devices)"; return 0; }
    wifi_state = W_IDLE;
    return 1;
}
static int header(u8 *f, int fc0, int fc1, const u8 *a1, const u8 *a3) {
    f[0] = fc0; f[1] = fc1; f[2] = f[3] = 0;
    memcpy(f + 4, a1, 6); memcpy(f + 10, wifi_mac, 6); memcpy(f + 16, a3, 6);
    seq = (seq + 1) & 0xFFF; f[22] = seq << 4; f[23] = seq >> 4;
    return 24;
}
static int ie(u8 *f, int n, int id, const void *d, int len) { f[n] = id; f[n + 1] = len; memcpy(f + n + 2, d, len); return n + 2 + len; }
static int rates(u8 *f, int n) {
    static const u8 r1[] = { 0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24 }, r2[] = { 0x30, 0x48, 0x60, 0x6C };
    n = ie(f, n, 1, r1, 8);
    return ie(f, n, 50, r2, 4);
}
static void send_probe(void) {
    u8 f[96];
    int n = header(f, 0x40, 0, broadcast, broadcast);
    n = ie(f, n, 0, "", 0);
    n = rates(f, n);
    ath_tx(f, n, 1);
}
static void send_auth(void) {
    u8 f[64];
    int n = header(f, 0xB0, 0, cur.bssid, cur.bssid);
    static const u8 body[6] = { 0, 0, 1, 0, 0, 0 };
    memcpy(f + n, body, 6);
    ath_tx(f, n + 6, 1);
}
static void send_assoc(void) {
    u8 f[160];
    int n = header(f, 0x00, 0, cur.bssid, cur.bssid);
    f[n++] = cur.sec ? 0x31 : 0x21; f[n++] = 0x04; f[n++] = 10; f[n++] = 0;
    n = ie(f, n, 0, cur.ssid, strlen(cur.ssid));
    n = rates(f, n);
    if (cur.sec) { memcpy(f + n, rsn_ie, sizeof(rsn_ie)); n += sizeof(rsn_ie); }
    ath_tx(f, n, 1);
}
static void fail(const char *why) {
    wifi_msg = why; wifi_state = W_IDLE;
    have_ptk = 0; memset(have_gtk, 0, sizeof(have_gtk));
}

static char want_ssid[33], want_pass[64];
void wifi_scan(void) {
    want_ssid[0] = 0; memset(want_pass, 0, sizeof(want_pass));
    if (!wifi_start()) return;
    have_ptk = 0; wifi_count = 0; wifi_state = W_SCAN; scan_chan = 1; wifi_msg = "Scanning...";
    ath_set_channel(1); at = ticks; send_probe();
}
void wifi_connect(int i, const char *pass) {
    if (i < 0 || i >= wifi_count || !wifi_start()) return;
    cur = wifi_nets[i];
    if (cur.sec == 2) { fail("Only open and WPA2 (AES) networks are supported"); return; }
    if (cur.sec == 1) {
        int l = strlen(pass);
        if (l < 8 || l > 63) { fail("A WPA2 password has 8 to 63 characters"); return; }
        wifi_msg = "Preparing the key..."; pbkdf2(pass, cur.ssid, pmk);
    }
    fail("Authenticating...");
    have_replay = 0; tx_pn = 0; rq_head = rq_tail = 0;
    ath_set_channel(cur.chan);
    wifi_state = W_AUTH; tries = 0; at = ticks; deadline = ticks + 1500;
    send_auth();
}
void wifi_join(const char *ssid, const char *pass) {
    wifi_scan();
    if (wifi_state != W_SCAN) return;
    scopy(want_ssid, ssid, sizeof(want_ssid)); scopy(want_pass, pass, sizeof(want_pass));
}
static void join_wanted(void) {
    for (int i = 0; i < wifi_count; i++)
        if (!strcmp(wifi_nets[i].ssid, want_ssid)) { want_ssid[0] = 0; wifi_connect(i, want_pass); memset(want_pass, 0, sizeof(want_pass)); return; }
    want_ssid[0] = 0; memset(want_pass, 0, sizeof(want_pass));
    wifi_msg = "That network was not found";
}
void wifi_disconnect(void) {
    want_ssid[0] = 0; memset(want_pass, 0, sizeof(want_pass));
    if (wifi_state < W_AUTH) return;
    u8 f[32];
    int n = header(f, 0xC0, 0, cur.bssid, cur.bssid);
    f[n++] = 3; f[n++] = 0;
    ath_tx(f, n, 1);
    fail("Disconnected");
}

/* ---------- encrypted data ---------- */
static int ccmp_aad(const u8 *f, int qos, u8 *aad, u8 *nonce, const u8 *iv) {
    int n = 22, tid = qos ? f[24] & 15 : 0;
    aad[0] = f[0] & 0x8F; aad[1] = (f[1] & 0xC7) | 0x40;
    memcpy(aad + 2, f + 4, 18); aad[20] = f[22] & 15; aad[21] = 0;
    if (qos) { aad[22] = tid; aad[23] = 0; n = 24; }
    nonce[0] = tid; memcpy(nonce + 1, f + 10, 6);
    nonce[7] = iv[7]; nonce[8] = iv[6]; nonce[9] = iv[5]; nonce[10] = iv[4]; nonce[11] = iv[1]; nonce[12] = iv[0];
    return n;
}
static void send_data(const u8 *dst, int type, const u8 *d, int len) {
    static u8 f[1600];
    if (len > 1500) return;
    int enc = have_ptk;
    int n = header(f, 0x08, enc ? 0x41 : 0x01, cur.bssid, dst);
    int iv = n;
    if (enc) {
        tx_pn++;
        u8 h[8] = { tx_pn, tx_pn >> 8, 0, 0x20, tx_pn >> 16, tx_pn >> 24, tx_pn >> 32, tx_pn >> 40 };
        memcpy(f + n, h, 8); n += 8;
    }
    int body = n;
    static const u8 snap[6] = { 0xAA, 0xAA, 3, 0, 0, 0 };
    memcpy(f + n, snap, 6); f[n + 6] = type >> 8; f[n + 7] = type; memcpy(f + n + 8, d, len); n += 8 + len;
    if (enc) {
        u8 aad[32], nonce[13];
        int al = ccmp_aad(f, 0, aad, nonce, f + iv);
        ccm(ptk + 32, nonce, aad, al, f + body, n - body, f + n, 1);
        n += 8;
    }
    ath_tx(f, n, 0);
}
void wifi_send(const u8 *e, int len) {
    if (wifi_state == W_UP && len >= 14) send_data(e, e[12] << 8 | e[13], e + 14, len - 14);
}

/* ---------- WPA2 4-way and group key handshakes ---------- */
static void eapol_send(int info, const u8 *nonce, const u8 *data, int dlen) {
    u8 p[160];
    memset(p, 0, sizeof(p));
    int body = 95 + dlen;
    p[0] = 2; p[1] = 3; p[2] = body >> 8; p[3] = body; p[4] = 2; p[5] = info >> 8; p[6] = info;
    memcpy(p + 9, replay, 8);
    if (nonce) memcpy(p + 17, nonce, 32);
    p[97] = dlen >> 8; p[98] = dlen;
    if (dlen) memcpy(p + 99, data, dlen);
    u8 mic[20];
    hmac_sha1(ptk, 16, p, 4 + body, 0, 0, mic);
    memcpy(p + 81, mic, 16);
    send_data(cur.bssid, 0x888E, p, 4 + body);
}
static void derive_ptk(const u8 *anonce) {
    u8 in[100] = "Pairwise key expansion", out[60];
    int ap_first = differs(cur.bssid, wifi_mac, 6) && ({ int i = 0; while (cur.bssid[i] == wifi_mac[i]) i++; cur.bssid[i] < wifi_mac[i]; });
    memcpy(in + 23, ap_first ? cur.bssid : wifi_mac, 6);
    memcpy(in + 29, ap_first ? wifi_mac : cur.bssid, 6);
    int i = 0; while (i < 31 && anonce[i] == snonce[i]) i++;
    memcpy(in + 35, anonce[i] < snonce[i] ? anonce : snonce, 32);
    memcpy(in + 67, anonce[i] < snonce[i] ? snonce : anonce, 32);
    for (int k = 0; k < 3; k++) { in[99] = k; hmac_sha1(pmk, 32, in, 100, 0, 0, out + 20 * k); }
    memcpy(ptk, out, 48);
}
static int take_gtk(const u8 *d, int n) {
    for (int i = 0; i + 2 <= n && i + 2 + d[i + 1] <= n; i += 2 + d[i + 1]) {
        if (d[i] != 0xDD || d[i + 1] < 22 || d[i + 2] || d[i + 3] != 0x0F || d[i + 4] != 0xAC || d[i + 5] != 1) continue;
        int id = d[i + 6] & 3;
        if (!have_gtk[id] || differs(gtk[id], d + i + 8, 16)) { memcpy(gtk[id], d + i + 8, 16); grp_pn[id] = 0; have_gtk[id] = 1; }
        return 1;
    }
    return 0;
}
static void eapol(const u8 *p, int len, int was_encrypted) {
    static u8 copy[512], kd[256];
    if (!cur.sec || len < 99 || len > (int)sizeof(copy) || p[1] != 3 || p[4] != 2) return;
    int total = 4 + (p[2] << 8 | p[3]), info = p[5] << 8 | p[6], dlen = p[97] << 8 | p[98];
    if (total > len || total < 99 + dlen || (info & 7) != 2 || !(info & 0x80)) return;
    int pairwise = info & 8, has_mic = info & 0x100;
    if (pairwise && !has_mic) {                                       /* message 1 */
        if (have_ptk && !was_encrypted) return;                       /* ignore forged restarts */
        memcpy(replay, p + 9, 8);
        rng_bytes(snonce, 32);
        memcpy(anonce_ptk, p + 17, 32);
        derive_ptk(anonce_ptk);
        wifi_state = W_KEYS; wifi_msg = "Exchanging keys...";
        u8 save = have_ptk; have_ptk = 0;
        eapol_send(0x010A, snonce, rsn_ie, sizeof(rsn_ie));
        have_ptk = save;
        return;
    }
    if (!has_mic || wifi_state < W_KEYS) return;
    memcpy(copy, p, total); memset(copy + 81, 0, 16);
    u8 mic[20];
    hmac_sha1(ptk, 16, copy, total, 0, 0, mic);
    if (differs(mic, p + 81, 16)) { wifi_msg = "Wrong password?"; return; }
    int newer = 0;
    for (int i = 0; i < 8; i++) if (p[9 + i] != replay[i]) { newer = p[9 + i] > replay[i]; break; }
    if (have_replay && !newer) return;                                /* replayed */
    int kl = (info & 0x1000) ? unwrap(ptk + 16, p + 99, dlen, kd) : 0;
    if (!kl || !take_gtk(kd, kl)) return;
    memcpy(replay, p + 9, 8); have_replay = 1;
    if (pairwise) {                                                   /* message 3 */
        if (differs(anonce_ptk, p + 17, 32)) return;
        int first = !have_ptk;
        int enc = was_encrypted;
        u8 save = have_ptk; have_ptk = save && enc;
        eapol_send(0x030A, 0, 0, 0);
        have_ptk = 1;
        if (first) {                                                  /* never reset counters on a repeat */
            tx_pn = 0; memset(rx_pn, 0, sizeof(rx_pn));
            wifi_state = W_UP; wifi_msg = "Connected";
            wifi_connected();
        }
    } else eapol_send(0x0302, 0, 0, 0);                               /* group rekey */
}

/* ---------- receive ---------- */
static void data_frame(u8 *f, int len) {
    int qos = f[0] & 0x80, n = qos ? 26 : 24;
    if ((f[1] & 3) != 2 || len < n + 8 || differs(f + 10, cur.bssid, 6)) return;     /* from our AP only */
    if (differs(f + 4, wifi_mac, 6) && !(f[4] & 1)) return;
    if (!differs(f + 16, wifi_mac, 6)) return;                        /* our own broadcast echoed back */
    if ((f[1] & 4) || (f[22] & 15) || (qos && (f[24] & 0x80))) return;               /* fragments, A-MSDU */
    int encrypted = f[1] & 0x40;
    if (encrypted) {
        if (len < n + 8 + 8 + 8) return;
        u8 *iv = f + n;
        int group = f[4] & 1, id = iv[3] >> 6, tid = qos ? f[24] & 15 : 16;
        if (group ? !have_gtk[id] : !have_ptk) return;
        u64 pn = iv[0] | iv[1] << 8 | (u64)iv[4] << 16 | (u64)iv[5] << 24 | (u64)iv[6] << 32 | (u64)iv[7] << 40;
        u64 *last = group ? &grp_pn[id] : &rx_pn[tid];
        if (pn <= *last) return;
        u8 aad[32], nonce[13], tag[8];
        int al = ccmp_aad(f, qos, aad, nonce, iv), body = len - n - 16;
        ccm(group ? gtk[id] : ptk + 32, nonce, aad, al, f + n + 8, body, tag, 0);
        if (differs(tag, f + len - 8, 8)) return;
        *last = pn;
        n += 8; len -= 8;
    }
    if (f[n] != 0xAA || f[n + 1] != 0xAA) return;
    int type = f[n + 6] << 8 | f[n + 7];
    u8 *d = f + n + 8;
    int dl = len - n - 8;
    if (type == 0x888E) { if (!(f[4] & 1)) eapol(d, dl, encrypted); return; }
    if (wifi_state != W_UP || (cur.sec && !encrypted) || dl > 1500) return;
    int next = (rq_head + 1) % 8;
    if (next == rq_tail) return;
    u8 *e = rxq[rq_head];
    memcpy(e, f + 4, 6); memcpy(e + 6, f + 16, 6); e[12] = type >> 8; e[13] = type;
    memcpy(e + 14, d, dl);
    rxq_len[rq_head] = dl + 14;
    rq_head = next;
}
static void beacon(const u8 *f, int len) {
    if (len < 38) return;
    WifiNet w;
    memset(&w, 0, sizeof(w));
    memcpy(w.bssid, f + 16, 6);
    w.chan = scan_chan; w.rssi = ath_rssi;
    w.sec = (f[34] & 0x10) ? 2 : 0;
    for (int i = 36; i + 2 <= len && i + 2 + f[i + 1] <= len; i += 2 + f[i + 1]) {
        const u8 *d = f + i + 2;
        int id = f[i], l = f[i + 1];
        if (id == 0 && l <= 32) for (int k = 0; k < l; k++) w.ssid[k] = d[k] >= 32 && d[k] < 127 ? d[k] : '?';
        if (id == 3 && l == 1) w.chan = d[0];
        if (id == 48 && l >= 8 && d[5] == 4) {                        /* RSN with CCMP group key */
            int np = d[6] | d[7] << 8, p = 8, ccmp = 0, psk = 0;
            for (int k = 0; k < np && p + 4 <= l; k++, p += 4) ccmp |= d[p + 3] == 4;
            if (p + 2 <= l) { int na = d[p] | d[p + 1] << 8; p += 2; for (int k = 0; k < na && p + 4 <= l; k++, p += 4) psk |= d[p + 3] == 2; }
            if (ccmp && psk) w.sec = 1;
        }
    }
    if (!w.ssid[0]) return;
    int i = 0;
    while (i < wifi_count && differs(wifi_nets[i].bssid, w.bssid, 6)) i++;
    if (i == 24) return;
    if (i == wifi_count) wifi_count++;
    wifi_nets[i] = w;
}
static void frame(u8 *f, int len) {
    if (len < 24) return;
    int type = f[0] & 0x0C, sub = f[0] & 0xF0;
    if (wifi_state == W_SCAN) { if (type == 0 && (sub == 0x80 || sub == 0x50)) beacon(f, len); return; }
    if (wifi_state < W_AUTH) return;
    if (type == 0x08) { if (wifi_state >= W_ASSOC) data_frame(f, len); return; }
    if (type || differs(f + 10, cur.bssid, 6) || differs(f + 4, wifi_mac, 6)) return;
    if (sub == 0xB0 && wifi_state == W_AUTH && len >= 30) {
        if (f[28] | f[29]) fail("The access point refused authentication");
        else { wifi_state = W_ASSOC; wifi_msg = "Associating..."; tries = 0; at = ticks; send_assoc(); }
    } else if (sub == 0x10 && wifi_state == W_ASSOC && len >= 30) {
        if (f[26] | f[27]) { fail("The access point refused the association"); return; }
        ath_set_bss(cur.bssid, f[28] | f[29] << 8);
        if (cur.sec) { wifi_state = W_KEYS; wifi_msg = "Waiting for the key exchange..."; }
        else { wifi_state = W_UP; wifi_msg = "Connected"; wifi_connected(); }
    } else if (sub == 0xC0 || sub == 0xA0) fail(wifi_state == W_KEYS ? "Refused: check the password" : "The access point disconnected us");
}

void wifi_poll(void) {
    static u8 f[2400];
    if (wifi_state < W_SCAN) return;
    for (int i = 0, n; i < 24 && (n = ath_rx(f, sizeof(f))) > 0; i++) frame(f, n);
    if (wifi_state == W_SCAN && ticks - at >= 25) {
        if (++scan_chan > 13) { wifi_state = W_IDLE; wifi_msg = wifi_count ? "Choose a network" : "No networks heard"; if (want_ssid[0]) join_wanted(); return; }
        ath_set_channel(scan_chan); at = ticks; send_probe();
    } else if ((wifi_state == W_AUTH || wifi_state == W_ASSOC) && ticks - at >= 50) {
        at = ticks;
        if (++tries > 4) fail("No answer from the access point");
        else if (wifi_state == W_AUTH) send_auth(); else send_assoc();
    } else if (wifi_state == W_KEYS && (int32_t)(ticks - deadline) > 0) fail("Key exchange timed out: check the password");
}
int wifi_recv(u8 *e, int cap) {
    if (rq_tail == rq_head) return 0;
    int n = rxq_len[rq_tail] < cap ? rxq_len[rq_tail] : cap;
    memcpy(e, rxq[rq_tail], n);
    rq_tail = (rq_tail + 1) % 8;
    return n;
}
