#include "os.h"
#include "tls.h"

/* ---------- SHA-2 ---------- */
static const u64 K[80] = {
0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,0x3956c25bf348b538ULL,0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,
0xd807aa98a3030242ULL,0x12835b0145706fbeULL,0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,0xc19bf174cf692694ULL,
0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,
0x983e5152ee66dfabULL,0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,0x06ca6351e003826fULL,0x142929670a0e6e70ULL,
0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,0x53380d139d95b3dfULL,0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,
0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,0xd192e819d6ef5218ULL,0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,
0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,0x682e6ff3d6b2b8a3ULL,
0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,
0xca273eceea26619cULL,0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,0x113f9804bef90daeULL,0x1b710b35131c471bULL,
0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,0x431d67c49c100d4cULL,0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL };

void hash_init(Hash *h, int size) {
    static const u32 i256[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    static const u64 i384[8] = {0xcbbb9d5dc1059ed8ULL,0x629a292a367cd507ULL,0x9159015a3070dd17ULL,0x152fecd8f70e5939ULL,0x67332667ffc00b31ULL,0x8eb44a8768581511ULL,0xdb0c2e0d64f98fa7ULL,0x47b5481dbefa4fa4ULL};
    static const u64 i512[8] = {0x6a09e667f3bcc908ULL,0xbb67ae8584caa73bULL,0x3c6ef372fe94f82bULL,0xa54ff53a5f1d36f1ULL,0x510e527fade682d1ULL,0x9b05688c2b3e6c1fULL,0x1f83d9abfb41bd6bULL,0x5be0cd19137e2179ULL};
    memset(h, 0, sizeof(*h));
    h->size = size;
    if (size == 32) memcpy(h->h32, i256, 32); else memcpy(h->h, size == 48 ? i384 : i512, 64);
}
#define R32(x,n) ((x) >> (n) | (x) << (32 - (n)))
#define R64(x,n) ((x) >> (n) | (x) << (64 - (n)))
static void block(Hash *h, const u8 *p) {
    if (h->size == 32) {
        u32 w[64], v[8];
        for (int i = 0; i < 16; i++) w[i] = (u32)p[4*i] << 24 | p[4*i+1] << 16 | p[4*i+2] << 8 | p[4*i+3];
        for (int i = 16; i < 64; i++) w[i] = w[i-16] + (R32(w[i-15],7) ^ R32(w[i-15],18) ^ (w[i-15] >> 3)) + w[i-7] + (R32(w[i-2],17) ^ R32(w[i-2],19) ^ (w[i-2] >> 10));
        memcpy(v, h->h32, 32);
        for (int i = 0; i < 64; i++) {
            u32 t1 = v[7] + (R32(v[4],6) ^ R32(v[4],11) ^ R32(v[4],25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + (u32)(K[i] >> 32) + w[i];
            u32 t2 = (R32(v[0],2) ^ R32(v[0],13) ^ R32(v[0],22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            for (int j = 7; j; j--) v[j] = v[j-1];
            v[4] += t1; v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; i++) h->h32[i] += v[i];
    } else {
        u64 w[80], v[8];
        for (int i = 0; i < 16; i++) { w[i] = 0; for (int j = 0; j < 8; j++) w[i] = w[i] << 8 | p[8*i+j]; }
        for (int i = 16; i < 80; i++) w[i] = w[i-16] + (R64(w[i-15],1) ^ R64(w[i-15],8) ^ (w[i-15] >> 7)) + w[i-7] + (R64(w[i-2],19) ^ R64(w[i-2],61) ^ (w[i-2] >> 6));
        memcpy(v, h->h, 64);
        for (int i = 0; i < 80; i++) {
            u64 t1 = v[7] + (R64(v[4],14) ^ R64(v[4],18) ^ R64(v[4],41)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
            u64 t2 = (R64(v[0],28) ^ R64(v[0],34) ^ R64(v[0],39)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            for (int j = 7; j; j--) v[j] = v[j-1];
            v[4] += t1; v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; i++) h->h[i] += v[i];
    }
}
void hash_add(Hash *h, const void *d, int n) {
    const u8 *p = d;
    int bs = h->size == 32 ? 64 : 128, used = (int)h->len & (bs - 1);
    h->len += n;
    while (n--) { h->buf[used++] = *p++; if (used == bs) { block(h, h->buf); used = 0; } }
}
void hash_get(const Hash *src, u8 *out) {
    Hash h = *src;
    int bs = h.size == 32 ? 64 : 128;
    u64 bits = h.len * 8;
    u8 pad = 0x80, z = 0, l[8];
    hash_add(&h, &pad, 1);
    while (((int)h.len & (bs - 1)) != bs - bs / 8) hash_add(&h, &z, 1);   /* 64 or 128 bit length field */
    for (int i = 8; i < bs / 8; i++) hash_add(&h, &z, 1);
    for (int i = 0; i < 8; i++) l[i] = bits >> (56 - 8 * i);
    hash_add(&h, l, 8);
    for (int i = 0; i < h.size; i++) out[i] = h.size == 32 ? h.h32[i/4] >> (24 - 8 * (i % 4)) : (u8)(h.h[i/8] >> (56 - 8 * (i % 8)));
}
void hmac(int alg, const u8 *key, int klen, const u8 *a, int alen, const u8 *b, int blen, u8 *out) {
    int bs = alg == 32 ? 64 : 128;
    u8 k[128], ih[64];
    Hash h;
    memset(k, 0, sizeof(k));
    if (klen > bs) { hash_init(&h, alg); hash_add(&h, key, klen); hash_get(&h, k); } else memcpy(k, key, klen);
    for (int i = 0; i < bs; i++) k[i] ^= 0x36;
    hash_init(&h, alg); hash_add(&h, k, bs); hash_add(&h, a, alen); hash_add(&h, b, blen); hash_get(&h, ih);
    for (int i = 0; i < bs; i++) k[i] ^= 0x36 ^ 0x5c;
    hash_init(&h, alg); hash_add(&h, k, bs); hash_add(&h, ih, alg); hash_get(&h, out);
}

/* ---------- AES (encrypt only) and GCM ---------- */
static u8 sbox[256], rk[240];
static int rounds;
static u8 xt(u8 a) { return a << 1 ^ (a & 0x80 ? 0x1b : 0); }
static void aes_key(const u8 *key, int klen) {
    if (!sbox[0]) {                              /* build the S-box from GF(2^8) inverses */
        u8 p = 1, q = 1;
        do {
            p ^= xt(p);
            q ^= q << 1; q ^= q << 2; q ^= q << 4; if (q & 0x80) q ^= 0x09;
            sbox[p] = q ^ (u8)(q << 1 | q >> 7) ^ (u8)(q << 2 | q >> 6) ^ (u8)(q << 3 | q >> 5) ^ (u8)(q << 4 | q >> 4) ^ 0x63;
        } while (p != 1);
        sbox[0] = 0x63;
    }
    int nk = klen / 4;
    rounds = nk + 6;
    memcpy(rk, key, klen);
    u8 rc = 1;
    for (int i = nk; i < 4 * (rounds + 1); i++) {
        u8 t[4]; memcpy(t, rk + 4 * (i - 1), 4);
        if (i % nk == 0) { u8 a = t[0]; t[0] = sbox[t[1]] ^ rc; t[1] = sbox[t[2]]; t[2] = sbox[t[3]]; t[3] = sbox[a]; rc = xt(rc); }
        else if (nk > 6 && i % nk == 4) for (int j = 0; j < 4; j++) t[j] = sbox[t[j]];
        for (int j = 0; j < 4; j++) rk[4 * i + j] = rk[4 * (i - nk) + j] ^ t[j];
    }
}
static void aes_enc(const u8 *in, u8 *out) {
    u8 s[16], t[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ rk[i];
    for (int r = 1; r <= rounds; r++) {
        for (int i = 0; i < 16; i++) t[i] = sbox[s[(i + 4 * (i % 4)) % 16]];
        if (r < rounds) for (int c = 0; c < 16; c += 4) {
            u8 a = t[c], b = t[c+1], d = t[c+2], e = t[c+3], x = a ^ b ^ d ^ e;
            t[c] ^= x ^ xt(a ^ b); t[c+1] ^= x ^ xt(b ^ d); t[c+2] ^= x ^ xt(d ^ e); t[c+3] ^= x ^ xt(e ^ a);
        }
        for (int i = 0; i < 16; i++) s[i] = t[i] ^ rk[16 * r + i];
    }
    memcpy(out, s, 16);
}
void aes_set_key(const u8 *key, int klen) { aes_key(key, klen); }
void aes_encrypt(const u8 *in, u8 *out) { aes_enc(in, out); }
static u8 gmul(u8 a, u8 b) { u8 r = 0; while (b) { if (b & 1) r ^= a; a = xt(a); b >>= 1; } return r; }
void aes_decrypt(const u8 *in, u8 *out) {
    static u8 inv[256];
    u8 s[16], t[16];
    for (int i = 0; i < 256; i++) inv[sbox[i]] = i;
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ rk[16 * rounds + i];
    for (int r = rounds - 1; r >= 0; r--) {
        for (int i = 0; i < 16; i++) t[(i + 4 * (i % 4)) % 16] = inv[s[i]];
        for (int i = 0; i < 16; i++) t[i] ^= rk[16 * r + i];
        if (r) for (int c = 0; c < 16; c += 4) {
            u8 a = t[c], b = t[c+1], d = t[c+2], e = t[c+3];
            t[c] = gmul(a,14) ^ gmul(b,11) ^ gmul(d,13) ^ gmul(e,9);   t[c+1] = gmul(a,9) ^ gmul(b,14) ^ gmul(d,11) ^ gmul(e,13);
            t[c+2] = gmul(a,13) ^ gmul(b,9) ^ gmul(d,14) ^ gmul(e,11); t[c+3] = gmul(a,11) ^ gmul(b,13) ^ gmul(d,9) ^ gmul(e,14);
        }
        memcpy(s, t, 16);
    }
    memcpy(out, s, 16);
}
static u64 be64(const u8 *p) { u64 v = 0; for (int i = 0; i < 8; i++) v = v << 8 | p[i]; return v; }
static void ghash(u64 *y, const u64 *h, const u8 *d, int n) {
    while (n > 0) {
        u8 b[16] = {0};
        memcpy(b, d, n < 16 ? n : 16);
        u64 xh = y[0] ^ be64(b), xl = y[1] ^ be64(b + 8), zh = 0, zl = 0, vh = h[0], vl = h[1];
        for (int i = 0; i < 128; i++) {
            if ((i < 64 ? xh >> (63 - i) : xl >> (127 - i)) & 1) { zh ^= vh; zl ^= vl; }
            u64 c = vl & 1;
            vl = vl >> 1 | vh << 63; vh >>= 1; if (c) vh ^= 0xe100000000000000ULL;
        }
        y[0] = zh; y[1] = zl; d += 16; n -= 16;
    }
}
static void gcm(const u8 *key, int klen, const u8 *nonce, const u8 *aad, int alen, u8 *d, int n, u8 *tag, int enc) {
    u8 H[16] = {0}, ctr[16] = {0}, ks[16], len[16] = {0};
    aes_key(key, klen);
    aes_enc(H, H);
    u64 h[2] = { be64(H), be64(H + 8) }, y[2] = {0, 0};
    ghash(y, h, aad, alen);
    if (!enc) ghash(y, h, d, n);
    memcpy(ctr, nonce, 12);
    for (int off = 0, c = 2; off < n; off += 16, c++) {
        ctr[12] = c >> 24; ctr[13] = c >> 16; ctr[14] = c >> 8; ctr[15] = c;
        aes_enc(ctr, ks);
        for (int i = 0; i < 16 && off + i < n; i++) d[off + i] ^= ks[i];
    }
    if (enc) ghash(y, h, d, n);
    for (int i = 0; i < 8; i++) { len[i] = ((u64)alen * 8) >> (56 - 8 * i); len[8 + i] = ((u64)n * 8) >> (56 - 8 * i); }
    ghash(y, h, len, 16);
    ctr[12] = ctr[13] = ctr[14] = 0; ctr[15] = 1;
    aes_enc(ctr, ks);
    for (int i = 0; i < 16; i++) tag[i] = ks[i] ^ (u8)(y[i / 8] >> (56 - 8 * (i % 8)));
}

/* ---------- ChaCha20-Poly1305 ---------- */
static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
#define QR(a,b,c,d) a += b; d ^= a; d = d << 16 | d >> 16; c += d; b ^= c; b = b << 12 | b >> 20; a += b; d ^= a; d = d << 8 | d >> 24; c += d; b ^= c; b = b << 7 | b >> 25;
static void chacha(const u8 *key, const u8 *nonce, u32 counter, u8 *out) {
    u32 s[16] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 }, x[16];
    for (int i = 0; i < 8; i++) s[4 + i] = le32(key + 4 * i);
    s[12] = counter;
    for (int i = 0; i < 3; i++) s[13 + i] = le32(nonce + 4 * i);
    memcpy(x, s, 64);
    for (int i = 0; i < 10; i++) {
        QR(x[0],x[4],x[8],x[12]) QR(x[1],x[5],x[9],x[13]) QR(x[2],x[6],x[10],x[14]) QR(x[3],x[7],x[11],x[15])
        QR(x[0],x[5],x[10],x[15]) QR(x[1],x[6],x[11],x[12]) QR(x[2],x[7],x[8],x[13]) QR(x[3],x[4],x[9],x[14])
    }
    for (int i = 0; i < 64; i++) out[i] = (x[i / 4] + s[i / 4]) >> (8 * (i % 4));
}
typedef struct { u32 r[5], h[5]; } Poly;
/* every input is zero padded to 16 bytes, as the AEAD construction requires */
static void poly_add(Poly *p, const u8 *d, int n) {
    for (; n > 0; d += 16, n -= 16) {
        u8 b[16] = {0};
        memcpy(b, d, n < 16 ? n : 16);
        u32 *h = p->h, *r = p->r;
        h[0] += le32(b) & 0x3ffffff; h[1] += (le32(b + 3) >> 2) & 0x3ffffff; h[2] += (le32(b + 6) >> 4) & 0x3ffffff;
        h[3] += (le32(b + 9) >> 6) & 0x3ffffff; h[4] += (le32(b + 12) >> 8) | (1 << 24);
        u64 t[5], c = 0;
        for (int i = 0; i < 5; i++) { t[i] = 0; for (int j = 0; j < 5; j++) t[i] += (u64)h[j] * (j <= i ? r[i - j] : 5 * r[5 + i - j]); }
        for (int i = 0; i < 5; i++) { t[i] += c; h[i] = t[i] & 0x3ffffff; c = t[i] >> 26; }
        h[0] += (u32)c * 5; h[1] += h[0] >> 26; h[0] &= 0x3ffffff;
    }
}
static void poly_tag(Poly *p, const u8 *s, u8 *tag) {
    u32 *h = p->h, g[5], c = 0;
    for (int i = 1; i < 5; i++) { h[i] += c; c = h[i] >> 26; h[i] &= 0x3ffffff; }
    h[0] += c * 5; c = h[0] >> 26; h[0] &= 0x3ffffff; h[1] += c;
    c = 5; for (int i = 0; i < 5; i++) { g[i] = h[i] + c; c = g[i] >> 26; g[i] &= 0x3ffffff; }
    if (c) memcpy(h, g, sizeof(g));              /* h >= 2^130-5 */
    u32 w[4] = { h[0] | h[1] << 26, h[1] >> 6 | h[2] << 20, h[2] >> 12 | h[3] << 14, h[3] >> 18 | h[4] << 8 };
    u64 f = 0;
    for (int i = 0; i < 4; i++) { f += (u64)w[i] + le32(s + 4 * i); for (int j = 0; j < 4; j++) tag[4 * i + j] = f >> (8 * j); f >>= 32; }
}
static void chapoly(const u8 *key, const u8 *nonce, const u8 *aad, int alen, u8 *d, int n, u8 *tag, int enc) {
    u8 ks[64], len[16] = {0};
    chacha(key, nonce, 0, ks);
    Poly p; memset(&p, 0, sizeof(p));
    p.r[0] = le32(ks) & 0x3ffffff; p.r[1] = (le32(ks + 3) >> 2) & 0x3ffff03; p.r[2] = (le32(ks + 6) >> 4) & 0x3ffc0ff;
    p.r[3] = (le32(ks + 9) >> 6) & 0x3f03fff; p.r[4] = (le32(ks + 12) >> 8) & 0x00fffff;
    u8 s[16]; memcpy(s, ks + 16, 16);
    poly_add(&p, aad, alen);
    if (!enc) poly_add(&p, d, n);
    for (int off = 0, c = 1; off < n; off += 64, c++) {
        chacha(key, nonce, c, ks);
        for (int i = 0; i < 64 && off + i < n; i++) d[off + i] ^= ks[i];
    }
    if (enc) poly_add(&p, d, n);
    for (int i = 0; i < 4; i++) { len[i] = (u32)alen >> (8 * i); len[8 + i] = (u32)n >> (8 * i); }
    poly_add(&p, len, 16);
    poly_tag(&p, s, tag);
}
void aead_seal(int kind, const u8 *key, int klen, const u8 *nonce, const u8 *aad, int alen, u8 *d, int n, u8 *tag) {
    if (kind) chapoly(key, nonce, aad, alen, d, n, tag, 1); else gcm(key, klen, nonce, aad, alen, d, n, tag, 1);
}
int aead_open(int kind, const u8 *key, int klen, const u8 *nonce, const u8 *aad, int alen, u8 *d, int n, const u8 *tag) {
    u8 t[16], diff = 0;
    if (kind) chapoly(key, nonce, aad, alen, d, n, t, 0); else gcm(key, klen, nonce, aad, alen, d, n, t, 0);
    for (int i = 0; i < 16; i++) diff |= t[i] ^ tag[i];
    return !diff;
}

/* ---------- random numbers ---------- */
static u8 pool[32];
static u32 stir[8], nstir, counter;
void rng_stir(u32 v) { u32 i = nstir++ % 8; stir[i] = (stir[i] << 7 | stir[i] >> 25) ^ v; }
#ifdef HOST_TEST
static u32 tsc(void) { return counter * 2654435761u; }
static int rdrand(u32 *v) { (void)v; return 0; }
#else
static u32 tsc(void) { u32 a, d; __asm__ volatile("rdtsc" : "=a"(a), "=d"(d)); return a; }
static int rdrand(u32 *v) {
    static int has = -1;
    if (has < 0) { u32 a = 1, b, c, d; __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d)); has = c >> 30 & 1; }
    u8 ok = 0;
    for (int i = 0; has && !ok && i < 10; i++) __asm__ volatile("rdrand %0; setc %1" : "=r"(*v), "=qm"(ok));
    return ok;
}
#endif
static void reseed(void) {
    Hash h; u32 v[20]; DateTime t;
    rtc_read(&t);
    for (int i = 0; i < 8; i++) { v[i] = 0; rdrand(&v[i]); v[8 + i] = stir[i]; }
    v[16] = tsc(); v[17] = ticks; v[18] = ++counter; v[19] = t.sec + 60 * t.min + 3600 * t.hour;
    hash_init(&h, 32); hash_add(&h, pool, 32); hash_add(&h, v, sizeof(v)); hash_add(&h, &t, sizeof(t)); hash_get(&h, pool);
}
void rng_init(void) {                            /* timing jitter, for CPUs without RDRAND */
    for (int i = 0; i < 4096; i++) { rng_stir(tsc()); for (volatile int k = tsc() & 63; k > 0; k--); }
    reseed();
}
void rng_bytes(u8 *out, int n) {
    reseed();
    for (u32 block_no = 0; n > 0; block_no++, out += 32, n -= 32) {
        u8 r[32]; Hash h;
        hash_init(&h, 32); hash_add(&h, "out", 3); hash_add(&h, pool, 32); hash_add(&h, &block_no, 4); hash_get(&h, r);
        memcpy(out, r, n < 32 ? n : 32);
    }
}
