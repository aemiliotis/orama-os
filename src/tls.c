/* TLS 1.3 and 1.2 client: (EC)DHE with X25519 or P-256, AES-GCM or ChaCha20-Poly1305 */
#include "os.h"
#include "tls.h"

int tls_ready, tls_closed;
const char *tls_error = "";
#ifdef HOST_TEST
int test_suite, test_version;                    /* lets the tests force a suite or version */
#endif

enum { S_HELLO, S_EE, S_CERT, S_CV, S_FIN, S_SKE, S_DONE12, S_CCS12, S_FIN12, S_APP };
static int state, v13, suite, kind, klen, alg, ems, failed;
static char host[96];
static u8 crand[32], srand_[32], sid[32], xpriv[32], ppriv[32];
static u8 hs_secret[64], c_hs[64], s_hs[64], c_ap[64], s_ap[64], master[48];
static Hash th256, th384;
typedef struct { u8 key[32], iv[12]; u64 seq; int on; } Keys;
static Keys rd, wr, pend_rd;
static u8 in[18000], hs[65536], chain[65536], peer_pub[65];
static int in_len, hs_len, chain_len, ncerts, peer_len, peer_group;
static Blob certs[8];

static int fail(const char *why) { if (!failed) { tls_error = why; failed = 1; } return -1; }
static void p16(u8 *p, int v) { p[0] = v >> 8; p[1] = v; }
static int g16(const u8 *p) { return p[0] << 8 | p[1]; }
static int g24(const u8 *p) { return p[0] << 16 | p[1] << 8 | p[2]; }

static void transcript(u8 *out) { hash_get(alg == 48 ? &th384 : &th256, out); }

/* HKDF-Expand-Label (RFC 8446 7.1), output up to one hash block */
static void expand(const u8 *secret, const char *label, const u8 *ctx, int clen, u8 *out, int len) {
    u8 info[128], t[64], one = 1; int n = 0, l = strlen(label);
    p16(info, len); n = 2; info[n++] = 6 + l; memcpy(info + n, "tls13 ", 6); n += 6; memcpy(info + n, label, l); n += l;
    info[n++] = clen; memcpy(info + n, ctx, clen); n += clen;
    hmac(alg, secret, alg, info, n, &one, 1, t);
    memcpy(out, t, len);
}
static void traffic(Keys *k, const u8 *secret) {
    expand(secret, "key", 0, 0, k->key, klen);
    expand(secret, "iv", 0, 0, k->iv, 12);
    k->seq = 0; k->on = 1;
}
/* TLS 1.2 PRF */
static void prf(const u8 *secret, int slen, const char *label, const u8 *seed, int n, u8 *out, int len) {
    u8 ls[160], a[64], t[64]; int l = strlen(label);
    memcpy(ls, label, l); memcpy(ls + l, seed, n); l += n;
    hmac(alg, secret, slen, ls, l, 0, 0, a);
    while (len > 0) {
        hmac(alg, secret, slen, a, alg, ls, l, t);
        int k = len < alg ? len : alg;
        memcpy(out, t, k); out += k; len -= k;
        hmac(alg, secret, slen, a, alg, 0, 0, a);
    }
}
static void nonce12(const Keys *k, u64 seq, u8 *n) { memcpy(n, k->iv, 12); for (int i = 0; i < 8; i++) n[11 - i] ^= seq >> (8 * i); }

static void send_record(int type, const u8 *d, int n) {
    static u8 r[4200];
    if (n > 4096) return;
    r[0] = type; r[1] = 3; r[2] = 3;
    if (!wr.on) { p16(r + 3, n); memcpy(r + 5, d, n); tls_tx(r, n + 5); return; }
    u8 nonce[12];
    if (v13) {
        memcpy(r + 5, d, n); r[5 + n] = type; r[0] = 23; p16(r + 3, n + 17);
        nonce12(&wr, wr.seq, nonce);
        aead_seal(kind, wr.key, klen, nonce, r, 5, r + 5, n + 1, r + 6 + n);
        tls_tx(r, n + 22);
    } else {
        u8 aad[13]; int x = kind ? 0 : 8;        /* GCM carries an explicit nonce */
        for (int i = 0; i < 8; i++) aad[i] = wr.seq >> (56 - 8 * i);
        aad[8] = type; aad[9] = 3; aad[10] = 3; p16(aad + 11, n);
        if (kind) nonce12(&wr, wr.seq, nonce); else { memcpy(nonce, wr.iv, 4); memcpy(nonce + 4, aad, 8); memcpy(r + 5, aad, 8); }
        memcpy(r + 5 + x, d, n); p16(r + 3, n + x + 16);
        aead_seal(kind, wr.key, klen, nonce, aad, 13, r + 5 + x, n, r + 5 + x + n);
        tls_tx(r, n + x + 21);
    }
    wr.seq++;
}
static void send_handshake(const u8 *m, int n) {
    hash_add(&th256, m, n); hash_add(&th384, m, n);
    send_record(22, m, n);
}
void tls_write(const u8 *d, int n) {
    if (!tls_ready) return;
    while (n > 0) { int k = n > 1400 ? 1400 : n; send_record(23, d, k); d += k; n -= k; }
}

