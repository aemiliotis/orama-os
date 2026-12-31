<p align="center"><img src="docs/screenshots/logo.png" alt="Orama OS logo" width="220"></p>

# Orama OS

**A small x86 operating system with an on-device AI assistant. No Linux underneath, no cloud.**

Orama OS boots straight into a graphical desktop. Type a request in English or Greeklish and it opens apps, manages files and draws, with the model running on the machine itself. It has run on a real PC and in QEMU.

> **Status: working prototype.** We are looking for buyers, investors and partners to take it to a finished product. See [Contact](#contact).

| Desktop | Assistant at work |
|---|---|
| ![Desktop](docs/screenshots/desktop.png) | ![Assistant drawing in Paint](docs/screenshots/assistant-drawing.png) |
| **Built-in help** | **Boot** |
| ![Help window](docs/screenshots/help.png) | ![Boot screen](docs/screenshots/boot.png) |

## What is inside
- **Own 32-bit kernel and desktop:** window manager, taskbar, and apps including Files, Terminal, Editor, Calculator, Paint, Browser, script Studio and games.
- **Offline assistant:** rules and small intent models, with the [TACT](https://github.com/Glimmer-X/TACT-tiny-function-calling-model) function-calling model (third party, MIT) as fallback. Changes to files can be reviewed before they run.
- **Own network stack:** DHCP, DNS, TCP, TLS 1.2/1.3 and a text-only web browser.
- **Drivers:** Ethernet, NVMe, SATA/IDE, USB keyboard and mouse, and more.
- About 11,000 lines of C, not counting the ported Wi-Fi code and generated tables.

## Where it stands
| Works today | Not yet there |
|---|---|
| Boots on a real PC and in QEMU | Tested on very little real hardware |
| Desktop, apps, offline assistant | No paging, threads or user-mode programs |
| Wired networking and HTTPS in QEMU | Cryptography has had no independent audit |
| NVMe and USB input in QEMU | Wi-Fi driver never run on its card; no Secure Boot |

## Possible directions
These are ideas to build together, not finished features: kiosks and single-purpose terminals, offline typed assistants for industrial or embedded PCs, and teaching operating systems and on-device AI.

## Roadmap
1. Test on a range of real PCs and publish a compatibility list.
2. Memory protection and user-mode programs.
3. Independent security review.
4. A first product for one specific customer use.

## Build it
    sudo apt install build-essential gcc-multilib grub-pc-bin grub-efi-amd64-bin grub-common xorriso mtools qemu-system-x86
    git clone https://github.com/aemiliotis/orama-os.git
    cd orama-os
    make run

Details, drivers and limits: [docs/TECHNICAL.md](docs/TECHNICAL.md).

## Download
A ready-made ISO is on the [Releases page](https://github.com/aemiliotis/orama-os/releases).

## Join in
Testers with real PCs, driver and kernel developers, designers and translators are welcome. Start with [CONTRIBUTING.md](CONTRIBUTING.md), or open an issue with your computer model and what worked.

## License
The source is **available to read, study and modify for noncommercial purposes** under the [PolyForm Noncommercial License 1.0.0](LICENSE). This is source-available, not OSI open source. **Commercial use needs a separate license** from the owner. The name "Orama OS" and the logo are not licensed for your own products. Third-party components keep their own licenses: [THIRD-PARTY.md](THIRD-PARTY.md).

## Buy, license or partner
**Apostolis Miliotis** · [LinkedIn](https://www.linkedin.com/in/apostolismiliotis) · [GitHub](https://github.com/aemiliotis)
