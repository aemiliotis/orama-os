/* Devices app: what is in the machine and which driver handles it */
#include "os.h"
#include "pci.h"
#include "nicmore.h"
static int top;

static const char *what(const PciDev *d) {
    switch (d->cls << 8 | d->sub) {
    case 0x0101: return "IDE controller";   case 0x0108: return "NVMe SSD";   case 0x0106: return "SATA controller";
    case 0x0200: return "Ethernet";         case 0x0280: return "Wi-Fi / network";
    case 0x0300: return "Graphics";         case 0x0403: return "Audio";
    case 0x0600: return "Host bridge";      case 0x0601: return "ISA bridge";
    case 0x0604: return "PCI bridge";       case 0x0C03: return "USB controller";
    case 0x0C05: return "SMBus";            case 0x0780: return "Management";
    case 0x1180: return "Sensors";
    }
    return "Other device";
}
static const char *support(const PciDev *d) {
    int c = d->cls << 8 | d->sub;
    if ((d->vendor == 0x14E4 && d->device == 0x1692) || (d->vendor == 0x10EC && d->device == 0x8139)) return "driver";
    if (nicmore_known(d)) return "driver (new)";
    if (d->vendor == 0x168C && d->device == 0x002E) return "driver (new)";
    if (c == 0x0106 || c == 0x0101 || c == 0x0403) return "driver";
    if (c == 0x0108) return "driver (new)";
    if (c == 0x0300) return "framebuffer";
    if (d->cls == 6) return "not needed";
    if (c == 0x0C03) return d->prog == 0x20 ? "driver" : d->prog == 0x30 ? "driver (new)" : "BIOS only";
    return "no driver";
}
/* CPU temperature from the Intel digital thermal sensor, -1 if there is none */
static int cpu_temp(void) {
#ifdef HOST_TEST
    return -1;
#else
    uint32_t a = 0, b, c, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    if (b != 0x756E6547 || a < 6) return -1;                /* "Genu"ine Intel */
    a = 1; __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    int model = (a >> 4 & 15) | (a >> 12 & 0xF0), family = a >> 8 & 15;
    a = 6; __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    if (family != 6 || model < 0x1A || !(a & 1) || (c & 0x80000000u)) return -1;
    uint32_t lo, hi, tj;
    __asm__ volatile("rdmsr" : "=a"(tj), "=d"(hi) : "c"(0x1A2));
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0x19C));
    if (!(lo & 0x80000000u)) return -1;
    return (int)(tj >> 16 & 255) - (int)(lo >> 16 & 127);
#endif
}
static void hex4(char *o, unsigned v) { for (int i = 0; i < 4; i++) o[i] = "0123456789abcdef"[v >> (12 - 4 * i) & 15]; o[4] = 0; }
void dev_line(int i, char *out) {                            /* also used by lspci */
    const PciDev *d = &pci_dev[i];
    char v[5], p[5];
    hex4(v, d->vendor); hex4(p, d->device);
    scopy(out, v, 72); sadd(out, ":", 72); sadd(out, p, 72); sadd(out, " ", 72); sadd(out, what(d), 72);
    for (int n = strlen(out); n < 28; n++) sadd(out, " ", 72);
    sadd(out, support(d), 72);
}
static void open_(void) { pci_scan(); top = 0; }
static void draw(int x, int y, int w, int h) {
    (void)w; (void)h;
    char s[72];
    fb_text(x + 10, y + 8, net_status, T.text);
    fb_text(x + 10, y + 22, disk_status, T.text);
    fb_text(x + 10, y + 36, audio_status, T.text);
    fb_text(x + 10, y + 50, usb_status, T.text);
    fb_text(x + 10, y + 64, wifi_status, T.text);
    int t = cpu_temp();
    if (t >= 0) { scopy(s, "CPU temperature: ", 72); saddn(s, t, 72); sadd(s, " C", 72); fb_text(x + 10, y + 78, s, T.accent); }
    for (int i = top, r = 0; i < pci_count && r < 14; i++, r++) { dev_line(i, s); fb_text(x + 10, y + 96 + r * 14, s, T.dim); }
    fb_text(x + 10, y + 304, "Up/Down scroll the list", T.dim);
}
static void key(int k) {
    if (k == K_UP && top) top--;
    if (k == K_DOWN && top + 14 < pci_count) top++;
}
const App app_dev = { "Devices", "", 0x57534E, 440, 348, open_, draw, key, 0, 0, 0 };
