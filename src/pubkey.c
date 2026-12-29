/* Montgomery modular arithmetic, X25519, NIST P-256/P-384, RSA and ECDSA verification */
#include "os.h"
#include "tls.h"

#define L 128                                    /* up to 4096 bits */
typedef struct { int n; u32 m[L], rr[L], one[L], inv; } Mod;

static int cmp(const u32 *a, const u32 *b, int n) { while (n--) if (a[n] != b[n]) return a[n] > b[n] ? 1 : -1; return 0; }
static int is0(const u32 *a, int n) { u32 v = 0; while (n--) v |= a[n]; return !v; }
static u32 sub(u32 *r, const u32 *a, const u32 *b, int n) {
    u64 br = 0;
    for (int i = 0; i < n; i++) { u64 t = (u64)a[i] - b[i] - br; r[i] = t; br = t >> 63; }
    return br;
}
static void load(u32 *r, int n, const u8 *p, int len) {
    memset(r, 0, n * 4);
    for (int i = 0; i < len && i < n * 4; i++) r[i / 4] |= (u32)p[len - 1 - i] << (8 * (i % 4));
}
static void store(const u32 *a, u8 *p, int len) { for (int i = 0; i < len; i++) p[len - 1 - i] = a[i / 4] >> (8 * (i % 4)); }

static void add_m(const Mod *M, u32 *r, const u32 *a, const u32 *b) {
    u64 c = 0;
    for (int i = 0; i < M->n; i++) { c += (u64)a[i] + b[i]; r[i] = c; c >>= 32; }
    if (c || cmp(r, M->m, M->n) >= 0) sub(r, r, M->m, M->n);
}
static void sub_m(const Mod *M, u32 *r, const u32 *a, const u32 *b) {
    if (sub(r, a, b, M->n)) { u64 c = 0; for (int i = 0; i < M->n; i++) { c += (u64)r[i] + M->m[i]; r[i] = c; c >>= 32; } }
}
static void mul(const Mod *M, u32 *r, const u32 *a, const u32 *b) {   /* a*b/R mod m */
    int n = M->n;
    u32 t[L + 2];
    memset(t, 0, (n + 2) * 4);
    for (int i = 0; i < n; i++) {
        u64 c = 0;
        for (int j = 0; j < n; j++) { c += (u64)a[j] * b[i] + t[j]; t[j] = c; c >>= 32; }
        c += t[n]; t[n] = c; t[n + 1] = c >> 32;
        u32 q = t[0] * M->inv;
        c = ((u64)q * M->m[0] + t[0]) >> 32;
        for (int j = 1; j < n; j++) { c += (u64)q * M->m[j] + t[j]; t[j - 1] = c; c >>= 32; }
        c += t[n]; t[n - 1] = c; t[n] = t[n + 1] + (u32)(c >> 32);
    }
    if (t[n] || cmp(t, M->m, n) >= 0) sub(t, t, M->m, n);
    memcpy(r, t, n * 4);
}
static int mod_init(Mod *M, const u8 *be, int len) {
    while (len && !*be) { be++; len--; }
    if (len < 4 || len > L * 4 || !(be[len - 1] & 1)) return 0;
    M->n = (len + 3) / 4;
    load(M->m, M->n, be, len);
    u32 x = M->m[0];
    for (int i = 0; i < 5; i++) x *= 2 - M->m[0] * x;
    M->inv = 0u - x;
    u32 v[L]; memset(v, 0, sizeof(v)); v[0] = 1;
    for (int i = 0; i < 64 * M->n; i++) { add_m(M, v, v, v); if (i == 32 * M->n - 1) memcpy(M->one, v, M->n * 4); }
    memcpy(M->rr, v, M->n * 4);
    return 1;
}
static void to(const Mod *M, u32 *r, const u32 *a) { mul(M, r, a, M->rr); }
static void from(const Mod *M, u32 *r, const u32 *a) { u32 u[L]; memset(u, 0, M->n * 4); u[0] = 1; mul(M, r, a, u); }
static void power(const Mod *M, u32 *r, const u32 *a, const u8 *e, int elen) {   /* Montgomery in and out */
    u32 x[L], b[L];
    memcpy(b, a, M->n * 4); memcpy(x, M->one, M->n * 4);
    for (int i = 0; i < elen * 8; i++) { mul(M, x, x, x); if (e[i / 8] >> (7 - i % 8) & 1) mul(M, x, x, b); }
    memcpy(r, x, M->n * 4);
}
static void invert(const Mod *M, u32 *r, const u32 *a) {   /* prime modulus: a^(m-2) */
    u8 e[L * 4];
    store(M->m, e, M->n * 4);
    for (int i = M->n * 4 - 1, borrow = 2; borrow; i--) { int v = e[i] - borrow; borrow = v < 0; e[i] = v; }
    power(M, r, a, e, M->n * 4);
}

