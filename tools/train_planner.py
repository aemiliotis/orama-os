#!/usr/bin/env python3
"""Trains the small intent model used by src/planner.c and writes src/planner_w.h.
Features and inference here must stay identical to the C code."""
import os, random, re, numpy as np
random.seed(1); rng = np.random.default_rng(1)
B, H = 4096, 48
INTENTS = ["open", "close", "note", "command", "mkdir", "writefile", "read", "list", "delete",
           "copy", "move", "theme", "wait", "calc", "draw", "browse", "press", "none"]
from train_data import T, APPS, WORDS, SITES
_held = [l.split("|", 1)[1] for l in open("tools/planner_test.txt").read().split("\n") if l]
def _matches_test(t):
    p = re.sub(r"\\\{\w\\\}", lambda m: r"\S+", re.escape(t))
    return any(re.fullmatch(p, q) for q in _held)
T = {k: sorted(v for v in set(v) if not _matches_test(v)) for k, v in T.items()}
FILL = ["", "", "", "", "please ", "now ", "se parakalo ", "can you ", "tora ", "ok ", "hey ", "lipon ", "could you ", "mporeis na "]
TAIL = ["", "", "", "", "", " please", " now", " se parakalo", " tora", " thanks", " ?"]
def fill(t):
    for k, f in (("A", lambda: random.choice(APPS)), ("W", lambda: random.choice(WORDS)), ("Q", lambda: random.choice(WORDS)),
                 ("P", lambda: "/home/" + random.choice(WORDS)), ("R", lambda: "/home/" + random.choice(WORDS)),
                 ("N", lambda: str(random.randrange(1, 999))), ("U", lambda: random.choice(SITES))):
        t = re.sub("\\{" + k + "\\}", lambda m: f(), t)
    return random.choice(FILL) + t + random.choice(TAIL)
def typo(s):
    if len(s) < 6 or random.random() > .3: return s
    i = random.randrange(len(s) - 1)
    r = random.random()
    if r < .35: return s[:i] + s[i+1] + s[i] + s[i+2:]
    if r < .65: return s[:i] + s[i+1:]
    if r < .8: return s[:i] + s[i] + s[i:]
    return s.replace("ks", "x", 1) if "ks" in s else s.replace("x", "ks", 1) if "x" in s else s.replace("i", "h", 1)

def norm(s):
    s = s.lower(); out = []
    for w in s.split():
        if w.startswith("/"): w = "/p"
        w = re.sub(r"[0-9]+", "0", w)
        out.append(w[:31])
    return out[:40]
def fnv(s):
    h = 2166136261
    for c in s.encode(): h = ((h ^ c) * 16777619) & 0xffffffff
    return h % B
def feats(s):
    f = set()
    ws = norm(s)
    for i, w in enumerate(ws):
        f.add(fnv("w:" + w))
        if i == 0: f.add(fnv("f:" + w))
        p = " " + w + " "
        for n in (3, 4):
            for j in range(len(p) - n + 1): f.add(fnv(p[j:j+n]))
    return list(f)

data = []
for y, k in enumerate(INTENTS):
    ts = list(T[k]); random.shuffle(ts)
    for i in range(max(6000 if k == "none" else 3000, len(ts) * 4)): data.append((feats(typo(fill(ts[i % len(ts)]))), y))
print("different phrase templates:", sum(map(len, T.values())), "| training samples:", len(data))
# Optional: real requests that are NOT for Orama OS (GUI-360, written by tools/gui360.py).
# They replace up to 30% of the "none" samples, so the balance between intents does not change.
EXTRA = "tools/gui360_train.txt"
if os.path.exists(EXTRA):
    lines = [l for l in open(EXTRA, encoding="utf-8").read().split("\n") if l and l not in _held]
    r = random.Random(2); r.shuffle(lines)
    y_none = INTENTS.index("none")
    idx = [i for i, (_, y) in enumerate(data) if y == y_none]
    k = min(len(lines), len(idx) * 3 // 10)
    for i, q in zip(r.sample(idx, k), lines): data[i] = (feats(q), y_none)
    print("GUI-360 requests used as none:", k)
random.shuffle(data)
W1 = rng.normal(0, .05, (B, H)); b1 = np.zeros(H); W2 = rng.normal(0, .15, (H, len(INTENTS))); b2 = np.zeros(len(INTENTS))
P = [W1, b1, W2, b2]; M = [0*p for p in P]; V = [0*p for p in P]; t = 0
for ep in range(8):
    random.shuffle(data)
    for s in range(0, len(data), 128):
        bt = data[s:s+128]; n = len(bt)
        X = np.zeros((n, B))
        for i, (f, _) in enumerate(bt): X[i, f] = 1
        y = np.array([c for _, c in bt])
        a = X @ W1 + b1; h = np.maximum(a, 0); z = h @ W2 + b2
        p = np.exp(z - z.max(1, keepdims=True)); p /= p.sum(1, keepdims=True)
        p[np.arange(n), y] -= 1; p /= n
        gh = (p @ W2.T) * (a > 0)
        g = [X.T @ gh + 1e-4*W1, gh.sum(0), h.T @ p + 1e-4*W2, p.sum(0)]
        t += 1
        for i in range(4):
            M[i] = .9*M[i] + .1*g[i]; V[i] = .99*V[i] + .01*g[i]**2
            P[i] -= .004 * (M[i]/(1-.9**t)) / (np.sqrt(V[i]/(1-.99**t)) + 1e-8)

s1 = 127 / np.abs(W1).max(); s2 = 127 / np.abs(W2).max()
q1 = np.round(W1*s1).astype(int); c1 = np.round(b1*s1).astype(int)
q2 = np.round(W2*s2).astype(int); c2 = np.round(b2*s1*s2).astype(int)
def qlogits(s):
    h = np.maximum(q1[feats(s)].sum(0) + c1, 0)
    return h @ q2 + c2
def predict(s):
    z = qlogits(s) / (s1*s2); p = np.exp(z - z.max()); p /= p.sum()
    return INTENTS[int(p.argmax())], p.max()

# phrasings kept out of training (tools/planner_test.txt)
TEST = [l.split("|", 1) for l in open("tools/planner_test.txt").read().split("\n") if l]
ok = sum(predict(q)[0] == w for w, q in TEST)
print(f"test phrases: {ok}/{len(TEST)}")

def arr(name, a, typ): return f"static const {typ} {name}[{a.size}] = {{" + ",".join(map(str, a.ravel())) + "};\n"
with open("src/planner_w.h", "w") as f:
    f.write("/* generated by tools/train_planner.py */\n")
    f.write(f"#define PL_B {B}\n#define PL_H {H}\n#define PL_N {len(INTENTS)}\n#define PL_SCALE {int(s1*s2)}\n")
    f.write("enum { " + ", ".join("I_" + k.upper() for k in INTENTS) + " };\n")
    f.write(arr("pl_w1", q1, "signed char") + arr("pl_b1", c1, "short") + arr("pl_w2", q2.T, "signed char") + arr("pl_b2", c2, "int"))
print("weights:", q1.size + q2.size, "bytes")
