/* Certificate parsing and chain validation against the built-in root store */
#include "os.h"
#include "tls.h"
#include "roots.h"

#ifdef HOST_TEST
Root test_root;                                  /* extra trust anchor for the test suite */
#endif

typedef struct { const u8 *p, *end; } Der;
/* reads one TLV; body = contents, whole = including header */
static int tlv(Der *d, Der *body, Blob *whole) {
    const u8 *p = d->p;
    if (d->end - p < 2) return -1;
    int tag = *p++, n = *p++;
    if (n & 0x80) {
        int k = n & 0x7f; n = 0;
        if (k < 1 || k > 3 || d->end - p < k) return -1;
        while (k--) n = n << 8 | *p++;
    }
    if (n > d->end - p) return -1;
    if (whole) { whole->p = d->p; whole->n = p + n - d->p; }
    if (body) { body->p = p; body->end = p + n; }
    d->p = p + n;
    return tag;
}
static int same(const Der *d, const char *s, int n) {
    if (d->end - d->p != n) return 0;
    for (int i = 0; i < n; i++) if (d->p[i] != (u8)s[i]) return 0;
    return 1;
}
static int beq(const u8 *a, int an, const u8 *b, int bn) {
    if (an != bn) return 0;
    while (an--) if (a[an] != b[an]) return 0;
    return 1;
}
#define OID(d, s) same(&d, s, sizeof(s) - 1)

typedef struct {
    Blob tbs, issuer, subject, spki;
    Der sigalg, sig, san;
    char from[16], to[16];
    int ca, pathlen, usage_ok, eku_ok, unknown;
} Cert;

static int date(Der *d, char *out) {             /* -> YYYYMMDDHHMMSS */
    Der b; int t = tlv(d, &b, 0), n = b.end - b.p;
    if (t == 0x17 && n == 13) { scopy(out, b.p[0] < '5' ? "20" : "19", 3); memcpy(out + 2, b.p, 12); }
    else if (t == 0x18 && n == 15) memcpy(out, b.p, 14);
    else return 0;
    out[14] = 0;
    return 1;
}
static int parse(const Blob *raw, Cert *c) {
    Der d = { raw->p, raw->p + raw->n }, cert, tbs, x, val;
    memset(c, 0, sizeof(*c));
    c->pathlen = -1; c->usage_ok = 1; c->eku_ok = 1;
    if (tlv(&d, &cert, 0) != 0x30 || tlv(&cert, &tbs, &c->tbs) != 0x30) return 0;
    if (tlv(&cert, &x, 0) != 0x30 || tlv(&x, &c->sigalg, 0) != 6) return 0;
    if (tlv(&cert, &c->sig, 0) != 3 || c->sig.p >= c->sig.end) return 0;
    c->sig.p++;
    if (tbs.p < tbs.end && *tbs.p == 0xa0) tlv(&tbs, 0, 0);
    tlv(&tbs, 0, 0); tlv(&tbs, 0, 0);                        /* serial, signature algorithm */
    if (tlv(&tbs, 0, &c->issuer) != 0x30 || tlv(&tbs, &x, 0) != 0x30) return 0;
    if (!date(&x, c->from) || !date(&x, c->to)) return 0;
    if (tlv(&tbs, 0, &c->subject) != 0x30 || tlv(&tbs, 0, &c->spki) != 0x30) return 0;
    while (tbs.p < tbs.end) {
        int tag = tlv(&tbs, &x, 0);
        if (tag < 0) return 0;                 /* malformed: would otherwise never advance */
        if (tag != 0xa3) continue;
        Der list, ext;
        if (tlv(&x, &list, 0) != 0x30) return 0;
        while (list.p < list.end) {
            Der oid; int critical = 0, t;
            if (tlv(&list, &ext, 0) != 0x30 || tlv(&ext, &oid, 0) != 6) return 0;
            t = tlv(&ext, &val, 0);
            if (t == 1) { critical = val.p < val.end && *val.p; t = tlv(&ext, &val, 0); }
            if (t != 4) return 0;
            Der in, item;
            if (OID(oid, "\x55\x1d\x11")) { if (tlv(&val, &c->san, 0) != 0x30) return 0; }
            else if (OID(oid, "\x55\x1d\x13")) {
                if (tlv(&val, &in, 0) != 0x30) return 0;
                if (in.p < in.end && *in.p == 1 && tlv(&in, &item, 0) == 1) c->ca = item.p < item.end && *item.p;
                if (in.p < in.end && tlv(&in, &item, 0) == 2 && item.end - item.p == 1) c->pathlen = *item.p;
            } else if (OID(oid, "\x55\x1d\x0f")) {
                if (tlv(&val, &in, 0) != 3 || in.end - in.p < 2) return 0;
                c->usage_ok = in.p[1] >> 2 & 1;                /* keyCertSign */
            } else if (OID(oid, "\x55\x1d\x25")) {
                if (tlv(&val, &in, 0) != 0x30) return 0;
                c->eku_ok = 0;
                while (in.p < in.end && tlv(&in, &item, 0) == 6)
                    if (OID(item, "\x2b\x06\x01\x05\x05\x07\x03\x01") || OID(item, "\x55\x1d\x25\x00")) c->eku_ok = 1;
            } else if (critical && !OID(oid, "\x55\x1d\x20")) c->unknown = 1;   /* e.g. name constraints */
        }
    }
    return 1;
}