/* ---------- X25519 ---------- */
void x25519(u8 out[32], const u8 scalar[32], const u8 point[32]) {
    static Mod P; static int ready;
    if (!ready) { u8 p[32]; memset(p, 0xff, 32); p[0] = 0x7f; p[31] = 0xed; mod_init(&P, p, 32); ready = 1; }
    u8 k[32], u[32];
    memcpy(k, scalar, 32); k[0] &= 248; k[31] &= 127; k[31] |= 64;
    for (int i = 0; i < 32; i++) u[i] = point[31 - i];
    u[0] &= 0x7f;
    u32 x1[8], x2[8], z2[8], x3[8], z3[8], a[8], aa[8], b[8], bb[8], e[8], c[8], d[8], da[8], cb[8], a24[8] = {121665};
    load(x1, 8, u, 32);
    if (cmp(x1, P.m, 8) >= 0) sub(x1, x1, P.m, 8);
    to(&P, x1, x1); to(&P, a24, a24);
    memcpy(x2, P.one, 32); memset(z2, 0, 32); memcpy(x3, x1, 32); memcpy(z3, P.one, 32);
    int swap = 0;
    for (int t = 254; t >= -1; t--) {
        int kt = t < 0 ? 0 : k[t / 8] >> (t % 8) & 1;
        u32 mask = 0u - (u32)(swap ^ kt);
        for (int i = 0; i < 8; i++) {
            u32 d1 = mask & (x2[i] ^ x3[i]), d2 = mask & (z2[i] ^ z3[i]);
            x2[i] ^= d1; x3[i] ^= d1; z2[i] ^= d2; z3[i] ^= d2;
        }
        swap = kt;
        if (t < 0) break;
        add_m(&P, a, x2, z2); mul(&P, aa, a, a); sub_m(&P, b, x2, z2); mul(&P, bb, b, b); sub_m(&P, e, aa, bb);
        add_m(&P, c, x3, z3); sub_m(&P, d, x3, z3); mul(&P, da, d, a); mul(&P, cb, c, b);
        add_m(&P, x3, da, cb); mul(&P, x3, x3, x3);
        sub_m(&P, z3, da, cb); mul(&P, z3, z3, z3); mul(&P, z3, z3, x1);
        mul(&P, x2, aa, bb);
        mul(&P, z2, a24, e); add_m(&P, z2, z2, aa); mul(&P, z2, e, z2);
    }
    invert(&P, z2, z2); mul(&P, x2, x2, z2); from(&P, x2, x2);
    store(x2, u, 32);
    for (int i = 0; i < 32; i++) out[i] = u[31 - i];
}

/* ---------- short Weierstrass curves with a = -3 ---------- */
static const char *P256[5] = {
 "ffffffff00000001000000000000000000000000ffffffffffffffffffffffff", "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551",
 "5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b",
 "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296", "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5" };
static const char *P384[5] = {
 "fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffff0000000000000000ffffffff",
 "ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973",
 "b3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875ac656398d8a2ed19d2a85c8edd3ec2aef",
 "aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7",
 "3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f" };
typedef struct { u32 x[12], y[12], z[12]; } Pt;
static Mod P, N;
static u32 B[12];
static Pt G;
static int cur, bytes;