void tls_start(const char *name) {
    static u8 m[700];
    state = S_HELLO; v13 = suite = ems = failed = 0; tls_ready = tls_closed = 0; tls_error = "";
    in_len = hs_len = chain_len = ncerts = 0; rd.on = wr.on = 0; alg = 32;
    scopy(host, name, sizeof(host));
    hash_init(&th256, 32); hash_init(&th384, 48);
    rng_bytes(crand, 32); rng_bytes(sid, 32); rng_bytes(xpriv, 32); rng_bytes(ppriv, 32);
    ppriv[0] &= 0x7f;                            /* stay below the group order */
    static const u8 base[32] = { 9 };
    static u8 xpub[32], ppub[65];
    x25519(xpub, xpriv, base);
    ec_mul(256, ppriv, 0, ppub);

    int n = 4;
    #define W8(v) (m[n++] = (v))
    #define W16(v) (p16(m + n, (v)), n += 2)
    #define WB(p, l) (memcpy(m + n, (p), (l)), n += (l))
    W16(0x0303); WB(crand, 32); W8(32); WB(sid, 32);
    static const unsigned short suites[] = { 0x1301, 0x1303, 0x1302, 0xc02b, 0xc02f, 0xcca9, 0xcca8, 0xc02c, 0xc030 };
#ifdef HOST_TEST
    if (test_suite) { W16(2); W16(test_suite); } else
#endif
    { W16(sizeof(suites)); for (unsigned i = 0; i < sizeof(suites) / 2; i++) W16(suites[i]); }
    W8(1); W8(0);
    int ext = n; n += 2;
    int hl = strlen(host), is_name = 0;
    for (int i = 0; i < hl; i++) if (!(host[i] == '.' || (host[i] >= '0' && host[i] <= '9'))) is_name = 1;
    if (is_name) { W16(0); W16(hl + 5); W16(hl + 3); W8(0); W16(hl); WB(host, hl); }
    W16(10); W16(6); W16(4); W16(0x001d); W16(0x0017);
    W16(11); W16(2); W8(1); W8(0);
    static const unsigned short sigs[] = { 0x0403, 0x0804, 0x0401, 0x0503, 0x0805, 0x0501, 0x0806, 0x0601 };
    W16(13); W16(sizeof(sigs) + 2); W16(sizeof(sigs)); for (int i = 0; i < 8; i++) W16(sigs[i]);
    W16(16); W16(11); W16(9); W8(8); WB("http/1.1", 8);
    W16(23); W16(0);
    W16(0xff01); W16(1); W8(0);
#ifdef HOST_TEST
    if (test_version == 12) { } else
#endif
    { W16(43); W16(5); W8(4); W16(0x0304); W16(0x0303); }
    W16(51); W16(107); W16(105); W16(0x001d); W16(32); WB(xpub, 32); W16(0x0017); W16(65); WB(ppub, 65);
    p16(m + ext, n - ext - 2);
    m[0] = 1; m[1] = 0; p16(m + 2, n - 4);
    send_handshake(m, n);
}

static int shared_secret(u8 *out) {              /* returns length, 0 on a bad peer key */
    if (peer_group == 0x001d && peer_len == 32) {
        x25519(out, xpriv, peer_pub);
        u8 z = 0; for (int i = 0; i < 32; i++) z |= out[i];
        return z ? 32 : 0;
    }
    if (peer_group == 0x0017 && peer_len == 65) {
        u8 pt[65];
        if (!ec_mul(256, ppriv, peer_pub, pt)) return 0;
        memcpy(out, pt + 1, 32); return 32;
    }
    return 0;
}

