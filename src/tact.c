/* TACT 7.4M ternary encoder-decoder – freestanding C port of Glimmer-X JS engine. */
#include "tact.h"
#include "os.h"

enum { V = 4096, D = 512, HD = 64, ENC_IT = 6, DEC_IT = 4, FFN = 1024, ACT_BITS = 8 };
enum { PAD = 0, BOS = 2, EOS = 3, MAXS = 320, MEMS = 2 * MAXS, MAXGEN = 192, BYTE0 = 8 };
#define SPACE "\xE2\x96\x81"              /* U+2581, how the vocabulary writes a space */

typedef struct { const int8_t *w; float scale; int rows, cols; } Mat;

static int ready, gen_prog, tools_n;           /* tools_n: encoded length of the function list */
static const char *piece[V];
static uint8_t plen[V];
static float *emb, *mem_enc, *enc_ng[ENC_IT][3], *enc_final, *dec_ng[DEC_IT][3], *dec_final;
static Mat enc_sq, enc_sk, enc_sv, enc_so, enc_f0, enc_f1;
static Mat dec_sq, dec_sk, dec_sv, dec_so, dec_cq, dec_ck, dec_cv, dec_co, dec_f0, dec_f1;
static float rope_freq[HD / 2];
static float *scratch;
static uint32_t scratch_n, scratch_cap;
static char tools_cache[2400];
static int tools_bound;
static void (*yield_fn)(void);      /* keeps the desktop alive during long maths */
static volatile int cancelled;
void tact_set_yield(void (*fn)(void)) { yield_fn = fn; }
void tact_cancel(void) { cancelled = 1; }
static void yield_(void) { if (yield_fn) yield_fn(); }

static float fsqrt_(float v) { if (v <= 0) return 0; float x = v; __asm__ volatile("fsqrt" : "+t"(x)); return x; }
static float exp_(float v) {
    if (v < -20.f) return 0; if (v > 20.f) v = 20.f;
    float out;
    __asm__ volatile("fldl2e\n\tfmulp\n\tfld %%st(0)\n\tfrndint\n\tfsubr %%st,%%st(1)\n\tfxch\n\tf2xm1\n\tfld1\n\tfaddp\n\tfscale\n\tfstp %%st(1)"
                     : "=t"(out) : "0"(v));
    return out;
}
static float cos_(float a) { float c, s; __asm__("fsincos" : "=t"(c), "=u"(s) : "0"(a)); return c; }
static float sin_(float a) { float c, s; __asm__("fsincos" : "=t"(c), "=u"(s) : "0"(a)); return s; }

static float *sbump(uint32_t n) {
    if (scratch_n + n > scratch_cap) return 0;
    float *p = scratch + scratch_n; scratch_n += n; return p;
}
static void sreset(void) { scratch_n = 0; }

static Mat read_mat(const uint8_t **p, int rows, int cols) {
    Mat m; float sc; memcpy(&sc, *p, 4); *p += 4;
    m.scale = sc; m.rows = rows; m.cols = cols;
    m.w = (const int8_t *)*p; *p += rows * cols;
    return m;
}

static int find_piece(const char *t, int len) {
    for (int i = 0; i < V; i++) {
        if (plen[i] != len) continue;
        int k = 0;
        while (k < len && piece[i][k] == t[k]) k++;
        if (k == len) return i;
    }
    return -1;
}

