"""Full control: Wi-Fi by sentence, restart only on request and after saving, the new pointer/key actions."""
import ctypes as C, json, sys
lib = C.CDLL(sys.argv[1]); lib.t_file.restype = lib.fake_seen.restype = C.c_char_p
def calls(*c): return ("[" + ",".join(json.dumps({"name": n, "arguments": a}, separators=(",", ":")) for n, a in c) + "]").encode()
lib.fake_add(calls(("press", {"key": "esc"}), ("click", {"x": "5", "y": "300"}), ("delete", {"path": "/readme.txt"})))
lib.t_init(); lib.ai_init(b"x", 1, None, 0); lib.t_steps(5)
lib.t_keys(b"teach startup: open clock\n"); lib.t_steps(600); assert lib.gui_is_open(5), "startup skill"
def say(t, n=3000): lib.t_keys(t + b"\n"); lib.ai_work(); lib.t_steps(n)
say(b"full", 5); assert lib.ai_autonomous()
say(b"qzx blorp")                                   # TACT short names reach the executor without asking
assert lib.t_file(b"/readme.txt") == b"", "delete did not run"
say(b"connect to wifi HomeNet password hunter2secret", 50)
say(b"wifi status", 50)
lib.ai_stop(); assert not lib.ai_autonomous(), "Esc must end full control"
say(b"full", 5); lib.ai_set_auto(0); say(b"make a folder /home/x", 3000); assert lib.fs_lookup(0, b"/home/x") > 0
print("full control ok")
lib.auto_stop(); say(b"draw a red house, two trees and the sun", 1500)
assert not lib.auto_busy(), "picture did not finish"
W, H = 800, 600; scr = (C.c_uint32 * (W * H))(); lib.fb_init(scr, W, H, W * 4, 32); lib.gui_redraw(); lib.t_steps(3)
assert {0xEF4444, 0x22C55E, 0xEAB308} <= set(scr), "colours missing"
say(b"in 2 seconds open calc", 5); assert not lib.gui_is_open(3); lib.t_steps(600); assert lib.gui_is_open(3), "timer did not fire"
for o in b"house tree sun cloud moon star flower car boat fish bird person cat mountain heart circle square triangle rocket flag sea night landscape".split():
    say(b"draw " + o, 900); assert not lib.auto_busy(), o
print("drawing and timers ok")
lib.auto_stop(); lib.ai_set_auto(1)
say(b"delete /home/notes.txt" if lib.fs_lookup(0, b"/home/notes.txt") > 0 else b"make a folder /home/u", 4000)
say(b"make a folder /home/gone", 4000); assert lib.fs_lookup(0, b"/home/gone") > 0
say(b"undo", 5); assert lib.fs_lookup(0, b"/home/gone") < 0, "undo"
say(b"remember the meeting is on friday", 5); assert b"friday" in lib.t_file(b"/home/memory.txt")
say(b"teach morning: open calculator; draw a sun", 5); assert b"draw a sun" in lib.t_file(b"/skills/morning")
lib.gui_close(3); say(b"morning", 3000); assert lib.gui_is_open(3), "skill did not run"
lib.ai_set_auto(0); say(b"teach wipe: delete /home/memory.txt", 5); say(b"wipe", 2000); assert lib.t_file(b"/home/memory.txt"), "risky skill ran unasked"
for t in (b"status", b"calculate (7+5)*3", b"skills", b"what do you remember", b"what can you do", b"forget everything"): say(t, 5)
assert lib.fs_lookup(0, b"/home/memory.txt") < 0
print("abilities ok")
lib.auto_stop(); say(b"search everywhere for draw", 5)
say(b"forget skill morning", 5); assert not lib.t_file(b"/skills/morning")
lib.gui_close(3); say(b"if /skills/startup exists then open calculator", 2000); assert lib.gui_is_open(3), "condition"
say(b"autosave on", 5); say(b"make a folder /home/kept", 3000); lib.t_steps(6500); assert lib.fs_lookup(0, b"/home/kept") > 0
lib.fs_remove(lib.fs_lookup(0, b"/home/kept")); assert lib.disk_load() and lib.fs_lookup(0, b"/home/kept") > 0, "not autosaved"
print("startup, search, condition, autosave ok")
