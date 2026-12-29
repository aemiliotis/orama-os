/* Loom Atom – textilelabs/Loom-Atom (MIT).
   Llama-style causal LM: 2 layers × 24d, 1 head, SwiGLU, RoPE, tied emb, vocab 512.
   Emits one decision token: <tool> (4) or <none> (5). Sub-millisecond on CPU. */
#include "loom_atom.h"
#include "os.h"

enum { V = 512, D = 24, HD = 16, FF = 48, L = 2, CTX = 128 };

static int ready;
static const char *tok[V];
static uint8_t tlen[V];
static int nmerges;
static uint16_t ma[256], mb[256], mc[256];   /* merge a,b → c */

static const float *emb;          /* V * D */
static const float *out_norm;     /* D */
static const float *ln1[L], *q_w[L], *k_w[L], *v_w[L], *o_w[L], *ln2[L], *gate_w[L], *up_w[L], *down_w[L];

static float kv_k[L][CTX][HD], kv_v[L][CTX][HD];
static int ntok;

/* Freestanding math via x87 – no libm (matches needle.c style) */
static float fsqrt_(float v) {
    if (v <= 0.f) return 0.f;
    float x = v;
    __asm__ volatile ("fsqrt" : "+t"(x));
    return x;
}
static float exp_(float v) {
    if (v < -20.f) return 0.f;
    if (v > 20.f) v = 20.f;
    float out;
    __asm__ volatile (
        "fldl2e\n\t"
        "fmulp\n\t"
        "fld %%st(0)\n\t"
        "frndint\n\t"
        "fsub %%st, %%st(1)\n\t"
        "fxch\n\t"
        "f2xm1\n\t"
        "fld1\n\t"
        "faddp\n\t"
        "fscale\n\t"
        "fstp %%st(1)"
        : "=t"(out) : "0"(v)
    );
    return out;
}
static float silu(float x) {
    float z = x > 20.f ? 1.f : x < -20.f ? 0.f : 1.f / (1.f + exp_(-x));
    return x * z;
}
static void rmsnorm(float *y, const float *x, const float *w) {
    float ss = 0;
    for (int i = 0; i < D; i++) ss += x[i] * x[i];
    float s = 1.f / fsqrt_(ss / D + 1e-5f);
    for (int i = 0; i < D; i++) y[i] = x[i] * s * w[i];
}
static void matvec(const float *W, int rows, int cols, const float *x, float *y) {
    for (int r = 0; r < rows; r++) {
        float s = 0;
        const float *w = W + r * cols;
        for (int c = 0; c < cols; c++) s += w[c] * x[c];
        y[r] = s;
    }
}
/* inv_freq[i] = 10000^(-2i/HD); 10000^(-1/8) for step over pairs ≈ 0.316227766 */
static float inv_freq[HD / 2];
static int rope_ready;
static void rope_init(void) {
    if (rope_ready) return;
    float step = 0.56234132519f; /* 10000^(-1/16) */
    float f = 1.f;
    for (int i = 0; i < HD / 2; i++) { inv_freq[i] = f; f *= step; }
    rope_ready = 1;
}
static void rope(float *q, float *k, int pos) {
    rope_init();
    for (int i = 0; i < HD; i += 2) {
        float ang = (float)pos * inv_freq[i / 2], c, sn;
        __asm__("fsincos" : "=t"(c), "=u"(sn) : "0"(ang));
        float q0 = q[i], q1 = q[i + 1];
        float k0 = k[i], k1 = k[i + 1];
        q[i] = q0 * c - q1 * sn; q[i + 1] = q0 * sn + q1 * c;
        k[i] = k0 * c - k1 * sn; k[i + 1] = k0 * sn + k1 * c;
    }
}
static void attn(int layer, float *x, int pos) {
    float t[D], q[HD], k[HD], v[HD], o[HD];
    rmsnorm(t, x, ln1[layer]);
    matvec(q_w[layer], HD, D, t, q);
    matvec(k_w[layer], HD, D, t, k);
    matvec(v_w[layer], HD, D, t, v);
    rope(q, k, pos);
    for (int i = 0; i < HD; i++) { kv_k[layer][pos][i] = k[i]; kv_v[layer][pos][i] = v[i]; }
    /* softmax(q · K^T / sqrt(HD)) · V  – single head */
    float scale = 0.25f;                        /* 1/sqrt(16) */
    float maxv = -1e30f, score[CTX];
    for (int t = 0; t <= pos; t++) {
        float s = 0;
        for (int i = 0; i < HD; i++) s += q[i] * kv_k[layer][t][i];
        score[t] = s * scale;
        if (score[t] > maxv) maxv = score[t];
    }
    float sum = 0;
    for (int t = 0; t <= pos; t++) {
        float e = exp_(score[t] - maxv);
        score[t] = e; sum += e;
    }
    for (int i = 0; i < HD; i++) o[i] = 0;
    for (int t = 0; t <= pos; t++) {
        float w = score[t] / sum;
        for (int i = 0; i < HD; i++) o[i] += w * kv_v[layer][t][i];
    }
    float proj[D];
    matvec(o_w[layer], D, HD, o, proj);
    for (int i = 0; i < D; i++) x[i] += proj[i];
}
static void mlp(int layer, float *x) {
    float t[D], g[FF], u[FF], h[FF], d[D];
    rmsnorm(t, x, ln2[layer]);
    matvec(gate_w[layer], FF, D, t, g);
    matvec(up_w[layer], FF, D, t, u);
    for (int i = 0; i < FF; i++) h[i] = silu(g[i]) * u[i];
    matvec(down_w[layer], D, FF, h, d);
    for (int i = 0; i < D; i++) x[i] += d[i];
}