static int encode_text(const char *text, int *ids, int cap) {
    enum { TMAX = 3200 };
    static char b[TMAX];
    static short start[TMAX + 1], pair[TMAX];
    static uint8_t whole[TMAX];
    int len = 0, np = 0;
    /* a leading space piece, and every space written as U+2581 */
    for (const char *r = text; len < TMAX - 6; r++) {
        if (r == text || r[-1] == ' ') { memcpy(b + len, SPACE, 3); len += 3; }
        if (!*r) break;
        if (*r != ' ') b[len++] = *r;
    }
    /* one part per character; <q>, <tools> and the other symbols stay whole */
    for (int i = 0; i < len; np++) {
        int n = 1;
        while (i + n < len && (b[i + n] & 0xC0) == 0x80) n++;
        whole[np] = 0;
        for (int id = 4; id < BYTE0; id++) {
            int k = 0;
            while (k < plen[id] && i + k < len && b[i + k] == piece[id][k]) k++;
            if (plen[id] && k == plen[id]) { n = k; whole[np] = 1; break; }
        }
        start[np] = i; i += n;
    }
    start[np] = len;
#define JOIN(i) ((i) + 1 < np && !whole[i] && !whole[(i) + 1] ? find_piece(b + start[i], start[(i) + 2] - start[i]) : -1)
    for (int i = 0; i < np; i++) pair[i] = JOIN(i);
    for (;;) {                                  /* merge the pair with the lowest id, leftmost first */
        int best = -1;
        for (int i = 0; i + 1 < np; i++) if (pair[i] >= 0 && (best < 0 || pair[i] < pair[best])) best = i;
        if (best < 0) break;
        yield_(); if (cancelled) return 0;
        for (int i = best + 1; i < np; i++) { start[i] = start[i + 1]; whole[i] = whole[i + 1]; pair[i] = pair[i + 1]; }
        np--;
        if (best > 0) pair[best - 1] = JOIN(best - 1);
        pair[best] = JOIN(best);
    }
#undef JOIN
    int n = 0;
    for (int i = 0; i < np && n < cap; i++) {
        int l = start[i + 1] - start[i], id = find_piece(b + start[i], l);
        if (id >= 0) ids[n++] = id;
        else for (int k = 0; k < l && n < cap; k++) ids[n++] = BYTE0 + (uint8_t)b[start[i] + k];
    }
    return n;
}

static void quantise(const float *x, int ntok, int n, float *xi, float *back) {
    int q = (1 << (ACT_BITS - 1)) - 1;
    for (int t = 0; t < ntok; t++) {
        float m = 1e-5f;
        for (int j = 0; j < n; j++) { float a = x[t * n + j]; if (a < 0) a = -a; if (a > m) m = a; }
        float s = (float)q / m;
        for (int j = 0; j < n; j++) {
            float v = x[t * n + j] * s;
            int iv = __builtin_ia32_cvtss2si((__attribute__((vector_size(16))) float){ v, 0, 0, 0 }); /* half to even */
            if (iv > q) iv = q; if (iv < -q - 1) iv = -q - 1;
            xi[t * n + j] = (float)iv;
        }
        back[t] = 1.f / s;
    }
}

typedef int v4si __attribute__((vector_size(16)));
typedef short v8hi __attribute__((vector_size(16), may_alias, aligned(2)));
typedef char v16qi __attribute__((vector_size(16), may_alias, aligned(1)));

/* Weights and activations are small integers, so integer SIMD gives the exact same sums as
   float maths, many times faster (above all in QEMU without KVM). n is a multiple of 16. */
static void linear(const Mat *W, const float *xi, const float *back, int ntok, float *y) {
    int n = W->cols, m = W->rows;
    short x[FFN] __attribute__((aligned(16)));
    for (int t = 0; t < ntok; t++) {
        float f = W->scale * back[t];
        for (int j = 0; j < n; j++) x[j] = (short)xi[t * n + j];
        for (int o = 0; o < m; o++) {
            if (!(o & 63)) { yield_(); if (cancelled) return; }
            const int8_t *w = W->w + o * n;
            v4si a = { 0, 0, 0, 0 };
            for (int j = 0; j < n; j += 16) {
                v16qi b = *(const v16qi *)(w + j);
                v8hi lo = __builtin_ia32_psrawi128((v8hi)__builtin_ia32_punpcklbw128(b, b), 8);
                v8hi hi = __builtin_ia32_psrawi128((v8hi)__builtin_ia32_punpckhbw128(b, b), 8);
                a += __builtin_ia32_pmaddwd128(lo, *(const v8hi *)(x + j));
                a += __builtin_ia32_pmaddwd128(hi, *(const v8hi *)(x + j + 8));
            }
            y[t * m + o] = (float)(a[0] + a[1] + a[2] + a[3]) * f;
        }
    }
}

static void rmsnorm(const float *g, const float *x, int ntok, float *y) {
    for (int t = 0; t < ntok; t++) {
        float ss = 0;
        for (int j = 0; j < D; j++) ss += x[t * D + j] * x[t * D + j];
        float r = 1.f / fsqrt_(ss / D + 1e-6f);
        for (int j = 0; j < D; j++) y[t * D + j] = g[j] * x[t * D + j] * r;
    }
}

