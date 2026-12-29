/* Needle v1 engine. Blob: "NDL1", u32 length, safetensors file, vocab.txt (piece TAB score per line).
   Math follows the needle-rs reference; tools/needletest.py compares the two token by token. */
#include "needle.h"
#include "os.h"

#define D 512
#define HD 64
#define H 8
#define KH 4
#define KD (KH * HD)
#define V 8192
#define ENC 1024
#define DEC 512
#define MAXL 16
#define CHUNK 48   /* larger encoder slice per step */
typedef float v4f __attribute__((vector_size(16), aligned(4), may_alias));
typedef int v4i __attribute__((vector_size(16)));

typedef struct { const uint8_t *w; const float *s; int in, out; } Mat;
typedef struct { Mat q, k, v, o; float qn[HD], kn[HD], gate, norm[D]; } Attn;
static Attn *enc, *self, *cross;
static float *emb, *encf, *decf, *x, *qs, *ks, *vs, *ck[MAXL], *cv[MAXL], *dk[MAXL], *dv[MAXL], *cs, *sn;
static int nenc, ndec, maxdec;

/* ---------- arena and safetensors ---------- */
static uint8_t *ar, *ar_end;
static int oom;
static void *grab(uint32_t n) {
    n = (n + 15) & ~15u;
    if ((uint32_t)(ar_end - ar) < n) { oom = 1; return 0; }
    void *p = ar; ar += n; memset(p, 0, n); return p;
}
static const char *hdr, *bad;
static uint32_t hlen, dlen;
static const uint8_t *data;
static const char *find(const char *p, const char *end, const char *pat) {
    int n = strlen(pat);
    for (; p + n <= end; p++) if (*p == *pat && !strncmp(p, pat, n)) return p + n;
    return 0;
}
static uint32_t uint_at(const char **p, const char *end) {
    while (*p < end && (**p < '0' || **p > '9')) (*p)++;
    uint32_t v = 0;
    while (*p < end && **p >= '0' && **p <= '9') v = v * 10 + *(*p)++ - '0';
    return v;
}
/* finds a tensor; checks element type and byte size */
static const uint8_t *tensor(const char *name, int count, char *type) {
    char pat[80] = "\""; sadd(pat, name, 80); sadd(pat, "\":", 80);
    const char *p = find(hdr, hdr + hlen, pat), *end = p ? find(p, hdr + hlen, "}") : 0;
    if (!end) { bad = "A tensor is missing from the model"; return 0; }
    const char *t = find(p, end, "\"dtype\""), *o = find(p, end, "\"data_offsets\"");
    if (!t || !o) { bad = "Bad model header"; return 0; }
    while (t < end && *t != '"') t++;
    t++;
    *type = t[0] == 'I' && t[1] == '4' ? '4' : t[0] == 'B' ? 'B' : t[0] == 'F' && t[1] == '3' ? 'F' : 0;
    uint32_t a = uint_at(&o, end), b = uint_at(&o, end);
    uint32_t want = *type == '4' ? count / 2 : *type == 'B' ? count * 2 : count * 4;
    if (!*type || b > dlen || a > b || b - a != want) { bad = "A tensor has the wrong size or type"; return 0; }
    return data + a;
}
static void floats(const char *name, float *out, int count) {
    char t; const uint8_t *p = tensor(name, count, &t);
    if (!p || t == '4') { if (!bad) bad = "Unexpected tensor type"; return; }
    if (t == 'F') memcpy(out, p, count * 4);
    else for (int i = 0; i < count; i++) { union { uint32_t u; float f; } c; c.u = (uint32_t)(p[2 * i] | p[2 * i + 1] << 8) << 16; out[i] = c.f; }
}
static void matrix(Mat *m, const char *base, const char *leaf, int in, int out) {
    char n[64], t; scopy(n, base, 64); sadd(n, leaf, 64);
    m->in = in; m->out = out; m->w = tensor(n, in * out, &t);
    if (m->w && t != '4') bad = "Model weights must be INT4";
    sadd(n, ".scale", 64);
    m->s = (const float *)tensor(n, in / 32 * out, &t);
    if (m->s && t != 'F') bad = "Weight scales must be F32";
}
static void attention(Attn *a, const char *base, const char *gate, const char *norm) {
    char n[64];
    matrix(&a->q, base, ".wq", D, D); matrix(&a->k, base, ".wk", D, KD);
    matrix(&a->v, base, ".wv", D, KD); matrix(&a->o, base, ".wo", D, D);
    scopy(n, base, 64); sadd(n, ".q_norm", 64); floats(n, a->qn, HD);
    scopy(n, base, 64); sadd(n, ".k_norm", 64); floats(n, a->kn, HD);
    floats(gate, &a->gate, 1); floats(norm, a->norm, D);
}