/* GPT-2-style pretokenize: space→Ġ (id 226), newline→Ċ (id 204), then BPE merges */
static int encode(const char *text, int *ids, int cap) {
    uint16_t buf[CTX]; int n = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p && n < CTX - 1; p++) {
        int id = -1;
        if (*p == ' ') id = 226;                    /* Ġ */
        else if (*p == 10) id = 204;             /* Ċ */
        else {
            for (int i = 0; i < V; i++)
                if (tlen[i] == 1 && (unsigned char)tok[i][0] == *p) { id = i; break; }
        }
        if (id >= 0) buf[n++] = (uint16_t)id;
    }
    int changed = 1;
    while (changed) {
        changed = 0;
        int best = 0x7fff, bi = -1, bm = -1;
        for (int i = 0; i + 1 < n; i++) {
            for (int m = 0; m < nmerges; m++)
                if (buf[i] == ma[m] && buf[i + 1] == mb[m] && m < best) {
                    best = m; bi = i; bm = m;
                }
        }
        if (bi >= 0) {
            buf[bi] = mc[bm];
            for (int j = bi + 1; j + 1 < n; j++) buf[j] = buf[j + 1];
            n--;
            changed = 1;
        }
    }
    if (n > cap) n = cap;
    for (int i = 0; i < n; i++) ids[i] = buf[i];
    return n;
}

static void forward_token(float *x, int id, int pos) {
    for (int i = 0; i < D; i++) x[i] = emb[id * D + i];
    for (int l = 0; l < L; l++) { attn(l, x, pos); mlp(l, x); }
}

const char *atom_load(const void *blob, uint32_t size) {
    const uint8_t *p = blob, *end = p + size;
    if (size < 8 || p[0] != 'A' || p[1] != 'T' || p[2] != 'M' || p[3] != '1')
        return "Bad atom model";
    p += 4;
    for (int i = 0; i < V; i++) {
        if (p >= end) return "Truncated atom vocab";
        uint8_t n = *p++;
        if (p + n > end) return "Truncated atom token";
        tok[i] = (const char *)p;
        tlen[i] = n;
        p += n;
    }
    if (p + 2 > end) return "Truncated atom merges";
    nmerges = p[0] | (p[1] << 8); p += 2;
    if (nmerges > 256) return "Too many atom merges";
    for (int i = 0; i < nmerges; i++) {
        if (p + 6 > end) return "Truncated atom merge";
        ma[i] = p[0] | (p[1] << 8);
        mb[i] = p[2] | (p[3] << 8);
        mc[i] = p[4] | (p[5] << 8);
        p += 6;
    }
    const float *f = (const float *)p;
    uint32_t need = (512 * 24 + 24 + 2 * (24 + 16*24 + 16*24 + 16*24 + 24*16 + 24 + 48*24 + 48*24 + 24*48)) * 4;
    if ((uint32_t)(end - p) < need) return "Truncated atom weights";
    emb = f; f += 512 * 24;
    out_norm = f; f += 24;
    for (int l = 0; l < L; l++) {
        ln1[l] = f; f += 24;
        q_w[l] = f; f += 16 * 24;
        k_w[l] = f; f += 16 * 24;
        v_w[l] = f; f += 16 * 24;
        o_w[l] = f; f += 24 * 16;
        ln2[l] = f; f += 24;
        gate_w[l] = f; f += 48 * 24;
        up_w[l] = f; f += 48 * 24;
        down_w[l] = f; f += 24 * 48;
    }
    ready = 1;
    return 0;
}

int atom_ready(void) { return ready; }

int atom_needs_tool(const char *message) {
    if (!ready || !message) return -1;
    /* prompt: <user>\n{message}\n<|eot|>\n<loom>\n */
    char prompt[400];
    scopy(prompt, "<user>\n", sizeof(prompt));
    sadd(prompt, message, sizeof(prompt));
    sadd(prompt, "\n", sizeof(prompt));
    /* append special tokens by id rather than text for reliability */
    int ids[CTX]; int n = 0;
    /* encode "<user>\n" via specials: id 2 = <user> */
    ids[n++] = 2;                                   /* <user> */
    /* newline: find token "\n" or byte */
    {
        int mid[CTX];
        int mn = encode(message, mid, CTX - 8);
        for (int i = 0; i < mn && n < CTX - 4; i++) ids[n++] = mid[i];
    }
    ids[n++] = 0;                                   /* <|eot|> */
    ids[n++] = 3;                                   /* <loom> */
    if (n < 2) return 0;

    ntok = 0;
    float x[D];
    for (int i = 0; i < n; i++) {
        forward_token(x, ids[i], i);
        ntok = i + 1;
    }
    /* final norm + tied emb logits for tokens 4 and 5 only */
    float t[D];
    rmsnorm(t, x, out_norm);
    float s_tool = 0, s_none = 0;
    for (int i = 0; i < D; i++) {
        s_tool += t[i] * emb[4 * D + i];
        s_none += t[i] * emb[5 * D + i];
    }
    return s_tool >= s_none ? 1 : 0;
}