static void rotate(float *x, int ntok, int first) {
    for (int t = 0; t < ntok; t++)
        for (int h = 0; h < D; h += HD)
            for (int j = 0; j < HD; j += 2) {
                float a = (first + t) * rope_freq[j / 2], c = cos_(a), s = sin_(a);
                int i = t * D + h + j;
                float x1 = x[i], x2 = x[i + 1];
                x[i] = x1 * c - x2 * s;
                x[i + 1] = x1 * s + x2 * c;
            }
}

static void attend(const float *q, int ntok, const float *k, const float *v, int S, float *y) {
    float r = 1.f / fsqrt_((float)HD);
    for (int i = 0; i < ntok * D; i++) y[i] = 0;
    for (int t = 0; t < ntok; t++) {
        for (int h = 0; h < D; h += HD) {
            yield_(); if (cancelled) return;
            float top = -1e30f, p[MEMS];
            int n = S < MEMS ? S : MEMS;
            for (int s = 0; s < n; s++) {
                float a = 0;
                for (int j = 0; j < HD; j++) a += q[t * D + h + j] * k[s * D + h + j];
                p[s] = a * r;
                if (p[s] > top) top = p[s];
            }
            float sum = 0;
            for (int s = 0; s < n; s++) { p[s] = exp_(p[s] - top); sum += p[s]; }
            for (int s = 0; s < n; s++) {
                float w = p[s] / sum;
                for (int j = 0; j < HD; j++) y[t * D + h + j] += w * v[s * D + h + j];
            }
        }
    }
}

static void encode_ids(const int *ids, int S, float *out) {
    sreset();
    float *x = sbump(S * D);
    for (int s = 0; s < S; s++)
        for (int j = 0; j < D; j++) x[s * D + j] = emb[ids[s] * D + j];
    /* xi also holds the FFN activations (FFN wide), not only D */
    float *tmp = sbump(S * D), *xi = sbump(S * FFN), *back = sbump(S);
    float *q = sbump(S * D), *k = sbump(S * D), *v = sbump(S * D), *att = sbump(S * D);
    float *h = sbump(S * FFN);
    if (!h) return;
    for (int it = 0; it < ENC_IT; it++) {
        if (cancelled) return;
        gen_prog = 1 + it * 9 / ENC_IT;
        rmsnorm(enc_ng[it][0], x, S, tmp);
        quantise(tmp, S, D, xi, back);
        linear(&enc_sq, xi, back, S, q);
        linear(&enc_sk, xi, back, S, k);
        linear(&enc_sv, xi, back, S, v);
        rotate(q, S, 0); rotate(k, S, 0);
        attend(q, S, k, v, S, att);
        quantise(att, S, D, xi, back);
        linear(&enc_so, xi, back, S, tmp);
        for (int i = 0; i < S * D; i++) x[i] += tmp[i];
        rmsnorm(enc_ng[it][2], x, S, tmp);
        quantise(tmp, S, D, xi, back);
        linear(&enc_f0, xi, back, S, h);
        for (int i = 0; i < S * FFN; i++) if (h[i] < 0) h[i] = 0;
        quantise(h, S, FFN, xi, back);
        linear(&enc_f1, xi, back, S, tmp);
        for (int i = 0; i < S * D; i++) x[i] += tmp[i];
    }
    rmsnorm(enc_final, x, S, out);
}

static void decode_ids(const int *ids, int n, char *out, int cap) {
    int o = 0;
    for (int i = 0; i < n; i++) {
        int id = ids[i];
        if (id < 4) continue;
        if (id >= BYTE0 && id < BYTE0 + 256) { if (o < cap - 1) out[o++] = (char)(id - BYTE0); continue; }
        for (int k = 0; k < plen[id] && o < cap - 1; k++) {
            if (k + 2 < plen[id] && (uint8_t)piece[id][k] == 0xE2 && (uint8_t)piece[id][k + 1] == 0x96 && (uint8_t)piece[id][k + 2] == 0x81) {
                if (o) out[o++] = ' ';
                k += 2;
            } else out[o++] = piece[id][k];
        }
    }
    out[o] = 0;
}

