/* Intel High Definition Audio: plays square-wave tones on every output the codec offers */
#include "os.h"
#include "pci.h"
static volatile uint8_t *mm;
static int sd, cad;
static int16_t wave[4800 * 2] __attribute__((aligned(128)));
static uint32_t bdl[8] __attribute__((aligned(128)));
#define R8(o) (*(volatile uint8_t *)(mm + (o)))
#define R16(o) (*(volatile uint16_t *)(mm + (o)))
#define R32(o) (*(volatile uint32_t *)(mm + (o)))

static uint32_t send(uint32_t verb) {
    for (int i = 0; i < 1000 && (R16(0x68) & 1); i++) udelay(1);
    R16(0x68) = 2;
    R32(0x60) = verb;
    R16(0x68) = 1;
    for (int i = 0; i < 1000; i++) { if ((R16(0x68) & 3) == 2) return R32(0x64); udelay(1); }
    return 0;
}
static uint32_t v12(int nid, int verb, int data) { return send(cad << 28 | nid << 20 | verb << 8 | data); }
static void v4(int nid, int verb, int data) { send(cad << 28 | nid << 20 | verb << 16 | data); }
static uint32_t param(int nid, int id) { return v12(nid, 0xF00, id); }

void hda_init(void) {
    pci_scan();
    PciDev *d = pci_find_class(4, 3);
    if (!d || !(mm = pci_mmio(d, 0))) return;
    R32(0x08) &= ~1u;
    for (int i = 0; i < 1000 && (R32(0x08) & 1); i++) udelay(10);
    udelay(200);
    R32(0x08) |= 1;
    for (int i = 0; i < 1000 && !(R32(0x08) & 1); i++) udelay(10);
    udelay(2000);
    int present = R16(0x0E), pins = 0;
    for (cad = 0; cad < 15 && !pins; cad++) {
        if (!(present >> cad & 1)) continue;
        uint32_t root = param(0, 4);
        for (int f = root >> 16 & 255, fe = f + (root & 255); f < fe; f++) {
            if ((param(f, 5) & 127) != 1) continue;             /* audio function group only */
            v12(f, 0x705, 0);
            uint32_t sub = param(f, 4), def_amp = param(f, 0x12);
            for (int n = sub >> 16 & 255, ne = n + (sub & 255); n < ne; n++) {
                uint32_t caps = param(n, 9);
                int type = caps >> 20 & 15;
                uint32_t amp = (caps & 8) ? param(n, 0x12) : def_amp;
                int gain = (amp >> 8 & 127) * 3 / 4;
                v12(n, 0x705, 0);
                if (caps & 4) v4(n, 3, 0xB000 | gain);          /* unmute output */
                if (type == 2 || type == 3 || type == 4)
                    for (int i = 0; i < 4; i++) v4(n, 3, 0x7000 | i << 8 | (amp & 127));
                if (type == 0) { v12(n, 0x706, 0x10); v4(n, 2, 0x0011); }   /* stream 1, 48 kHz 16 bit stereo */
                if (type == 4) {
                    uint32_t pc = param(n, 0x0C), cfg = v12(n, 0xF1C, 0);
                    int kind = cfg >> 20 & 15;
                    if ((pc & 0x10) && (cfg >> 30) != 1 && kind <= 2) {
                        v12(n, 0x707, kind == 2 ? 0xC0 : 0x40);
                        if (pc & 0x10000) v12(n, 0x70C, 2);     /* external amplifier */
                        pins++;
                    }
                }
            }
        }
    }
    cad--;
    if (!pins) { scopy(audio_status, "HD Audio: no output found", 64); mm = 0; return; }
    sd = 0x80 + (R16(0) >> 8 & 15) * 0x20;                      /* first output stream */
    scopy(audio_status, "HD Audio: ready", 64);
}
void hda_tone(int hz) {
    if (!mm) return;
    R8(sd) &= ~2;
    if (!hz) return;
    R8(sd) |= 1; udelay(20); for (int i = 0; i < 1000 && !(R8(sd) & 1); i++) udelay(1);
    R8(sd) &= ~1; udelay(20); for (int i = 0; i < 1000 && (R8(sd) & 1); i++) udelay(1);
    int period = 48000 / hz, frames = 4800 / period * period;
    for (int i = 0; i < frames; i++) wave[2 * i] = wave[2 * i + 1] = i % period < period / 2 ? 5000 : -5000;
    for (int i = 0; i < 2; i++) { bdl[4*i] = (uint32_t)(uintptr_t)wave; bdl[4*i+1] = 0; bdl[4*i+2] = frames * 4; bdl[4*i+3] = 0; }
    R32(sd + 0x18) = (uint32_t)(uintptr_t)bdl; R32(sd + 0x1C) = 0;
    R32(sd + 0x08) = frames * 8;
    R16(sd + 0x0C) = 1;
    R16(sd + 0x12) = 0x0011;
    R8(sd + 2) = 0x10;                                          /* stream number 1 */
    __asm__ volatile("" : : : "memory");
    R8(sd) |= 2;
}