static void hex(const char *s, u8 *out, int n) {
    for (int i = 0; i < n; i++) {
        int a = s[2 * i], b = s[2 * i + 1];
        out[i] = (a <= '9' ? a - '0' : a - 'a' + 10) << 4 | (b <= '9' ? b - '0' : b - 'a' + 10);
    }
}
static void curve(int bits) {
    if (cur == bits) return;
    cur = bits; bytes = bits / 8;
    const char **c = bits == 256 ? P256 : P384;
    u8 t[48];
    hex(c[0], t, bytes); mod_init(&P, t, bytes);
    hex(c[1], t, bytes); mod_init(&N, t, bytes);
    hex(c[2], t, bytes); load(B, P.n, t, bytes); to(&P, B, B);
    memset(&G, 0, sizeof(G));
    hex(c[3], t, bytes); load(G.x, P.n, t, bytes); to(&P, G.x, G.x);
    hex(c[4], t, bytes); load(G.y, P.n, t, bytes); to(&P, G.y, G.y);
    memcpy(G.z, P.one, P.n * 4);
}
static void dbl(Pt *r, const Pt *p) {
    u32 d[12], g[12], b[12], a[12], t[12], u[12]; Pt o;
    mul(&P, d, p->z, p->z); mul(&P, g, p->y, p->y); mul(&P, b, p->x, g);
    sub_m(&P, t, p->x, d); add_m(&P, u, p->x, d); mul(&P, a, t, u); add_m(&P, t, a, a); add_m(&P, a, t, a);
    add_m(&P, b, b, b); add_m(&P, b, b, b);                                   /* 4 beta */
    mul(&P, o.x, a, a); add_m(&P, t, b, b); sub_m(&P, o.x, o.x, t);
    add_m(&P, t, p->y, p->z); mul(&P, o.z, t, t); sub_m(&P, o.z, o.z, g); sub_m(&P, o.z, o.z, d);
    sub_m(&P, t, b, o.x); mul(&P, o.y, a, t);
    mul(&P, g, g, g); add_m(&P, g, g, g); add_m(&P, g, g, g); add_m(&P, g, g, g); sub_m(&P, o.y, o.y, g);
    *r = o;
}
static void padd(Pt *r, const Pt *p, const Pt *q) {
    if (is0(p->z, P.n)) { *r = *q; return; }
    if (is0(q->z, P.n)) { *r = *p; return; }
    u32 z1[12], z2[12], u1[12], u2[12], s1[12], s2[12], h[12], rr[12], hh[12], hhh[12], v[12], t[12]; Pt o;
    mul(&P, z1, p->z, p->z); mul(&P, z2, q->z, q->z);
    mul(&P, u1, p->x, z2); mul(&P, u2, q->x, z1);
    mul(&P, s1, p->y, q->z); mul(&P, s1, s1, z2);
    mul(&P, s2, q->y, p->z); mul(&P, s2, s2, z1);
    sub_m(&P, h, u2, u1); sub_m(&P, rr, s2, s1);
    if (is0(h, P.n)) { if (is0(rr, P.n)) dbl(r, p); else memset(r, 0, sizeof(*r)); return; }
    mul(&P, hh, h, h); mul(&P, hhh, h, hh); mul(&P, v, u1, hh);
    mul(&P, o.x, rr, rr); sub_m(&P, o.x, o.x, hhh); sub_m(&P, o.x, o.x, v); sub_m(&P, o.x, o.x, v);
    sub_m(&P, t, v, o.x); mul(&P, o.y, rr, t); mul(&P, t, s1, hhh); sub_m(&P, o.y, o.y, t);
    mul(&P, o.z, p->z, q->z); mul(&P, o.z, o.z, h);
    *r = o;
}
static void smul(Pt *r, const u8 *k, const Pt *p) {
    Pt a; memset(&a, 0, sizeof(a));
    for (int i = 0; i < bytes * 8; i++) { dbl(&a, &a); if (k[i / 8] >> (7 - i % 8) & 1) padd(&a, &a, p); }
    *r = a;
}
static int point_in(Pt *p, const u8 *d) {        /* uncompressed, must lie on the curve */
    if (d[0] != 4) return 0;
    u32 l[12], r[12], t[12];
    memset(p, 0, sizeof(*p));
    load(p->x, P.n, d + 1, bytes); load(p->y, P.n, d + 1 + bytes, bytes);
    if (cmp(p->x, P.m, P.n) >= 0 || cmp(p->y, P.m, P.n) >= 0) return 0;
    to(&P, p->x, p->x); to(&P, p->y, p->y); memcpy(p->z, P.one, P.n * 4);
    mul(&P, l, p->y, p->y);
    mul(&P, r, p->x, p->x); mul(&P, r, r, p->x);
    add_m(&P, t, p->x, p->x); add_m(&P, t, t, p->x); sub_m(&P, r, r, t); add_m(&P, r, r, B);
    return !cmp(l, r, P.n);
}
static int affine(const Pt *p, u32 *x, u32 *y) {
    if (is0(p->z, P.n)) return 0;
    u32 zi[12], z2[12];
    invert(&P, zi, p->z); mul(&P, z2, zi, zi);
    mul(&P, x, p->x, z2); from(&P, x, x);
    if (y) { mul(&P, z2, z2, zi); mul(&P, y, p->y, z2); from(&P, y, y); }
    return 1;
}
int ec_mul(int bits, const u8 *k, const u8 *point, u8 *out) {
    curve(bits);
    Pt p = G, r; u32 x[12], y[12];
    if (point && !point_in(&p, point)) return 0;
    smul(&r, k, &p);
    if (!affine(&r, x, y)) return 0;
    out[0] = 4; store(x, out + 1, bytes); store(y, out + 1 + bytes, bytes);
    return 1;
}
static int der_int(const u8 **p, const u8 *end, u32 *out) {
    const u8 *q = *p;
    if (end - q < 2 || q[0] != 2 || q[1] > end - q - 2 || q[1] > bytes + 1) return 0;
    int n = q[1]; q += 2; *p = q + n;
    while (n && !*q) { q++; n--; }
    if (!n || n > bytes) return 0;
    load(out, N.n, q, n);
    return cmp(out, N.m, N.n) < 0;
}
int ecdsa_verify(int bits, const u8 *point, const u8 *hash, int hlen, const u8 *sig, int slen) {
    curve(bits);
    Pt q, a, b; u32 r[12], s[12], z[12], w[12], u[12], x[12];
    u8 k1[48], k2[48];
    if (!point_in(&q, point) || slen < 8 || sig[0] != 0x30) return 0;
    const u8 *end = sig + slen, *p = sig + 2;
    if (sig[1] != slen - 2 || !der_int(&p, end, r) || !der_int(&p, end, s)) return 0;
    load(z, N.n, hash, hlen > bytes ? bytes : hlen);
    if (cmp(z, N.m, N.n) >= 0) sub(z, z, N.m, N.n);
    to(&N, w, s); invert(&N, w, w);              /* w = s^-1, Montgomery form */
    mul(&N, u, z, w); store(u, k1, bytes);
    mul(&N, u, r, w); store(u, k2, bytes);
    smul(&a, k1, &G); smul(&b, k2, &q); padd(&a, &a, &b);
    if (!affine(&a, x, 0)) return 0;
    if (cmp(x, N.m, N.n) >= 0) sub(x, x, N.m, N.n);
    return !cmp(x, r, N.n);
}