/* verify sig over msg using a SubjectPublicKeyInfo. pss only applies to RSA keys. */
static int verify_with(Blob spki, int alg, int pss, int want_ec, const u8 *msg, int mlen, const u8 *sig, int slen) {
    Der d = { spki.p, spki.p + spki.n }, s, a, oid, param, key;
    if (tlv(&d, &s, 0) != 0x30 || tlv(&s, &a, 0) != 0x30 || tlv(&a, &oid, 0) != 6 || tlv(&s, &key, 0) != 3 || key.end - key.p < 2) return 0;
    key.p++;
    u8 h[64]; Hash hs;
    hash_init(&hs, alg); hash_add(&hs, msg, mlen); hash_get(&hs, h);
    if (OID(oid, "\x2a\x86\x48\x86\xf7\x0d\x01\x01\x01")) {
        Der seq, n, e;
        if (want_ec || tlv(&key, &seq, 0) != 0x30 || tlv(&seq, &n, 0) != 2 || tlv(&seq, &e, 0) != 2) return 0;
        return rsa_verify(n.p, n.end - n.p, e.p, e.end - e.p, pss, alg, h, sig, slen);
    }
    if (!want_ec || !OID(oid, "\x2a\x86\x48\xce\x3d\x02\x01") || tlv(&a, &param, 0) != 6) return 0;
    int bits = OID(param, "\x2a\x86\x48\xce\x3d\x03\x01\x07") ? 256 : OID(param, "\x2b\x81\x04\x00\x22") ? 384 : 0;
    if (!bits || key.end - key.p != 1 + bits / 4) return 0;
    return ecdsa_verify(bits, key.p, h, alg, sig, slen);
}
static int signed_by(const Cert *c, Blob spki) {
    Der o = c->sigalg;
    int alg = 0, ec = 0;
    if (o.end - o.p == 9 && o.p[0] == 0x2a && o.p[7] == 1) alg = o.p[8] == 11 ? 32 : o.p[8] == 12 ? 48 : o.p[8] == 13 ? 64 : 0;
    if (o.end - o.p == 8 && o.p[0] == 0x2a && o.p[6] == 3) { ec = 1; alg = o.p[7] == 2 ? 32 : o.p[7] == 3 ? 48 : o.p[7] == 4 ? 64 : 0; }
    return alg && verify_with(spki, alg, 0, ec, c->tbs.p, c->tbs.n, c->sig.p, c->sig.end - c->sig.p);
}
/* TLS SignatureScheme, for CertificateVerify / ServerKeyExchange */
int cert_check_signature(const Blob *raw, int scheme, const u8 *msg, int mlen, const u8 *sig, int slen) {
    Cert c;
    if (!parse(raw, &c)) return 0;
    switch (scheme) {
    case 0x0401: return verify_with(c.spki, 32, 0, 0, msg, mlen, sig, slen);
    case 0x0501: return verify_with(c.spki, 48, 0, 0, msg, mlen, sig, slen);
    case 0x0601: return verify_with(c.spki, 64, 0, 0, msg, mlen, sig, slen);
    case 0x0804: return verify_with(c.spki, 32, 1, 0, msg, mlen, sig, slen);
    case 0x0805: return verify_with(c.spki, 48, 1, 0, msg, mlen, sig, slen);
    case 0x0806: return verify_with(c.spki, 64, 1, 0, msg, mlen, sig, slen);
    case 0x0403: return verify_with(c.spki, 32, 0, 1, msg, mlen, sig, slen);
    case 0x0503: return verify_with(c.spki, 48, 0, 1, msg, mlen, sig, slen);
    }
    return 0;
}

