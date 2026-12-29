"""The real Orama OS desktop, assistant and Studio, with a scripted stand-in for the model."""
import ctypes as C, json, sys
lib = C.CDLL(sys.argv[1]); lib.t_file.restype = lib.fake_seen.restype = C.c_char_p
def calls(*c): return ("[" + ",".join(json.dumps({"name": n, "arguments": a}, separators=(",", ":")) for n, a in c) + "]").encode()
lib.fake_add(calls(("write_file", {"path": "/home/list.txt", "content": "milk\nbread \"rye\" }"}),
                   ("make_folder", {"path": "/home/work"}), ("delete_file", {"path": "/readme.txt"}), ("make_folder", {"path": "/home/never"})))
lib.fake_add(calls(("open_app", {"app": "calc"}), ("type_text", {"text": "hi\n"}), ("click", {"x": 5, "y": "9"})))
lib.t_init(); lib.ai_init(b"x", 1, None, 0); lib.t_steps(5)
def say(t): lib.t_keys(t + b"\n"); lib.ai_work(); lib.t_steps(50)
say(b"do things")                                                      # not understood: goes to TACT
assert lib.t_file(b"/home/list.txt") == b"", "must not write before approval"
lib.t_keys(b"y"); lib.t_steps(50)
assert lib.t_file(b"/home/list.txt") == b"milk\nbread \"rye\" }"
lib.t_keys(b"n"); lib.t_steps(50)                                     # refuse the delete: later calls are dropped
assert lib.t_file(b"/readme.txt") != b"" and lib.fs_lookup(0, b"/home/work") > 0 and lib.fs_lookup(0, b"/home/never") < 0

def ask(t):                                                           # Studio: New, Ask, save, read back
    lib.t_studio_click(130 + 2 * 54, 10); lib.t_studio_click(130 + 5 * 54, 10); lib.t_studio(t + b"\n")
    lib.ai_work(); lib.t_steps(5); lib.t_studio(b"\x13"); lib.t_steps(5)
    return lib.t_file(b"/batch/new.bat")
got = ask(b"open calculator")                                          # the planner answers by itself
assert b"#> " in got and b"\nopen calc\n" in got, got
assert b"rm /home/a.txt" in ask(b"delete /home/a.txt")
got = ask(b"qzx blorp")                                                # unsure: TACT
assert got == b"#icon 0\nopen calc\ntype hi\npress enter\nclick 5 9", got
lib.t_studio(b"\x1a\x13")
assert lib.t_file(b"/batch/new.bat") == b"#icon 0\n", "undo"

say(b"make a folder /home/demo"); lib.t_steps(3000)                    # harmless: runs, typed like a person
assert lib.fs_lookup(0, b"/home/demo") > 0, "planner did not run the steps"
say(b"delete /readme.txt"); lib.t_steps(3000)                          # destructive: only shown in Studio
assert lib.t_file(b"/readme.txt") != b""
say(b"write a note saying the quick brown fox jumps over the lazy dog, again and again"); lib.t_steps(4000)
assert not lib.auto_busy()
print("assistant ok: TACT fallback, approval; planner ok: studio, run, no unasked delete")

lib.t_keys(b"demo\n")                                                  # the demo works without the model's help
for i in range(8000):
    lib.t_steps(1)
    if lib.t_file(b"/home/work/status.txt"): break
assert lib.t_file(b"/home/work/status.txt").startswith(b"pilot ready"), lib.t_file(b"/home/work/status.txt")
lib.ai_stop()
assert not lib.ai_autonomous(), "autonomous mode must end with the demo"
print("demo ok")

# every app with a keyboard must receive it (they used to lose the keys to the command bar)
W, H = 800, 600
scr = (C.c_uint32 * (W * H))(); lib.fb_init(scr, W, H, W * 4, 32)
for app, keys in ((0, [129]), (8, [ord("d")]), (10, [130, 128, 131, 129]), (14, list(b"milk\n")), (15, [ord("a")])):
    for i in range(20): lib.gui_close(i)
    lib.gui_open(app); lib.gui_redraw(); lib.t_steps(3); before = bytes(scr)
    for k in keys: lib.gui_key(k); lib.t_steps(2)
    lib.t_steps(60); lib.gui_redraw()
    assert bytes(scr) != before, f"app {app} ignores the keyboard"
print("keyboard ok")

