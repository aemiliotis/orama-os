#!/usr/bin/env python3
"""Retrains the planner with GUI-360 action prediction requests as "not for Orama OS" examples.
  python3 tools/gui360.py path/to/training_data.json      (run from the project folder, needs numpy and gcc)
Only the request text is used: the planner has no screen input, so screenshots and clicks do not apply.
The new weights are kept only if they help on requests held back from training and do not hurt the planner's
own tests; otherwise the old ones are restored."""
import hashlib, json, os, re, shutil, subprocess, sys

def records(path):
    """The items of a large JSON array, one at a time."""
    dec, buf, eof = json.JSONDecoder(), "", False
    with open(path, encoding="utf-8") as f:
        while True:
            buf = buf.lstrip(" \t\r\n[,")
            if buf.startswith("]"): return
            try:
                obj, end = dec.raw_decode(buf)
            except ValueError:
                if eof:
                    if buf: sys.exit("the JSON file is cut off or damaged")
                    return
                more = f.read(1 << 20); eof = not more; buf += more
                continue
            buf = buf[end:]
            yield obj

def clean(s):
    return " ".join(s.encode("ascii", "ignore").decode().split())[:199]

def requests(path):
    seen = set()
    for r in records(path):
        m = re.search(r"The instruction is:\s*(.*?)\s*The history of actions are:", r["conversation"][0]["value"], re.S)
        q = clean(m.group(1)) if m else ""
        # a request naming a Orama OS path could really be for Orama OS: leave it out
        if q and "/home" not in q: seen.add(q)
    return sorted(seen)

def measure(held):
    out = subprocess.check_output([sys.executable, "tools/planner_eval.py", held], text=True)
    print(out)
    n = lambda pat: int(re.search(pat, out).group(1))
    return (n(r"get a plan: (\d+)/"), n(r"test phrases wrongly planned: (\d+)/"), n(r": wrongly planned (\d+)/"))

def main():
    if len(sys.argv) != 2: sys.exit(__doc__)
    reqs = requests(sys.argv[1])
    if len(reqs) < 100: sys.exit(f"only {len(reqs)} requests found: is this the action prediction training_data.json?")
    # split by request, so a held-back request is never also a training one
    held = [q for q in reqs if hashlib.md5(q.encode()).digest()[0] < 51]        # about 20%
    train = [q for q in reqs if q not in set(held)]
    # the planner judges each step on its own, so also learn the first clause of long requests
    train += [c for q in train if (c := re.split(r" and | then |, |; ", q)[0]) != q and len(c.split()) > 2]
    print(f"{len(reqs)} different requests: {len(train)} training lines, {len(held)} held back")
    open("tools/gui360_held.txt", "w").write("\n".join(held) + "\n")
    had_train = os.path.exists("tools/gui360_train.txt")
    if had_train: shutil.copy("tools/gui360_train.txt", "tools/gui360_train.bak")
    shutil.copy("src/planner_w.h", "src/planner_w.h.bak")
    print("--- before"); before = measure("tools/gui360_held.txt")
    keep = False
    try:
        open("tools/gui360_train.txt", "w").write("\n".join(train) + "\n")
        subprocess.check_call([sys.executable, "tools/train_planner.py"])
        print("--- after"); after = measure("tools/gui360_held.txt")
        keep = after[0] >= before[0] - 1 and after[1] <= before[1] and after[2] < before[2]
    finally:
        if not keep:
            shutil.move("src/planner_w.h.bak", "src/planner_w.h")
            if had_train: shutil.move("tools/gui360_train.bak", "tools/gui360_train.txt")
            elif os.path.exists("tools/gui360_train.txt"): os.remove("tools/gui360_train.txt")
    if keep:
        print("KEPT the new weights (old ones: src/planner_w.h.bak). Now run: make")
    else:
        print("REJECTED: not better than before, the old weights are back.")

if __name__ == "__main__":
    main()