static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int name_match(const u8 *pat, int n, const char *host) {
    if (n > 2 && pat[0] == '*' && pat[1] == '.') {
        const char *dot = contains(host, ".");
        int dots = 0; for (int i = 2; i < n; i++) dots += pat[i] == '.';
        if (!dot || dot == host || !dots) return 0;          /* never *.com */
        host = dot; pat++; n--;
    }
    for (int i = 0; i < n; i++) if (!host[i] || low(pat[i]) != low(host[i])) return 0;
    return !host[n];
}
static int host_ok(const Cert *c, const char *host) {
    Der s = c->san, v;
    u8 ip[4] = {0}; int parts = 0, num = 0, digits = 0, is_ip = 1;
    for (const char *p = host; ; p++) {
        if (*p >= '0' && *p <= '9') { num = num * 10 + *p - '0'; digits++; if (num > 255) is_ip = 0; }
        else if ((*p == '.' || !*p) && digits && parts < 4) { ip[parts++] = num; num = digits = 0; if (!*p) break; }
        else { is_ip = 0; break; }
    }
    is_ip &= parts == 4;
    while (s.p && s.p < s.end) {
        int t = tlv(&s, &v, 0);
        if (t < 0) break;
        if (!is_ip && t == 0x82 && name_match(v.p, v.end - v.p, host)) return 1;
        if (is_ip && t == 0x87 && beq(v.p, v.end - v.p, ip, 4)) return 1;
    }
    return 0;
}

#define MAXC 8
int cert_verify_chain(const Blob *certs, int n, const char *host, const char **why) {
    static Cert c[MAXC];
    if (n < 1) { *why = "The server sent no certificate"; return 0; }
    if (n > MAXC) n = MAXC;
    for (int i = 0; i < n; i++) if (!parse(&certs[i], &c[i])) {
        if (!i) { *why = "Unreadable certificate"; return 0; }
        memset(&c[i], 0, sizeof(c[i]));
    }
    if (!host_ok(&c[0], host)) { *why = "Certificate is for a different site"; return 0; }
    if (!c[0].eku_ok) { *why = "Certificate is not valid for web servers"; return 0; }
    DateTime t; rtc_read(&t);
    char now[16]; fmt_date(now, &t);
    char stamp[16] = { now[0], now[1], now[2], now[3], now[5], now[6], now[8], now[9] };
    fmt_time(now, &t);
    char tm[7] = { now[0], now[1], now[3], now[4], now[6], now[7], 0 };
    scopy(stamp + 8, tm, 8);
    int used = 1, cur = 0;
    for (int depth = 0; depth < MAXC; depth++) {
        Cert *x = &c[cur];
        if (strcmp(stamp, x->from) < 0 || strcmp(stamp, x->to) > 0) { *why = "Certificate expired or not yet valid (check the clock)"; return 0; }
        if (x->unknown) { *why = "Certificate uses an unsupported restriction"; return 0; }
        if (depth && (!x->ca || !x->usage_ok || !x->eku_ok || (x->pathlen >= 0 && depth - 1 > x->pathlen))) { *why = "Invalid intermediate certificate"; return 0; }
        int nr = sizeof(roots) / sizeof(roots[0]);
#ifdef HOST_TEST
        nr++;
#endif
        for (int i = 0; i < nr; i++) {
            const Root *r;
#ifdef HOST_TEST
            r = i == nr - 1 ? &test_root : &roots[i];
#else
            r = &roots[i];
#endif
            if (!r->subject) continue;
            Blob key = { r->spki, r->spki_len };
            if (beq(r->subject, r->subject_len, x->subject.p, x->subject.n) && beq(key.p, key.n, x->spki.p, x->spki.n)) return 1;
            if (beq(r->subject, r->subject_len, x->issuer.p, x->issuer.n) && signed_by(x, key)) return 1;
        }
        int next = -1;
        for (int i = 1; i < n && next < 0; i++)
            if (!(used >> i & 1) && c[i].subject.n && beq(c[i].subject.p, c[i].subject.n, x->issuer.p, x->issuer.n) && signed_by(x, c[i].spki)) next = i;
        if (next < 0) break;
        used |= 1 << next; cur = next;
    }
    *why = "Certificate is not signed by a trusted authority";
    return 0;
}