# every planner step is verified, and a failed one stops the rest
lib.gui_close(19)
def run(t, n=6000): lib.auto_stop(); lib.t_keys(t + b"\n"); lib.t_steps(n)
lib.ai_set_auto(1)
run(b"make a folder /home/v1 and make a folder /home/v2")
assert lib.fs_lookup(0, b"/home/v2") > 0, "good steps must all run"
run(b"delete /home/missing and make a folder /home/v3")
assert lib.fs_lookup(0, b"/home/v3") < 0, "a failed step must stop the plan"
run(b"write hello to /home/v1/a.txt and copy /home/v1/a.txt /home/v1/b.txt and make a folder /home/v4")
assert lib.t_file(b"/home/v1/b.txt") == b"hello\n" and lib.fs_lookup(0, b"/home/v4") > 0, lib.t_file(b"/home/v1/b.txt")
run(b"move /home/v1/b.txt /home/v2 and make a folder /home/v5")
assert lib.fs_lookup(0, b"/home/v2/b.txt") > 0 and lib.fs_lookup(0, b"/home/v5") > 0
lib.ai_set_auto(0)
print("verify ok: good plans finish, a failed step stops the rest")

# complex phrases end to end: several steps, "it"/"there", lists and new actions
lib.ai_set_auto(1); lib.fs_lookup.restype = C.c_int
run(b"make a folder /home/e and write hello to notes.txt inside it, append bye to it and read it", 12000)
assert lib.t_file(b"/home/e/notes.txt") == b"hello\nbye\n", lib.t_file(b"/home/e/notes.txt")
run(b"make folders a, b and c in /home/e then copy /home/e/notes.txt there and rename /home/e/notes.txt to old.txt", 20000)
for p in (b"/home/e/a", b"/home/e/b", b"/home/e/c/notes.txt", b"/home/e/old.txt"): assert lib.fs_lookup(0, p) > 0, p
run(b"create an empty file /home/e/z.txt and backup /home/e/old.txt and sort /home/e/old.txt", 12000)
assert lib.t_file(b"/home/e/old.txt.bak") == b"hello\nbye\n" and lib.fs_lookup(0, b"/home/e/z.txt") > 0
text = b"this is a long line of text that does not fit in the short input line of the terminal window at all ok"
run(b"write " + text + b" to /home/e/long.txt and make a folder /home/e/after", 12000)
assert lib.t_file(b"/home/e/long.txt") == text + b"\n" and lib.fs_lookup(0, b"/home/e/after") > 0, lib.t_file(b"/home/e/long.txt")
run(b"open the calculator and the clock and show a message saying done", 6000)
assert lib.gui_is_open(3) and lib.gui_is_open(5)
lib.ai_set_auto(0)
run(b"append danger to /home/e/old.txt")                               # changes a file: only shown in Studio
assert lib.t_file(b"/home/e/old.txt") == b"hello\nbye\n"
print("complex phrases ok")

# work on many files, inside apps, and repeats
lib.ai_set_auto(1)
def exists(p): return lib.fs_lookup(0, p) >= 0
run(b"make folders src and dst under /home and write one to /home/src/a.txt and write two to /home/src/b.txt and write x to /home/src/c.md", 30000)
run(b"copy all .txt files from /home/src to /home/dst", 9000)
assert lib.t_file(b"/home/dst/a.txt") == b"one\n" and lib.t_file(b"/home/dst/b.txt") == b"two\n" and not exists(b"/home/dst/c.md")
run(b"backup all files in /home/dst", 9000)
assert exists(b"/home/dst/a.txt.bak") and exists(b"/home/dst/b.txt.bak")
run(b"delete all files in /home/dst", 9000)                             # many deletions wait for a person, even in auto
assert exists(b"/home/dst/a.txt"), "bulk delete ran by itself"
run(b"delete the folder /home/src and everything in it", 9000)
assert exists(b"/home/src/a.txt")
run(b"move all files from /home/src to /home/dst", 12000)                # names clash: nothing is overwritten
assert exists(b"/home/src/a.txt") and lib.t_file(b"/home/dst/a.txt") == b"one\n"
run(b"make a folder /home/new and move all files from /home/src to /home/new", 15000)
assert not exists(b"/home/src/a.txt") and exists(b"/home/new/a.txt") and exists(b"/home/new/c.md")
run(b"add a task called call the bank", 6000)
assert lib.gui_is_open(14)
run(b"open the calculator and then close all windows", 12000)
assert not any(lib.gui_is_open(i) for i in range(20) if i != 18)
lib.ai_set_auto(0)
print("bulk and app actions ok")