static int server_hello(const u8 *b, int n) {
    static const u8 hrr[8] = { 0xcf, 0x21, 0xad, 0x74, 0xe5, 0x9a, 0x61, 0x11 };
    if (n < 38 || g16(b) != 0x0303) return fail("Unsupported TLS version");
    memcpy(srand_, b + 2, 32);
    int sl = b[34], p = 35 + sl;
    if (sl > 32 || p + 3 > n) return fail("Bad ServerHello");
    suite = g16(b + p); p += 3;
    int ver = 0x0303;
    for (int end = p + 2 <= n ? p + 2 + g16(b + p) : p, q = p + 2; q + 4 <= end && end <= n; ) {
        int t = g16(b + q), l = g16(b + q + 2); q += 4;
        if (q + l > end) return fail("Bad ServerHello");
        if (t == 43 && l == 2) ver = g16(b + q);
        if (t == 23) ems = 1;
        if (t == 51 && l >= 4 && g16(b + q + 2) == l - 4 && l - 4 <= 65) { peer_group = g16(b + q); peer_len = l - 4; memcpy(peer_pub, b + q + 4, peer_len); }
        q += l;
    }
    v13 = ver == 0x0304;
    int bad = 0; for (int i = 0; i < 8; i++) bad |= srand_[i] ^ hrr[i];
    if (!bad) return fail("Server wants an unsupported key exchange");
    if (v13 != (suite >> 8 == 0x13)) return fail("Server chose an invalid cipher");
    switch (suite) {
    case 0x1301: case 0xc02b: case 0xc02f: kind = 0; klen = 16; alg = 32; break;
    case 0x1302: case 0xc02c: case 0xc030: kind = 0; klen = 32; alg = 48; break;
    case 0x1303: case 0xcca9: case 0xcca8: kind = 1; klen = 32; alg = 32; break;
    default: return fail("Server chose an unsupported cipher");
    }
    if (!v13) {
        if (ver != 0x0303) return fail("Unsupported TLS version");
        const u8 *tail = srand_ + 24; int dg = !strncmp((const char *)tail, "DOWNGRD", 7);
#ifdef HOST_TEST
        if (test_version == 12) dg = 0;
#endif
        if (dg) return fail("Connection downgrade detected");
        state = S_CERT;
        return 0;
    }
    state = S_EE;
    return 0;
}
static void derive_handshake(void) {             /* called once ServerHello is in the transcript */
    u8 zero[64] = {0}, early[64], derived[64], empty[64], shared[32], th[64];
    Hash e; hash_init(&e, alg); hash_get(&e, empty);
    int sl = shared_secret(shared);
    if (!sl) { fail("Bad server key share"); return; }
    hmac(alg, zero, alg, zero, alg, 0, 0, early);
    expand(early, "derived", empty, alg, derived, alg);
    hmac(alg, derived, alg, shared, sl, 0, 0, hs_secret);
    transcript(th);
    expand(hs_secret, "c hs traffic", th, alg, c_hs, alg);
    expand(hs_secret, "s hs traffic", th, alg, s_hs, alg);
    traffic(&rd, s_hs);
}
static int take_certs(const u8 *b, int n) {
    int p = v13 ? 1 + (n ? b[0] : 0) : 0;
    if (p + 3 > n) return fail("Bad certificate message");
    int end = p + 3 + g24(b + p); p += 3;
    if (end > n) return fail("Bad certificate message");
    while (p + 3 <= end) {
        int l = g24(b + p); p += 3;
        if (l < 1 || p + l > end) return fail("Bad certificate message");
        if (ncerts < 8 && chain_len + l <= (int)sizeof(chain)) {
            memcpy(chain + chain_len, b + p, l);
            certs[ncerts].p = chain + chain_len; certs[ncerts].n = l; ncerts++; chain_len += l;
        }
        p += l;
        if (v13) { if (p + 2 > end) return fail("Bad certificate message"); p += 2 + g16(b + p); }
    }
    const char *why = "Certificate check failed";
    if (!cert_verify_chain(certs, ncerts, host, &why)) return fail(why);
    return 0;
}
static void finished_mac(const u8 *secret, u8 *out) {
    u8 key[64], th[64];
    expand(secret, "finished", 0, 0, key, alg);
    transcript(th);
    hmac(alg, key, alg, th, alg, 0, 0, out);
}
static int equal(const u8 *a, const u8 *b, int n) { int d = 0; while (n--) d |= a[n] ^ b[n]; return !d; }