const char *tact_load(const void *blob, uint32_t size, void *arena, uint32_t arena_size) {
    const uint8_t *b = blob;
    if (size < 16 || b[0] != 'T' || b[1] != 'A' || b[2] != 'C' || b[3] != '3')
        return "Need TAC3 tact.bin";
    uint32_t wsz, tsz;
    memcpy(&wsz, b + 4, 4); memcpy(&tsz, b + 8, 4);
    if (12 + wsz + tsz > size) return "Truncated tact.bin";
    const uint8_t *w = b + 12;
    const uint8_t *tok = b + 12 + wsz;

    if (tok[0] != 'T' || tok[1] != 'O' || tok[2] != 'K' || tok[3] != '1') return "Bad tok";
    uint32_t nv; memcpy(&nv, tok + 4, 4);
    if (nv != V) return "Bad vocab";
    const uint8_t *tp = tok + 8;
    for (int i = 0; i < V; i++) {
        uint8_t n = *tp++;
        piece[i] = (const char *)tp; plen[i] = n; tp += n;
    }

    uint32_t need = (V * D + MEMS * D) * 4 + 32 * 1024 * 1024;
    if (arena_size < need) return "TACT arena too small";
    uint8_t *ap = (uint8_t *)arena;
    emb = (float *)ap; ap += V * D * 4;
    mem_enc = (float *)ap; ap += MEMS * D * 4;
    scratch = (float *)ap;
    scratch_cap = (arena_size - (uint32_t)(ap - (uint8_t *)arena)) / 4;

    const uint8_t *p = w;
    memcpy(emb, p, V * D * 4); p += V * D * 4;
    enc_sq = read_mat(&p, D, D); enc_sk = read_mat(&p, D, D);
    enc_sv = read_mat(&p, D, D); enc_so = read_mat(&p, D, D);
    enc_f0 = read_mat(&p, FFN, D); enc_f1 = read_mat(&p, D, FFN);
    dec_sq = read_mat(&p, D, D); dec_sk = read_mat(&p, D, D);
    dec_sv = read_mat(&p, D, D); dec_so = read_mat(&p, D, D);
    dec_cq = read_mat(&p, D, D); dec_ck = read_mat(&p, D, D);
    dec_cv = read_mat(&p, D, D); dec_co = read_mat(&p, D, D);
    dec_f0 = read_mat(&p, FFN, D); dec_f1 = read_mat(&p, D, FFN);
    for (int i = 0; i < ENC_IT; i++)
        for (int j = 0; j < 3; j++) {
            enc_ng[i][j] = (float *)ap; memcpy(enc_ng[i][j], p, D * 4); p += D * 4; ap += D * 4;
        }
    enc_final = (float *)ap; memcpy(enc_final, p, D * 4); p += D * 4; ap += D * 4;
    for (int i = 0; i < DEC_IT; i++)
        for (int j = 0; j < 3; j++) {
            dec_ng[i][j] = (float *)ap; memcpy(dec_ng[i][j], p, D * 4); p += D * 4; ap += D * 4;
        }
    dec_final = (float *)ap; memcpy(dec_final, p, D * 4); p += D * 4; ap += D * 4;
    /* refresh scratch after norms consumed from arena */
    scratch = (float *)ap;
    scratch_cap = (arena_size - (uint32_t)(ap - (uint8_t *)arena)) / 4;

    for (int j = 0; j < HD / 2; j++) {
        float e = (float)(2 * j) / (float)HD;
        float x = -9.21034037198f * e;
        rope_freq[j] = exp_(x);
    }
    ready = 1; tools_bound = 0; gen_prog = 0; tools_n = 0;
    return 0;
}

int tact_ready(void) { return ready; }
int tact_progress(void) { return gen_prog; }

int tact_bind(const char *tools_text) {
    if (!ready) return -1;
    scopy(tools_cache, tools_text, sizeof(tools_cache));
    tools_bound = 1;
    tools_n = 0;                                /* encoded at the first request */
    return 0;
}