/* ---------- math ---------- */
static float fsqrt_(float v) { return __builtin_sqrtf(v); }
static float exp_(float v) {                      /* e^v */
    if (v < -80) return 0;
    if (v > 80) v = 80;
    float y = v * 1.44269504f; int i = (int)y - (y < 0); float f = (y - i) * 0.69314718f;
    union { uint32_t u; float f; } p; p.u = (uint32_t)(i + 127) << 23;
    return p.f * (1 + f * (1 + f * (.5f + f * (1.f / 6 + f * (1.f / 24 + f * (1.f / 120 + f * (1.f / 720 + f / 5040)))))));
}
static float sigmoid(float v) { return 1 / (1 + exp_(-v)); }
static float dot(const float *a, const float *b, int n) {
    v4f s = { 0 };
    for (int i = 0; i < n; i += 4) s += *(const v4f *)(a + i) * *(const v4f *)(b + i);
    return s[0] + s[1] + s[2] + s[3];
}
static void norm(float *out, const float *in, const float *g, int n) {
    float inv = 1 / fsqrt_(dot(in, in, n) / n + 1e-6f);
    for (int i = 0; i < n; i++) out[i] = (1 + g[i]) * in[i] * inv;
}
/* y = W * in. W is INT4, two inputs per byte, one scale per 32 inputs. The inner loop is integer SSE2 (much
   faster than float, above all in an emulator): inputs are rounded to 16 bits, then 8 outputs at a time. */
typedef char v16c __attribute__((vector_size(16)));
typedef short v8s __attribute__((vector_size(16)));
typedef char v16cu __attribute__((vector_size(16), aligned(1), may_alias));
static void matvec(const Mat *m, const float *in, float *y) {
    const v16c zc = { 0 };
    int out = m->out;
    float max = 0;
    for (int i = 0; i < m->in; i++) { float v = in[i] < 0 ? -in[i] : in[i]; if (v > max) max = v; }
    float up = max > 0 ? 32767 / max : 0, down = max / 32767;
    memset(y, 0, out * 4);
    for (int g = 0; g < m->in / 32; g++) {
        v8s ab[16];                                  /* input pair p, repeated 4 times */
        for (int p = 0; p < 16; p++) {
            short u = (short)(in[32 * g + 2 * p] * up), v = (short)(in[32 * g + 2 * p + 1] * up);
            ab[p] = (v8s){ u, v, u, v, u, v, u, v };
        }
        const float *s = m->s + g * out;
        v4f d = { down, down, down, down };
        for (int o = 0; o < out; o += 16) {
            const uint8_t *w = m->w + 16 * g * out + o;
            v4i r0 = { 0 }, r1 = { 0 }, r2 = { 0 }, r3 = { 0 };
            for (int p = 0; p < 16; p++, w += out) {
                v16c c = *(const v16cu *)w;
                v8s l = (v8s)__builtin_ia32_punpcklbw128(zc, c), h = (v8s)__builtin_ia32_punpckhbw128(zc, c);
                v8s ll = (l << 4) >> 12, lh = l >> 12, hl = (h << 4) >> 12, hh = h >> 12;
                r0 += __builtin_ia32_pmaddwd128(__builtin_ia32_punpcklwd128(ll, lh), ab[p]);
                r1 += __builtin_ia32_pmaddwd128(__builtin_ia32_punpckhwd128(ll, lh), ab[p]);
                r2 += __builtin_ia32_pmaddwd128(__builtin_ia32_punpcklwd128(hl, hh), ab[p]);
                r3 += __builtin_ia32_pmaddwd128(__builtin_ia32_punpckhwd128(hl, hh), ab[p]);
            }
            *(v4f *)(y + o) += __builtin_ia32_cvtdq2ps(r0) * d * *(const v4f *)(s + o);
            *(v4f *)(y + o + 4) += __builtin_ia32_cvtdq2ps(r1) * d * *(const v4f *)(s + o + 4);
            *(v4f *)(y + o + 8) += __builtin_ia32_cvtdq2ps(r2) * d * *(const v4f *)(s + o + 8);
            *(v4f *)(y + o + 12) += __builtin_ia32_cvtdq2ps(r3) * d * *(const v4f *)(s + o + 12);
        }
    }
}
static void rope(float *v, int heads, int pos) {
    const float *c = cs + pos * 32, *s = sn + pos * 32;
    for (int h = 0; h < heads; h++, v += HD)
        for (int i = 0; i < 32; i++) { float a = v[i], b = v[i + 32]; v[i] = a * c[i] - b * s[i]; v[i + 32] = b * c[i] + a * s[i]; }
}
/* query, key and value of one position; pos < 0 means no rotation */
static void project(const Attn *a, const float *in, float *q, float *k, float *v, int pos) {
    float t[D];
    if (q) { matvec(&a->q, in, t); for (int h = 0; h < H; h++) norm(q + h * HD, t + h * HD, a->qn, HD); if (pos >= 0) rope(q, H, pos); }
    if (k) { matvec(&a->k, in, t); for (int h = 0; h < KH; h++) norm(k + h * HD, t + h * HD, a->kn, HD); if (pos >= 0) rope(k, KH, pos); matvec(&a->v, in, v); }
}
/* y += gate * attention(q over n cached keys) */
static void attend(const Attn *a, const float *q, const float *k, const float *v, int n, float *y) {
    static float score[ENC];
    float head[D], out[D];
    memset(head, 0, sizeof(head));
    for (int h = 0; h < H; h++) {
        int kh = h / 2;
        float max = -1e30f, sum = 0;
        for (int t = 0; t < n; t++) { score[t] = dot(q + h * HD, k + t * KD + kh * HD, HD) * 0.125f; if (score[t] > max) max = score[t]; }
        for (int t = 0; t < n; t++) { score[t] = exp_(score[t] - max); sum += score[t]; }
        for (int t = 0; t < n; t++) {
            float w = score[t] / sum; v4f ww = { w, w, w, w };
            for (int i = 0; i < HD; i += 4) *(v4f *)(head + h * HD + i) += ww * *(const v4f *)(v + t * KD + kh * HD + i);
        }
    }
    matvec(&a->o, head, out);
    float g = sigmoid(a->gate);
    for (int i = 0; i < D; i++) y[i] += g * out[i];
}