static void client_flight12(void) {
    u8 m[96], shared[32], seed[64], th[64], kb[88];
    int n = 4;
    static const u8 base[32] = { 9 };
    if (peer_group == 0x001d) { m[n++] = 32; x25519(m + n, xpriv, base); n += 32; }
    else { m[n++] = 65; ec_mul(256, ppriv, 0, m + n); n += 65; }
    int sl = shared_secret(shared);
    if (!sl) { fail("Bad server key"); return; }
    m[0] = 16; m[1] = 0; p16(m + 2, n - 4);
    send_handshake(m, n);
    if (ems) { transcript(th); prf(shared, sl, "extended master secret", th, alg, master, 48); }
    else { memcpy(seed, crand, 32); memcpy(seed + 32, srand_, 32); prf(shared, sl, "master secret", seed, 64, master, 48); }
    memcpy(seed, srand_, 32); memcpy(seed + 32, crand, 32);
    int iv = kind ? 12 : 4;
    prf(master, 48, "key expansion", seed, 64, kb, 2 * (klen + iv));
    memcpy(wr.key, kb, klen); memcpy(pend_rd.key, kb + klen, klen);
    memcpy(wr.iv, kb + 2 * klen, iv); memcpy(pend_rd.iv, kb + 2 * klen + iv, iv);
    u8 one = 1;
    send_record(20, &one, 1);
    wr.on = 1; wr.seq = 0; pend_rd.on = 1; pend_rd.seq = 0;
    transcript(th);
    m[0] = 20; m[1] = m[2] = 0; m[3] = 12;
    prf(master, 48, "client finished", th, alg, m + 4, 12);
    send_handshake(m, 16);
}

/* one complete handshake message, header included */
static int message(const u8 *m, int n) {
    int t = m[0]; const u8 *b = m + 4; int l = n - 4;
    u8 th[64], mac[64];
    if (state == S_APP) {
        if (v13 && t == 24 && l == 1) {          /* KeyUpdate */
            expand(s_ap, "traffic upd", 0, 0, mac, alg); memcpy(s_ap, mac, alg); traffic(&rd, s_ap);
            if (b[0]) {
                static const u8 ku[5] = { 24, 0, 0, 1, 0 };
                send_record(22, ku, 5);
                expand(c_ap, "traffic upd", 0, 0, mac, alg); memcpy(c_ap, mac, alg); traffic(&wr, c_ap);
            }
        }
        return 0;                                /* tickets and the rest are ignored */
    }
    if (t == 13) return fail("Server requires a client certificate");
    switch (state) {
    case S_HELLO:
        if (t != 2 || server_hello(b, l)) return fail("Bad ServerHello");
        break;
    case S_EE:
        if (t != 8) return fail("Unexpected handshake message");
        state = S_CERT; break;
    case S_CERT:
        if (t != 11 || take_certs(b, l)) return fail("Bad certificate");
        state = v13 ? S_CV : S_SKE; break;
    case S_CV: {
        if (t != 15 || l < 4 || g16(b + 2) != l - 4) return fail("Bad CertificateVerify");
        static u8 msg[64 + 34 + 64];
        memset(msg, 32, 64); memcpy(msg + 64, "TLS 1.3, server CertificateVerify", 34);
        transcript(msg + 98);
        int scheme = g16(b);
        if ((scheme & 0xff) == 1 || !cert_check_signature(&certs[0], scheme, msg, 98 + alg, b + 4, l - 4)) return fail("Server signature is wrong");
        state = S_FIN; break;
    }
    case S_FIN: {
        finished_mac(s_hs, mac);
        if (t != 20 || l != alg || !equal(mac, b, alg)) return fail("Handshake integrity check failed");
        hash_add(&th256, m, n); hash_add(&th384, m, n);
        u8 zero[64] = {0}, empty[64], derived[64], ms[64], fin[68];
        Hash e; hash_init(&e, alg); hash_get(&e, empty);
        expand(hs_secret, "derived", empty, alg, derived, alg);
        hmac(alg, derived, alg, zero, alg, 0, 0, ms);
        transcript(th);
        expand(ms, "c ap traffic", th, alg, c_ap, alg);
        expand(ms, "s ap traffic", th, alg, s_ap, alg);
        u8 one = 1; send_record(20, &one, 1);
        traffic(&wr, c_hs);
        finished_mac(c_hs, fin + 4);
        fin[0] = 20; fin[1] = fin[2] = 0; fin[3] = alg;
        send_record(22, fin, 4 + alg);
        traffic(&wr, c_ap); traffic(&rd, s_ap);
        state = S_APP; tls_ready = 1;
        return 0;
    }
    case S_SKE: {
        if (t != 12 || l < 8 || b[0] != 3) return fail("Unsupported key exchange");
        peer_group = g16(b + 1); peer_len = b[3];
        int p = 4 + peer_len;
        if (peer_len > 65 || p + 4 > l || g16(b + p + 2) != l - p - 4) return fail("Bad key exchange");
        memcpy(peer_pub, b + 4, peer_len);
        static u8 msg[200];
        memcpy(msg, crand, 32); memcpy(msg + 32, srand_, 32); memcpy(msg + 64, b, p);
        if (!cert_check_signature(&certs[0], g16(b + p), msg, 64 + p, b + p + 4, l - p - 4)) return fail("Server signature is wrong");
        state = S_DONE12; break;
    }
    case S_DONE12:
        if (t != 14) return fail("Unexpected handshake message");
        hash_add(&th256, m, n); hash_add(&th384, m, n);
        client_flight12();
        state = S_CCS12;
        return failed ? -1 : 0;
    case S_FIN12:
        transcript(th);
        prf(master, 48, "server finished", th, alg, mac, 12);
        if (t != 20 || l != 12 || !equal(mac, b, 12)) return fail("Handshake integrity check failed");
        state = S_APP; tls_ready = 1;
        return 0;
    default:
        return fail("Unexpected handshake message");
    }
    hash_add(&th256, m, n); hash_add(&th384, m, n);
    if (t == 2 && v13) derive_handshake();
    return failed ? -1 : 0;
}