int tact_run(const char *request, char *out, int out_cap) {
    if (!ready || !tools_bound) { scopy(out, "[]", out_cap); return -1; }
    gen_prog = 1;
    cancelled = 0;
    static int ids[MAXS + 1];
    static float tools_mem[MAXS * D];
    if (!tools_n) {
        int n = encode_text(tools_cache, ids, MAXS + 1), skip = 0;
        if (n > 1 && plen[ids[0]] == 3 && (uint8_t)piece[ids[0]][0] == 0xE2) skip = 1;   /* lone space piece */
        n -= skip;
        if (n > MAXS) n = MAXS;
        if (n < 1 || cancelled) { scopy(out, "[]", out_cap); return -1; }
        encode_ids(ids + skip, n, tools_mem);
        if (cancelled) { scopy(out, "[]", out_cap); return -1; }
        tools_n = n;
    }
    char full[300];
    scopy(full, "<q>\n", sizeof(full));
    sadd(full, request, sizeof(full) - 1);
    sadd(full, "\n", sizeof(full));
    int n = encode_text(full, ids, MAXS);
    if (n < 1 || cancelled) { scopy(out, "[]", out_cap); return -1; }
    float *mem = mem_enc;
    encode_ids(ids, n, mem);
    if (cancelled) { scopy(out, "[]", out_cap); return -1; }
    memcpy(mem + n * D, tools_mem, tools_n * D * 4);
    int S = n + tools_n;
    gen_prog = 10;

    sreset();
    float *xi = sbump(S * D), *back = sbump(S), *ck = sbump(S * D), *cv = sbump(S * D), *tmp = sbump(S * D);
    if (!tmp) { scopy(out, "[]", out_cap); return -1; }
    quantise(mem, S, D, xi, back);
    linear(&dec_ck, xi, back, S, ck);
    linear(&dec_cv, xi, back, S, cv);

    float *keys[DEC_IT], *vals[DEC_IT];
    for (int i = 0; i < DEC_IT; i++) {
        keys[i] = sbump((MAXGEN + 1) * D);
        vals[i] = sbump((MAXGEN + 1) * D);
        if (!vals[i]) { scopy(out, "[]", out_cap); return -1; }
    }

    int out_ids[MAXGEN], outn = 0;
    int tok = BOS;
    float x[D], q[D], k[D], v[D], att[D], h[FFN], y[D];
    float qx[FFN], qb[1], qc[D];

    for (int t = 0; t <= MAXGEN; t++) {
        gen_prog = 10 + (t * 85) / (MAXGEN ? MAXGEN : 1);
        if (cancelled) break;
        for (int j = 0; j < D; j++) x[j] = emb[tok * D + j];
        for (int i = 0; i < DEC_IT; i++) {
            rmsnorm(dec_ng[i][0], x, 1, tmp);
            quantise(tmp, 1, D, qx, qb);
            linear(&dec_sq, qx, qb, 1, q);
            linear(&dec_sk, qx, qb, 1, k);
            rotate(q, 1, t); rotate(k, 1, t);
            for (int j = 0; j < D; j++) keys[i][t * D + j] = k[j];
            linear(&dec_sv, qx, qb, 1, v);
            for (int j = 0; j < D; j++) vals[i][t * D + j] = v[j];
            attend(q, 1, keys[i], vals[i], t + 1, att);
            quantise(att, 1, D, qx, qb);
            linear(&dec_so, qx, qb, 1, tmp);
            for (int j = 0; j < D; j++) x[j] += tmp[j];
            rmsnorm(dec_ng[i][1], x, 1, tmp);
            quantise(tmp, 1, D, qx, qb);
            linear(&dec_cq, qx, qb, 1, qc);
            attend(qc, 1, ck, cv, S, att);
            quantise(att, 1, D, qx, qb);
            linear(&dec_co, qx, qb, 1, tmp);
            for (int j = 0; j < D; j++) x[j] += tmp[j];
            rmsnorm(dec_ng[i][2], x, 1, tmp);
            quantise(tmp, 1, D, qx, qb);
            linear(&dec_f0, qx, qb, 1, h);
            for (int j = 0; j < FFN; j++) if (h[j] < 0) h[j] = 0;
            quantise(h, 1, FFN, qx, qb);
            linear(&dec_f1, qx, qb, 1, tmp);
            for (int j = 0; j < D; j++) x[j] += tmp[j];
        }
        rmsnorm(dec_final, x, 1, y);
        int best = 0; float top = -1e30f;
        for (int vi = 0; vi < V; vi++) {
            if (!(vi & 255)) yield_();
            float a = 0;
            for (int j = 0; j < D; j++) a += y[j] * emb[vi * D + j];
            if (a > top) { top = a; best = vi; }
        }
        if (best == EOS || t == MAXGEN) break;
        if (outn < MAXGEN) out_ids[outn++] = best;
        tok = best;
    }
    if (cancelled) { scopy(out, "[]", out_cap); return -1; }
    gen_prog = 100;
    decode_ids(out_ids, outn, out, out_cap);
    if (!out[0]) scopy(out, "[]", out_cap);
    return 0;
}