/* ---------- tokenizer ---------- */
static const char *piece[V];
static uint16_t plen[V], slot[2 * V];
static float *score_of;
static uint32_t hash(const char *s, int n) { uint32_t h = 2166136261u; while (n--) h = (h ^ (uint8_t)*s++) * 16777619u; return h % (2 * V); }
static int lookup(const char *s, int n) {
    for (uint32_t h = hash(s, n); slot[h]; h = (h + 1) % (2 * V)) {
        int id = slot[h] - 1;
        if (plen[id] == n && !strncmp(piece[id], s, n)) return id;
    }
    return -1;
}
static float number(const char *p, const char *end) {
    float v = 0, sc = 1; int neg = p < end && *p == '-', dot_ = 0, e = 0, es = 1;
    for (p += neg; p < end && ((*p >= '0' && *p <= '9') || *p == '.'); p++) {
        if (*p == '.') dot_ = 1; else { v = v * 10 + *p - '0'; if (dot_) sc *= 10; }
    }
    if (p < end && (*p | 32) == 'e') { p++; if (p < end && (*p == '-' || *p == '+')) es = *p++ == '-' ? -1 : 1; while (p < end && *p >= '0' && *p <= '9') e = e * 10 + *p++ - '0'; }
    for (; e; e--) if (es < 0) sc *= 10; else v *= 10;
    return neg ? -v / sc : v / sc;
}
static const char *load_vocab(const char *p, const char *end) {
    int n = 0;
    for (; p < end && n < V; n++) {
        const char *s = p, *tab = 0;
        while (p < end && *p != '\n') { if (*p == '\t') tab = p; p++; }
        if (!tab) return "Bad vocabulary";
        piece[n] = s; plen[n] = tab - s; score_of[n] = number(tab + 1, p);
        uint32_t h = hash(s, plen[n]);
        while (slot[h]) h = (h + 1) % (2 * V);
        slot[h] = n + 1; p++;
    }
    return n == V ? 0 : "Bad vocabulary";
}
#define TEXT 12000
static char norm_s[TEXT];
static int ts[TEXT], tl[TEXT], ti[TEXT];          /* start, length (0 = byte fallback), id */
static int usp(char *d) { d[0] = (char)0xE2; d[1] = (char)0x96; d[2] = (char)0x81; return 3; }
static int blank(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
int needle_encode(const char *s, int *out, int cap) {
    while (blank(*s)) s++;
    if (!*s) return 0;
    int e = strlen(s); while (blank(s[e - 1])) e--;
    int m = usp(norm_s), prev = 0;
    for (int i = 0; i < e && m < TEXT - 4; i++) {
        if (blank(s[i])) { if (!prev) m += usp(norm_s + m); prev = 1; }
        else { norm_s[m++] = s[i]; prev = 0; }
    }
    int n = 0;
    for (int i = 0; i < m; ) {
        int c = 1; while (i + c < m && (norm_s[i + c] & 0xC0) == 0x80) c++;
        int id = lookup(norm_s + i, c);
        if (id >= 0) { ts[n] = i; tl[n] = c; ti[n++] = id; }
        else for (int b = 0; b < c && n < TEXT; b++) {
            char f[6] = "<0x00>"; uint8_t v = norm_s[i + b];
            f[3] = "0123456789ABCDEF"[v >> 4]; f[4] = "0123456789ABCDEF"[v & 15];
            int x_ = lookup(f, 6); ts[n] = i + b; tl[n] = 0; ti[n++] = x_ < 0 ? 3 : x_;
        }
        i += c;
    }
    for (;;) {                                     /* merge the best scoring pair until none is left */
        float best = -1e30f; int bi = -1, bid = 0;
        for (int i = 0; i + 1 < n; i++) {
            if (!tl[i] || !tl[i + 1]) continue;
            int id = lookup(norm_s + ts[i], tl[i] + tl[i + 1]);
            if (id >= 0 && score_of[id] > best) { best = score_of[id]; bi = i; bid = id; }
        }
        if (bi < 0) break;
        tl[bi] += tl[bi + 1]; ti[bi] = bid; n--;
        for (int i = bi + 1; i < n; i++) { ts[i] = ts[i + 1]; tl[i] = tl[i + 1]; ti[i] = ti[i + 1]; }
    }
    if (n > cap) n = cap;
    memcpy(out, ti, n * 4);
    return n;
}

/* ---------- loading ---------- */
static int ready;
const char *needle_load(const void *blob, uint32_t size, void *arena, uint32_t arena_size) {
    const uint8_t *b = blob;
    ready = 0; bad = 0; oom = 0; ar = arena; ar_end = ar + arena_size;
    memset(slot, 0, sizeof(slot));
    if (size < 16 || strncmp((const char *)b, "NDL1", 4)) return "Not a Needle model file";
    uint32_t stl; memcpy(&stl, b + 4, 4);
    if (stl > size - 8 || stl < 8) return "Model file is cut short";
    memcpy(&hlen, b + 8, 4);
    if (hlen > stl - 8) return "Bad model header";
    hdr = (const char *)b + 16; data = b + 16 + hlen; dlen = stl - 8 - hlen;
    for (nenc = 0; nenc < MAXL; nenc++) { char n[40] = "\"encoder."; saddn(n, nenc, 40); sadd(n, ".norm\"", 40); if (!find(hdr, hdr + hlen, n)) break; }
    for (ndec = 0; ndec < MAXL; ndec++) { char n[40] = "\"decoder."; saddn(n, ndec, 40); sadd(n, ".self_attn_norm\"", 40); if (!find(hdr, hdr + hlen, n)) break; }
    if (!nenc || !ndec) return "No layers in the model (only Needle v1 is supported)";
    const char *md = find(hdr, hdr + hlen, "\"max_dec_len\":");
    maxdec = md ? (int)uint_at(&md, hdr + hlen) : DEC;
    if (maxdec < 1 || maxdec > DEC) maxdec = DEC;
    enc = grab(nenc * sizeof(Attn)); self = grab(ndec * sizeof(Attn)); cross = grab(ndec * sizeof(Attn));
    emb = grab(V * D * 4); encf = grab(D * 4); decf = grab(D * 4); x = grab(ENC * D * 4);
    qs = grab(ENC * D * 4); ks = grab(ENC * KD * 4); vs = grab(ENC * KD * 4);
    for (int l = 0; l < ndec; l++) { ck[l] = grab(ENC * KD * 4); cv[l] = grab(ENC * KD * 4); dk[l] = grab(DEC * KD * 4); dv[l] = grab(DEC * KD * 4); }
    cs = grab(ENC * 32 * 4); sn = grab(ENC * 32 * 4); score_of = grab(V * 4);
    if (oom) return "Not enough memory for the model (give the computer 512 MB or more)";
    floats("embedding", emb, V * D);
    floats("encoder_final_norm", encf, D); floats("decoder_final_norm", decf, D);
    for (int l = 0; l < nenc; l++) {
        char p[48] = "encoder."; saddn(p, l, 48);
        char a[64], g[64], n[64];
        scopy(a, p, 64); sadd(a, ".self_attn", 64); scopy(g, p, 64); sadd(g, ".self_attn_gate", 64); scopy(n, p, 64); sadd(n, ".norm", 64);
        attention(&enc[l], a, g, n);
    }
    for (int l = 0; l < ndec; l++) for (int c = 0; c < 2; c++) {
        char a[64] = "decoder.", g[64], n[64];
        saddn(a, l, 64); sadd(a, c ? ".cross_attn" : ".self_attn", 64);
        scopy(g, a, 64); sadd(g, "_gate", 64); scopy(n, a, 64); sadd(n, "_norm", 64);
        attention(c ? &cross[l] : &self[l], a, g, n);
    }
    if (bad) return bad;
    float base = 10000, f = 1; for (int i = 0; i < 5; i++) base = fsqrt_(base);      /* 10000^(1/32) */
    for (int i = 0; i < 32; i++) {
        for (int p = 0; p < ENC; p++) __asm__("fsincos" : "=t"(cs[p * 32 + i]), "=u"(sn[p * 32 + i]) : "0"(p * f));
        f /= base;
    }
    const char *e = load_vocab((const char *)b + 8 + stl, (const char *)b + size);
    ready = !e;
    return e;
}

/* ---------- generation ---------- */
static int ids[ENC], nids, layer, phase, pos, cur, ndone, outn;
static char out[3000];
static const char *tools_s;
const char *needle_output(void) { return out; }
int needle_stage(void) {
    if (layer < nenc) return 0;
    if (layer == nenc) return 1;
    return 2;
}
int needle_progress(void) {
    if (!nids) return 0;
    /* encoder 0..70, cross 70..85, decode 85..99 */
    if (layer < nenc) {
        int total = nenc * 2 * (nids ? nids : 1);
        int done = layer * 2 * nids + phase * nids + pos;
        int p = total ? done * 70 / total : 0;
        return p > 70 ? 70 : p;
    }
    if (layer == nenc) return 70 + (ndec ? phase * 15 / ndec : 15);
    int p = 85 + (maxdec ? ndone * 14 / maxdec : 0);
    return p > 99 ? 99 : p;
}
static void embed(int id, float *y) { for (int i = 0; i < D; i++) y[i] = emb[id * D + i] * 22.627417f; }

/* ---- prefix cache for the constant tools schema (studio-style) ----
   Encoder self-attention is bidirectional, so tools K/V cannot be frozen across
   different queries. What we CAN cache, exactly like a system-prompt warm-up:
     • tools token ids (skip re-tokenization every request)
     • tools token embeddings (skip re-embedding the long schema)
   Plus a full hit-cache: if the same query+tools runs again, skip encode+cross. */
static int tools_ids[ENC], tools_n, tools_ready;
static float *tools_emb;             /* tools_n * D, from arena after load */
static const char *tools_cached;
static uint32_t qhash_cached;
static int full_cache_ok, full_cache_nids, full_cache_qlen;
static float *full_x;                /* saved encoder output for full hit */
static float *full_ck[MAXL], *full_cv[MAXL];
static char out_cached[3000];
static int out_cache_ok, instant_done;


static uint32_t hash_str(const char *s) {
    uint32_t h = 2166136261u;
    if (!s) return 0;
    while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
    return h;
}

const char *needle_cache_tools(const char *tools) {
    if (!ready || !tools || !tools[0]) return "No model";
    if (tools_ready && tools_cached == tools) return 0;   /* same pointer, already warm */
    tools_n = needle_encode(tools, tools_ids, ENC - 2);
    if (tools_n < 1) return "Empty tools";
    if (tools_n > ENC - 4) return "Tools schema too long";
    if (!tools_emb) tools_emb = grab((uint32_t)tools_n * D * 4);
    if (!tools_emb) return "Not enough memory for tools cache";
    for (int i = 0; i < tools_n; i++) embed(tools_ids[i], tools_emb + i * D);
    tools_cached = tools;
    tools_ready = 1;
    full_cache_ok = 0; out_cache_ok = 0;               /* tools changed → invalidate caches */
    return 0;
}

const char *needle_begin(const char *query, const char *tools) {
    if (!ready) return "No model";
    if (tools && (!tools_ready || tools_cached != tools)) {
        const char *e = needle_cache_tools(tools);
        if (e) return e;
    }
    if (!tools_ready) return "Tools not cached";
    int q = needle_encode(query, ids, ENC - 2 - tools_n);
    if (!q) return "Empty request";
    if (q + 1 + tools_n > ENC) return "That request is too long";

    uint32_t qh = hash_str(query);
    instant_done = 0;
    /* Instant decision: same query+tools already answered → return cached JSON */
    if (out_cache_ok && qh == qhash_cached && tools_cached == tools) {
        scopy(out, out_cached, sizeof(out));
        outn = 0; while (out[outn]) outn++;
        nids = 1; layer = nenc + 1; phase = pos = 0; ndone = maxdec; cur = 1;
        tools_s = tools; instant_done = 1;
        return 0;
    }
    /* Encoder+cross cache: identical query → skip encode, only decode */
    if (full_cache_ok && qh == qhash_cached && full_cache_qlen == q && tools_cached == tools) {
        nids = full_cache_nids;
        ids[q] = 5;
        memcpy(ids + q + 1, tools_ids, tools_n * 4);
        if (full_x) memcpy(x, full_x, (size_t)nids * D * 4);
        for (int l = 0; l < ndec; l++) {
            if (full_ck[l]) memcpy(ck[l], full_ck[l], (size_t)nids * KD * 4);
            if (full_cv[l]) memcpy(cv[l], full_cv[l], (size_t)nids * KD * 4);
        }
        layer = nenc + 1; phase = pos = 0; ndone = outn = 0; cur = 1; out[0] = 0;
        tools_s = tools;
        return 0;
    }

    ids[q] = 5;                                         /* <tools> */
    memcpy(ids + q + 1, tools_ids, tools_n * 4);
    nids = q + 1 + tools_n;
    /* embed query + separator; copy cached tools embeddings (prefix cache) */
    for (int i = 0; i <= q; i++) embed(ids[i], x + i * D);
    memcpy(x + (q + 1) * D, tools_emb, (size_t)tools_n * D * 4);

    layer = phase = pos = ndone = outn = 0; cur = 1; out[0] = 0; tools_s = tools;
    qhash_cached = qh; full_cache_qlen = q; full_cache_ok = 0; out_cache_ok = 0;
    return 0;
}

/* call when encoder+cross finished to store full hit-cache */
static void save_full_cache(void) {
    if (!full_x) full_x = grab((uint32_t)ENC * D * 4);
    if (!full_x) return;
    for (int l = 0; l < ndec; l++) {
        if (!full_ck[l]) full_ck[l] = grab((uint32_t)ENC * KD * 4);
        if (!full_cv[l]) full_cv[l] = grab((uint32_t)ENC * KD * 4);
        if (!full_ck[l] || !full_cv[l]) return;
        memcpy(full_ck[l], ck[l], (size_t)nids * KD * 4);
        memcpy(full_cv[l], cv[l], (size_t)nids * KD * 4);
    }
    memcpy(full_x, x, (size_t)nids * D * 4);
    full_cache_nids = nids;
    full_cache_ok = 1;
}
/* while a tool name is being written, only allow tokens that keep it a real name */
static int allowed(int id) {
    const char *p = 0, *q = out;
    while ((q = contains(q, "\"name\":\""))) p = q += 8;
    if (!p || contains(p, "\"")) return 1;
    char w[64]; scopy(w, p, 64);
    int n = strlen(w);
    for (int i = 0; i < plen[id] && n < 62; ) {
        if (!strncmp(piece[id] + i, "\xE2\x96\x81", 3)) { w[n++] = ' '; i += 3; } else w[n++] = piece[id][i++];
    }
    w[n] = 0;
    char *quote = contains(w, "\""), pat[80] = "\"name\":\"";
    if (quote) quote[1] = 0;
    sadd(pat, w, 80);
    return id != 1 && contains(tools_s, pat) != 0;
}
static int hexval(char c) { return c <= '9' ? c - '0' : c - 'A' + 10; }
static void emit(int id) {
    if (id == 4 && !outn) return;                   /* leading <tool_call> */
    const char *s = piece[id]; int n = plen[id];
    if (n == 6 && s[0] == '<' && s[1] == '0' && s[2] == 'x') { if (outn < 2998) out[outn++] = hexval(s[3]) * 16 + hexval(s[4]); }
    else for (int i = 0; i < n && outn < 2998; ) {
        if (i + 3 <= n && !strncmp(s + i, "\xE2\x96\x81", 3)) { if (outn) out[outn++] = ' '; i += 3; } else out[outn++] = s[i++];
    }
    out[outn] = 0;
}
int needle_step(void) {
    float t[D], q[D];
    if (layer < nenc) {
        /* Small slices so QEMU stays responsive – never whole-layer attend in one call */
        const Attn *a = &enc[layer];
        int slice = phase ? 8 : 32;                 /* attend is O(nids); keep tiny */
        for (int c = 0; c < slice && pos < nids; c++, pos++) {
            if (!phase) {
                norm(t, x + pos * D, a->norm, D);
                project(a, t, qs + pos * D, ks + pos * KD, vs + pos * KD, pos);
            } else {
                attend(a, qs + pos * D, ks, vs, nids, x + pos * D);
            }
        }
        if (pos >= nids) { pos = 0; if (phase) layer++; phase = !phase; }
        return 0;
    }
    if (layer == nenc) {
        /* cross K/V: one decoder layer per step (not all at once) */
        if (!phase) {
            for (int i = 0; i < nids; i++) { norm(t, x + i * D, encf, D); memcpy(x + i * D, t, D * 4); }
            phase = 1;                               /* phase 1..ndec = project layer phase-1 */
            return 0;
        }
        int L = phase - 1;
        if (L < ndec) {
            int slice = 16;
            static int cpos;
            if (phase == 1 && pos == 0) cpos = 0;
            for (int c = 0; c < slice && cpos < nids; c++, cpos++)
                project(&cross[L], x + cpos * D, 0, ck[L] + cpos * KD, cv[L] + cpos * KD, -1);
            if (cpos >= nids) { cpos = 0; phase++; }
            return 0;
        }
        layer++; phase = pos = 0;
        save_full_cache();
        return 0;
    }
    /* decoder */
    if (instant_done) { instant_done = 0; return 1; }
    if (ndone >= maxdec || outn >= 2990) {
        /* save answer for instant replay of same query */
        scopy(out_cached, out, sizeof(out_cached));
        out_cache_ok = 1;
        return 1;
    }
    float y[D];
    embed(cur, y);
    for (int l = 0; l < ndec; l++) {
        norm(t, y, self[l].norm, D);
        project(&self[l], t, q, dk[l] + ndone * KD, dv[l] + ndone * KD, ndone);
        attend(&self[l], q, dk[l], dv[l], ndone + 1, y);
        norm(t, y, cross[l].norm, D);
        project(&cross[l], t, q, 0, 0, -1);
        attend(&cross[l], q, ck[l], cv[l], nids, y);
    }
    norm(t, y, decf, D);
    /* allowed() must NOT run on all 8192 ids – only when writing a tool name, and
       only for scores that beat the current best (studio has no such filter cost). */
    int filter = 0;
    {
        const char *p = 0, *r = out;
        while ((r = contains(r, "\"name\":\""))) p = r + 8;
        if (p && !contains(p, "\"")) filter = 1;
    }
    int best = 1; float bv = -1e30f;
    for (int i = 0; i < V; i++) {
        float s = dot(t, emb + i * D, D);
        if (s <= bv) continue;
        if (filter && !allowed(i)) continue;
        bv = s; best = i;
    }
    ndone++;
    if (best == 1) {
        scopy(out_cached, out, sizeof(out_cached));
        out_cache_ok = 1;
        return 1;
    }
    emit(best); cur = best;
    return 0;
}