/* ---------- RSA ---------- */
int rsa_verify(const u8 *n, int nlen, const u8 *e, int elen, int pss, int alg, const u8 *hash, const u8 *sig, int slen) {
    static Mod M;
    static u8 em[L * 4], x[L * 4];
    while (nlen && !*n) { n++; nlen--; }
    while (elen && !*e) { e++; elen--; }
    if (nlen < 256 || slen != nlen || elen < 1 || elen > 4 || !(n[0] & 0x80) || !mod_init(&M, n, nlen)) return 0;
    u32 s[L];
    load(s, M.n, sig, slen);
    if (cmp(s, M.m, M.n) >= 0) return 0;
    to(&M, s, s); power(&M, s, s, e, elen); from(&M, s, s);
    store(s, em, nlen);
    if (!pss) {                                  /* PKCS#1 v1.5 */
        int tl = 19 + alg, ps = nlen - 3 - tl;
        memset(x, 0xff, nlen); x[0] = 0; x[1] = 1; x[2 + ps] = 0;
        u8 *t = x + 3 + ps;
        static const u8 di[19] = { 0x30, 0, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0, 0x05, 0, 0x04, 0 };
        memcpy(t, di, 19); t[1] = 17 + alg; t[14] = alg == 32 ? 1 : alg == 48 ? 2 : 3; t[18] = alg;
        memcpy(t + 19, hash, alg);
        int diff = 0; for (int i = 0; i < nlen; i++) diff |= x[i] ^ em[i];
        return !diff;
    }
    int db = nlen - alg - 1;                     /* RSA-PSS, salt length = hash length */
    if (em[nlen - 1] != 0xbc || (em[0] & 0x80) || db < alg + 2) return 0;
    for (u32 c = 0, off = 0; off < (u32)db; c++, off += alg) {
        u8 ctr[4] = { c >> 24, c >> 16, c >> 8, c }, m[64]; Hash h;
        hash_init(&h, alg); hash_add(&h, em + db, alg); hash_add(&h, ctr, 4); hash_get(&h, m);
        for (int i = 0; i < alg && off + i < (u32)db; i++) em[off + i] ^= m[i];
    }
    em[0] &= 0x7f;
    int pad = db - alg - 1;
    for (int i = 0; i < pad; i++) if (em[i]) return 0;
    if (em[pad] != 1) return 0;
    u8 zero[8] = {0}, want[64]; Hash h;
    hash_init(&h, alg); hash_add(&h, zero, 8); hash_add(&h, hash, alg); hash_add(&h, em + pad + 1, alg); hash_get(&h, want);
    int diff = 0; for (int i = 0; i < alg; i++) diff |= want[i] ^ em[db + i];
    return !diff;
}
