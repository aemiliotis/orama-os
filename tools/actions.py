"""Every OS action that takes no free argument: id, script, flags (R = changes things, N = never starts by itself),
words of which one must be said, example phrasings (';'). Used by train_reason.py, which also writes src/actions.h."""
def app(a, *steps): return [f"open {a}", "wait 400", *steps]
def tap(a, x, y): return app(a, f"tap {a} {x} {y}")           # x, y from the window's corner
def cl(x, y): return (x + 26, y + 2)                          # button position inside the client area
A = []
def add(i, script, must, phrases, flags=""): A.append((i, script, flags, must.split(), phrases.split(";")))

add("help", ["help"], "help commands voitheia", "list the commands;which commands are there;show me the help text;what can the terminal do, help;voitheia me tis entoles")
add("ver", ["ver"], "version ekdosi release", "which version is this;show the os version;what version of orama os am i on;ti ekdosi einai")
add("hostname", ["hostname"], "hostname computer machine", "what is the hostname;what is this computer called;name of this machine;show hostname")
add("uname", ["uname"], "uname kernel architecture system", "show system information;which architecture is this kernel;uname;kernel info")
add("du", ["du"], "used bytes du", "how many bytes are used;how much data have i stored;total bytes used by my files;du")
add("wifi", ["open wifi"], "wifi wi-fi wireless", "show the wireless networks;search for wifi;i want to connect to wifi;find wireless networks;psakse gia wifi")

for d in ("up", "down", "left", "right"):
    gr = {"up": "pano", "down": "kato", "left": "aristera", "right": "dexia"}[d]
    add(f"snake_{d}", app("snake", f"press {d}"), "snake fidi", f"turn the snake {d};snake go {d};steer the snake {d};make the snake head {d};to fidi {gr}")
    add(f"g2048_{d}", app("2048", f"press {d}"), "2048 tiles", f"slide the tiles {d};2048 move {d};swipe {d} in 2048;push the 2048 tiles {d};2048 {gr}")
add("snake_pause", app("snake", "press space"), "snake fidi", "pause the snake;freeze the snake game;resume the snake;stop the snake for a moment;pause to fidi")
add("snake_new", app("snake", "press r"), "snake fidi", "restart the snake game;new snake game;start snake over;play snake again from the beginning")
add("g2048_new", app("2048", "press r"), "2048", "restart 2048;new 2048 game;start 2048 over;reset the 2048 board")
add("mines_new", tap("mines", *cl(60, 10)), "mines minesweeper", "new minesweeper game;restart the mines;reset minesweeper;start minesweeper over")

add("web_down", app("browser", "press pgdn"), "page browser site", "scroll the page down;go further down the web page;show more of the page below;browser scroll down")
add("web_up", app("browser", "press pgup"), "page browser site", "scroll the page up;go higher on the web page;back to the upper part of the page;browser scroll up")
add("web_back", app("browser", "press backspace"), "back previous browser page", "go back one page;previous page in the browser;return to the last website;browser back")
add("web_save", app("browser", "press save"), "page site website", "save this web page;keep a copy of the page;store the website i am reading;download this page", "R")

add("edit_save", app("edit", "press save"), "editor document text writing", "save the document;save what i wrote in the editor;keep my text;save the editor", "R")
add("edit_new", tap("edit", *cl(78, 13)), "editor document blank", "new blank document;clear the editor for a new text;start a new document in the editor;empty editor page", "RN")
add("edit_home", app("edit", "press home"), "line cursor", "go to the start of the line;cursor to the beginning of the line;jump to line start")
add("edit_end", app("edit", "press end"), "line cursor", "go to the end of the line;cursor to the end of the line;jump to line end")
add("calc_clear", app("calc", "press c"), "calculator calc", "clear the calculator;reset the calculator;wipe the calc display;mideniese to calculator")

add("paint_clear", tap("paint", *cl(342, 14)), "paint drawing canvas picture zografia", "clear the drawing;erase the whole canvas;wipe my picture;start a blank canvas in paint;svise ti zografia", "R")
add("paint_brush", tap("paint", *cl(270, 14)), "brush pinelo", "change the brush size;bigger brush;make the brush thicker;next brush width")
for n, c in enumerate("black red orange yellow green cyan blue purple brown white".split()):
    add(f"paint_{c}", tap("paint", *cl(6 + n * 22 + 11, 14)), c, f"paint with {c};use the {c} colour;pick {c} in paint;{c} brush;choose {c} color for drawing")

add("files_up", tap("files", *cl(42, 16)), "folder files directory", "go up one folder in files;parent folder in the file manager;files go back up;leave this folder in files")
add("files_prev", app("files", "press up"), "files selection item", "select the previous item in files;move the selection up in the file manager;highlight the file above")
add("files_next", app("files", "press down"), "files selection item", "select the next item in files;move the selection down in the file manager;highlight the file below")
add("files_enter", app("files", "press enter"), "selected highlighted selection", "open the selected item;enter the highlighted folder;open what is selected in files")

add("net_ping", tap("network", *cl(57, 165)), "gateway network", "ping the gateway;test my network connection;is my network working")
add("net_dhcp", tap("network", *cl(264, 165)), "dhcp ip address lease", "renew dhcp;get a new ip address;refresh the network lease;ask the router for an address again")
add("set_save", tap("settings", *cl(78, 104)), "settings", "press save files in settings;save files from the settings window;settings save", "R")
add("set_sound", tap("settings", *cl(218, 104)), "sound speaker audio ixo", "test the sound;check the speaker;play the test sound;does the audio work")
add("studio_save", app("studio", "press save"), "script studio", "save the script;keep this script in studio;studio save", "R")
add("studio_undo", app("studio", "press undo"), "undo script studio", "undo in studio;take back the last change to the script;revert my last script edit")

add("win_next", ["press alttab"], "window parathyro", "switch to the next window;show the other window;cycle through windows;allakse parathyro")
add("win_close", ["press closewin"], "window parathyro this", "close this window;shut the current window;get rid of the window in front;kleise auto to parathyro")

# one close, minimise and maximise button on every window
APPS = "files term edit calc paint clock monitor settings snake mines 2048 help browser network tasks piano devices wifi studio".split()
SAY = {"term": "terminal", "edit": "editor", "calc": "calculator"}
for a in APPS:
    n = SAY.get(a, a)
    add(f"min_{a}", tap(a, 12, 34), n, f"minimize the {n};hide the {n} window;put {n} down to the dock;shrink {n} away")
    add(f"max_{a}", tap(a, 12, 54), n, f"maximize the {n};make the {n} full screen;enlarge the {n} window;{n} bigger please")
