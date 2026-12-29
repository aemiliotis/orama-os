# Orama OS 4

## Build and run (Linux)
    sudo apt install build-essential gcc-multilib grub-pc-bin grub-common xorriso mtools qemu-system-x86
    make run        # builds os.iso and starts QEMU with a network card and a data disk
    make test       # host tests (UI under sanitizers, network stack against a simulated server)

NASM is no longer needed. In another emulator, pick an RTL8139 network card with NAT, and 800x600 or larger.

## Quick start
    ./start.sh

## Real PC
Install `grub-efi-amd64-bin` too before `make`, so the ISO boots on both UEFI and legacy BIOS. Secure Boot must be off.
Write it to a USB stick (this erases the stick; check the device name with `lsblk`):

    make clean && make
    sudo dd if=os.iso of=/dev/sdX bs=4M status=progress && sync

Keyboard and mouse need PS/2, or the firmware's "legacy USB support".

## Hardware drivers
| Hardware | State |
|---|---|
| Intel Ethernet: e1000 (8254x), e1000e (8257x, 82566-I219), igb (82575-I211, I350) | tested in QEMU (82540, 82544, 82545, 82574, 82576); not on real hardware |
| Realtek RTL8168/8111/8169/8101 (also D-Link DGE-52x/53x with the same chip) | **never run**: QEMU cannot emulate it |
| VirtIO network (legacy/transitional) | tested in QEMU |
| AMD PCnet (VirtualBox, VMware "vlance") | tested in QEMU |
| RTL8139 Ethernet | used by `make run` |
| Broadcom BCM57780 Ethernet | new, never run on hardware; 10/100 Mb/s |
| NVMe SSD (512 or 4096 byte blocks, up to 2 controllers, namespace 1) | tested in QEMU: read and save |
| SATA (AHCI), IDE | AHCI detection and read tested in QEMU |
| HD Audio | not tested here |
| USB 3 (xHCI) keyboard, mouse, hubs | tested in QEMU |
| USB 2 (EHCI) keyboard, mouse, hubs | tested in QEMU |
| Wi-Fi Atheros AR9287 | never run on the card; open and WPA2 (AES), 2.4 GHz |
| No driver | Intel/Realtek/MediaTek/Broadcom Wi-Fi, Intel I225/I226 and Realtek RTL8125 (2.5 Gb), USB storage, USB network, Bluetooth, touchpads on I2C, GPU acceleration |

Devices whose registers the firmware places above 4 GB are not reachable. USB hot plugging is not handled.

`save` only writes to a disk that already holds Orama OS data or whose first megabyte is all zeros.
It never touches a disk that has a partition table, so on a one-disk laptop it will refuse.
The Devices app (or `lspci`) shows what was found and the state of each driver.

## Network, browser and HTTPS
The address is obtained by DHCP. The browser, `ping`, `nslookup` and `wget` use it. Addresses without a scheme use https.

HTTPS is TLS 1.3 or 1.2 with X25519/P-256, AES-GCM or ChaCha20-Poly1305. Certificates are checked for trusted
authority (root list generated from a Linux CA bundle), host name, validity dates and intermediate constraints.
A failed check blocks the page. P-521 keys are not supported. The computer clock must be correct and is read as UTC.

Limits: no certificate revocation checks, no client certificates, no HelloRetryRequest, no session resumption.
The cryptography is written for this project, has had no independent audit and is not hardened against timing
attacks: do not use it for passwords or banking. Randomness uses RDRAND (`make run` passes `-cpu max`);
without it the fallback is timing jitter, which is weaker.

Refresh the root list with `python3 tools/mkroots.py > src/roots.h`.
The browser shows text, headings, lists and links (no images, CSS or JavaScript), up to 384 KB per page.
QEMU's default networking often does not pass ping beyond its gateway; try `ping 10.0.2.2`.

## Keys
F1 help, Alt+Tab switch, Ctrl+W close, Ctrl+S save, `/` or Ctrl+L edit the browser address, Backspace = back.

## Saving files
Type `save` in the Terminal (or use Settings). It only writes to a blank disk or one Orama OS already owns.

## Sound
The piano uses the PC speaker. QEMU needs an audio backend, e.g.
`-audiodev pa,id=a -machine pcspk-audiodev=a`.

## Not carried over from the original code
Paging, threads, user-mode programs, FAT32, AC97 sound and ACPI are not part of this build.

## Credits
The BCM57780 driver is derived from the bge driver. This product includes software developed by Bill Paul (license in ../src/bcm57780.c).

## Wi-Fi
Open the Wi-Fi app, press Scan, click a network, type the password and press Enter. For an open network click it twice.
The radio is only started when you first scan. WPA3, WEP and TKIP networks are not supported, and passwords are not saved.

The hardware set-up code is OpenBSD's athn driver (Damien Bergamini, Atheros; ISC license), in third_party/athn.
`python3 tools/mkathn.py` regenerates src/athn_hal.c from it.

## Assistant
    make run

The assistant runs inside Orama OS. Rules and small intent models handle a request first; a phrase they are not sure about
goes to TACT, a 7.4M parameter function-calling model by Glimmer-X (MIT), loaded from `tact.bin` on the ISO.
It only calls actions; it does not chat. Type one request in English or greeklish.

