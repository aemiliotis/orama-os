# Third-party components used in Orama OS

| Component | Use | License |
|---|---|---|
| [TACT](https://github.com/Glimmer-X/TACT-tiny-function-calling-model) by Glimmer-X | assistant model and weights | MIT |
| textilelabs/Loom-Atom | small decision model | MIT |
| OpenBSD athn driver (Damien Bergamini, Atheros) | Wi-Fi | ISC |
| bge driver (Bill Paul, Wind River) | basis of the BCM57780 driver | BSD with acknowledgement clause |
| GNU GRUB | boot loader on the ISO | GPL-3.0 |

This product includes software developed by Bill Paul.

The full ISC and BSD texts are at the top of the source files concerned. MIT texts are in [LICENSES/](LICENSES/).
The trusted root certificates in `src/roots.h` come from the Linux CA bundle (Mozilla's root list).

## GNU GRUB and its font
The ISO is built with GRUB 2.12, Ubuntu source packages `grub2` and `grub2-unsigned`, version 2.12-1ubuntu7.3,, unmodified by this project. It is licensed under GPL-3.0-or-later
([text](LICENSES/GPL-3.0.txt)). Its complete corresponding source is attached to the same release as the ISO
(`grub2-source-2.12-1ubuntu7.3.zip`). The boot menu font `unicode.pf2` comes from GNU Unifont (SIL OFL 1.1 / GPL with font exception).
If you build the ISO with another GRUB version, ship that version's source instead.
