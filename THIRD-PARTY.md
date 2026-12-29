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