**Phrases (planner):** a small intent model (about 193 KB, compiled into the kernel) with plain rules on top. It is not
a language model and does not reason freely. It splits a phrase into steps, in English or greeklish (the keyboard is ASCII
only), and writes a `#> why` line before each one, shown on screen while the script runs. In Studio press **Ask**. In the
command bar, harmless steps run at once; steps that change or delete something open in Studio for you to read and Run.
A phrase it is not sure about goes to TACT. Retrain with `python3 tools/train_planner.py` (needs numpy).

**Human-like input:** the pointer follows a curve, speeds up and brakes, and sometimes overshoots far targets. Typing has
an uneven rhythm; typos (always corrected) happen only in prose in the Editor, never in commands.

**Autonomous mode:** type `auto` and press Enter (or click auto) so actions run without confirmation. Reboot and shutdown
still do not start by themselves from a phrase.

**Demo:** type `demo` and press Enter (or click demo). Esc stops it and turns autonomous mode off.

Expect mistakes from the model and read each action when not in autonomous mode.

## Studio (the script IDE)
Line numbers, syntax colours, Check (unknown commands), Ask (describe a step in English and the assistant writes the script
lines), Ctrl+Z undo (8 steps), Home, End, Delete and click to place the cursor.
Batch scripts support: move, click, dblclick, drag, type, press, wait, open, close, theme, toast, loop.

**GUI-360 (optional):** its requests are about Word, Excel and PowerPoint, so the planner can learn to refuse them.

    hf download vyokky/GUI-360 --repo-type dataset --include "processed_data/action_prediction_train_resize/training_data.json" --local-dir ./GUI-360
    python3 tools/gui360.py GUI-360/processed_data/action_prediction_train_resize/training_data.json

**Step checks:** after each planner step Orama OS looks at the windows and files (`src/verify.c`). If the step did not
happen, the rest of the plan is not run and the AI log says why. Checked: open and close app, theme, mkdir, write, rm,
cp, mv, cat and ls with full paths. Not checked: text typed in other apps, calculator results, drawing, web pages,
key presses, and script lines TACT writes in Studio.

**Reasoner (`src/reason.c`, 3.1 MB network in the kernel):** order is rules, reasoner, older intent model, then TACT.
It reads what a sentence wants and what each word is, then checks that against the real files ("notes" means
`/home/notes.txt`). Its deletes and overwrites always wait for Run. Retrain: `python3 tools/train_reason.py` (numpy,
a few minutes). Unseen wordings are in `tools/phrases_reason*.txt`.

**All actions:** `tools/actions.py` lists the actions without arguments (app buttons, games, windows, system). Add a row there,
then run `python3 tools/train_reason.py`. `tap <app> <x> <y>` in a script clicks inside a window. Coverage:
`python3 tools/actions_eval.py`.

**Folders and files** can be said in any order ("in home make work folder", "create a folder called work inside home").
If a word does not fit, nothing is guessed. Examples are in `tools/phrases_wording.txt`.

**Phrase rules (`src/rules.c`)** run before the model: append, rename, backup, find, search, count, sort, head, tail,
tree, ping, lookup, network and hardware info, download, save, calendar, history, click, drag, messages, batch, lists of
folders or apps, and "it" / "there" across steps. Add a row to `rules[]` to add an action, then run
`python3 tools/phrases_eval.py tools/phrases_dev.txt tools/phrases_held.txt -v` and `make test`.

**Bulk and app actions:** "copy all .txt files from /a to /b", "backup all files in /a", "delete the folder /a and
everything in it" (20 items at most; many deletions always wait for Run), tasks, saving in the Editor, scrolling,
piano, snake, close all windows, "... 3 times".

## Full control
Type `full` in the command bar: nothing asks before it runs, including reboot and shutdown when you ask for them.
Files are saved to the disk first; if that fails, it does not restart by itself. `full` again or Esc turns it off.
TACT is a small model and often picks a wrong name or path, so a phrase the planner does not know can delete or
overwrite the wrong thing in this mode.

Wi-Fi without the window: `connect to wifi HomeNet password secret123`, `wifi scan`, `wifi list`, `wifi status`,
`disconnect wifi`, or `wifi connect "name with spaces" password` in the Terminal. Passwords are kept out of the
assistant log and the command history.

## Drawing and timers
`draw a red house, two trees and the sun` or `zografise ena spiti kai dyo dentra` paints in Paint (it clears the canvas first).
It knows: house tree sun cloud moon star flower car boat fish bird person cat mountain heart circle square triangle
rocket flag, plus sea, night, landscape, colours, sizes and counts. It does not draw anything outside this list.
`in 10 seconds draw a sun`, `every 2 minutes open clock`, `timers`, `cancel timers`. Esc while busy also cancels.

## Abilities in the command bar
- `undo`: files go back to how they were before your last request (one step). It also reverts edits you made since.
- `remember ...`, `what do you remember`, `forget everything` (kept in /home/memory.txt).
- `teach morning: open clock; draw a sun`, then `morning`. `skills` lists them. A skill that changes files needs `auto` or `full`.
- `status`, `calculate (7+5)*3`, `what can you do`.
- `teach startup: open clock` runs shortly after every boot (needs the files saved; skills that change files do not run by themselves).
- `autosave on` / `off`: saves changed files once a minute. It is off after a restart.
- `search everywhere for word`, `if /home/a.txt exists then open calculator`, `forget skill name`.