static int record(u8 *r, int n) {
    int type = r[0];
    u8 *b = r + 5;
    n -= 5;
    if (type == 20) {                            /* ChangeCipherSpec */
        if (v13) return 0;
        if (state != S_CCS12 || hs_len) return fail("Unexpected cipher change");
        rd = pend_rd; state = S_FIN12;
        return 0;
    }
    if (rd.on) {
        u8 nonce[12];
        if (v13) {
            if (type != 23 || n < 17) return fail("Unprotected data received");
            nonce12(&rd, rd.seq, nonce);
            if (!aead_open(kind, rd.key, klen, nonce, r, 5, b, n - 16, b + n - 16)) return fail("Data was tampered with");
            n -= 16;
            while (n && !b[n - 1]) n--;
            if (!n) return fail("Bad record");
            type = b[--n];
        } else {
            u8 aad[13]; int x = kind ? 0 : 8;
            if (n < x + 16) return fail("Bad record");
            for (int i = 0; i < 8; i++) aad[i] = rd.seq >> (56 - 8 * i);
            aad[8] = type; aad[9] = 3; aad[10] = 3; p16(aad + 11, n - x - 16);
            if (kind) nonce12(&rd, rd.seq, nonce); else { memcpy(nonce, rd.iv, 4); memcpy(nonce + 4, b, 8); }
            b += x; n -= x + 16;
            if (!aead_open(kind, rd.key, klen, nonce, aad, 13, b, n, b + n)) return fail("Data was tampered with");
        }
        rd.seq++;
    }
    if (type == 21) {
        if (n >= 2 && b[1] == 0 && state == S_APP) { tls_closed = 1; return 0; }
        return fail(n >= 2 && b[1] == 70 ? "Server needs a newer TLS version" : "Server refused the secure connection");
    }
    if (type == 23) {
        if (state != S_APP) return fail("Data before handshake");
        tls_data(b, n);
        return 0;
    }
    if (type != 22 || hs_len + n > (int)sizeof(hs)) return fail("Bad record");
    memcpy(hs + hs_len, b, n); hs_len += n;
    int off = 0;
    while (hs_len - off >= 4) {
        int l = 4 + g24(hs + off + 1);
        if (l > (int)sizeof(hs)) return fail("Handshake too large");
        if (hs_len - off < l) break;
        if (message(hs + off, l)) return -1;
        off += l;
    }
    memmove(hs, hs + off, hs_len - off); hs_len -= off;
    return 0;
}
int tls_feed(const u8 *d, int n) {
    while (n > 0 && !failed) {
        int want = in_len < 5 ? 5 : 5 + g16(in + 3);
        if (want > (int)sizeof(in)) return fail("This is not a TLS server");
        int k = want - in_len < n ? want - in_len : n;
        memcpy(in + in_len, d, k); in_len += k; d += k; n -= k;
        if (in_len >= 5 && in_len == 5 + g16(in + 3)) { record(in, in_len); in_len = 0; }
    }
    return failed ? -1 : 0;
}
