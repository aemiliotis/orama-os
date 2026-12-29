/* AR9287 radio: DMA rings and packet transfer around OpenBSD's hardware code (athn_hal.c).
   Descriptor handling follows ar5008.c (Copyright (c) 2009 Damien Bergamini, ISC license). */
#include "athn_hal.h"
#include "wlan.h"

#define NRX 32
#define RXSZ 3872
static struct athn_softc hw;
static struct athn_softc *const sc = &hw;
static struct ieee80211_channel chans[14];
static struct ieee80211_node node;
static volatile uint8_t *regs;
static struct ar_rx_desc rxd[NRX] __attribute__((aligned(64)));
static uint8_t rxb[NRX][RXSZ] __attribute__((aligned(16)));
static struct ar_tx_desc txd __attribute__((aligned(128)));
static uint8_t txb[2048] __attribute__((aligned(16)));
static int rx_head, rx_tail, ready;
int ath_rssi;

#ifdef HOST_TEST
uint32_t mock_rd(uint32_t r); void mock_wr(uint32_t r, uint32_t v);
static uint32_t rd(struct athn_softc *s, uint32_t r) { (void)s; return mock_rd(r); }
static void wr(struct athn_softc *s, uint32_t r, uint32_t v) { (void)s; mock_wr(r, v); }
#else
static uint32_t rd(struct athn_softc *s, uint32_t r) { (void)s; return *(volatile uint32_t *)(regs + r); }
static void wr(struct athn_softc *s, uint32_t r, uint32_t v) { (void)s; *(volatile uint32_t *)(regs + r) = v; }
#endif
static void barrier(struct athn_softc *s) { (void)s; __asm__ volatile("" : : : "memory"); }

static void say(const char *s) { scopy(wifi_status, "AR9287: ", 64); sadd(wifi_status, s, 64); }
static uint32_t phys(const void *p) { return (uint32_t)(uintptr_t)p; }

static void rx_fill(int i) {
    memset(&rxd[i], 0, sizeof(rxd[i]));
    rxd[i].ds_data = phys(rxb[i]);
    rxd[i].ds_ctl1 = SM(AR_RXC1_BUF_LEN, RXSZ);
}
static void rx_enable(struct athn_softc *s) {
    for (int i = 0; i < NRX; i++) { rx_fill(i); if (i) rxd[i - 1].ds_link = phys(&rxd[i]); }
    rx_head = 0; rx_tail = NRX - 1;
    barrier(s);
    AR_WRITE(s, AR_RXDP, phys(&rxd[0]));
    AR_WRITE(s, AR_CR, AR_CR_RXE);
}

int ath_attach(uint8_t mac[6]) {
    pci_scan();
    PciDev *d = pci_find_id(0x168C, 0x002E);
    if (!d) { scopy(wifi_status, "Wi-Fi: no AR9287 card", 64); return 0; }
    if (!(regs = pci_mmio(d, 0))) { say("registers are not reachable"); return 0; }
    pci_write(d, 0x40, pci_read(d, 0x40) & 0xFFFF00FF);              /* no PCI retry timeout */
    pci_write(d, 4, (pci_read(d, 4) & 0xFFFF) | 0x400);              /* polled: no INTx */
    for (int cap = pci_read(d, 0x34) & 0xFC, i = 0; cap && i < 32; i++) {
        uint32_t h = pci_read(d, cap);
        if ((h & 0xFF) == 0x10) pci_write(d, cap + 0x10, pci_read(d, cap + 0x10) & 0xFFFC);   /* ASPM off */
        cap = h >> 8 & 0xFC;
    }
    memset(sc, 0, sizeof(hw));
    sc->ops.read = rd; sc->ops.write = wr; sc->ops.write_barrier = barrier;
    athn_get_chipid(sc);
    if (athn_reset_power_on(sc) || athn_set_power_awake(sc)) { say("chip does not wake up"); return 0; }
    if (!AR_SREV_9287(sc)) { say("unexpected chip revision"); return 0; }
    for (int i = 1; i <= 13; i++) { chans[i].ic_freq = 2407 + 5 * i; chans[i].ic_flags = IEEE80211_CHAN_2GHZ; }
    node.ni_chan = &chans[1];
    sc->sc_ic.ic_bss = &node;
    sc->sc_ic.ic_softc = sc;
    sc->sc_ic.ic_if.if_softc = sc;
    sc->sc_ic.ic_curmode = IEEE80211_MODE_11G;
    sc->sc_ic.ic_opmode = IEEE80211_M_STA;
    sc->sc_ic.ic_flags = IEEE80211_F_SHSLOT;
    if (ar9287_attach(sc)) { say("cannot read the calibration EEPROM"); return 0; }
    sc->ops.rx_enable = rx_enable;
    memcpy(mac, sc->sc_ic.ic_myaddr, 6);
    athn_set_power_awake(sc);
    sc->ops.enable_antenna_diversity(sc);
    athn_led_init(sc);
    if (sc->flags & ATHN_FLAG_RFSILENT) sc->ops.rfsilent_init(sc);
    int e = athn_hw_reset(sc, &chans[1], 0, 1);
    if (e) { say(e == EPERM ? "radio is switched off (check the Wi-Fi key)" : "hardware reset failed"); return 0; }
    athn_rx_start(sc);
    for (int i = 0; i < sc->kc_entries; i++) athn_reset_key(sc, i);
    athn_set_led(sc, 1);
    ready = 1;
    say("radio is on");
    return 1;
}

/* a full reset per channel change, as the OpenBSD driver does for this chip */
int ath_set_channel(int n) {
    if (!ready || n < 1 || n > 13) return 0;
    AR_SETBITS(sc, AR_DIAG_SW, AR_DIAG_RX_DIS | AR_DIAG_RX_ABORT);
    athn_set_rxfilter(sc, 0);
    athn_stop_rx_dma(sc);
    node.ni_chan = &chans[n];
    if (athn_hw_reset(sc, &chans[n], 0, 0)) { say("channel change failed"); return 0; }
    athn_rx_start(sc);
    return 1;
}
void ath_set_bss(const uint8_t *b, int aid) {
    if (!ready) return;
    AR_WRITE(sc, AR_BSS_ID0, LE_READ_4(&b[0]));
    AR_WRITE(sc, AR_BSS_ID1, LE_READ_2(&b[4]) | SM(AR_BSS_ID1_AID, aid & 0x3FFF));
}

/* one frame at a time, waiting for the hardware to finish with it */
int ath_tx(const uint8_t *f, int len, int mgmt) {
    if (!ready || len > (int)sizeof(txb)) return 0;
    memcpy(txb, f, len);
    int group = f[4] & 1, total = len + 4;
    static const int mgmt_rates[4] = { 0, 0, 0, 0 }, data_rates[4] = { 8, 6, 4, 0 };   /* 24, 12, 6, 1 Mb/s */
    const int *r = mgmt || group ? mgmt_rates : data_rates;
    uint32_t dur[4];
    for (int i = 0; i < 4; i++)
        dur[i] = athn_txtime(sc, total, r[i], 0) + (group ? 0 : athn_txtime(sc, 14, athn_rates[r[i]].rspridx, 0));
    memset(&txd, 0, sizeof(txd));
    txd.ds_data = phys(txb);
    txd.ds_ctl0 = AR_TXC0_INTR_REQ | AR_TXC0_CLR_DEST_MASK | SM(AR_TXC0_XMIT_POWER, AR_MAX_RATE_POWER) | SM(AR_TXC0_FRAME_LEN, total);
    txd.ds_ctl1 = SM(AR_TXC1_FRAME_TYPE, AR_FRAME_TYPE_NORMAL) | SM(AR_TXC1_BUF_LEN, len) | (group ? AR_TXC1_NO_ACK : 0);
    txd.ds_ctl2 = SM(AR_TXC2_XMIT_DATA_TRIES0, 2) | SM(AR_TXC2_XMIT_DATA_TRIES1, 2) | SM(AR_TXC2_XMIT_DATA_TRIES2, 2) |
                  SM(AR_TXC2_XMIT_DATA_TRIES3, 4) | AR_TXC2_DUR_UPDATE_ENA;
    txd.ds_ctl3 = SM(AR_TXC3_XMIT_RATE0, athn_rates[r[0]].hwrate) | SM(AR_TXC3_XMIT_RATE1, athn_rates[r[1]].hwrate) |
                  SM(AR_TXC3_XMIT_RATE2, athn_rates[r[2]].hwrate) | SM(AR_TXC3_XMIT_RATE3, athn_rates[r[3]].hwrate);
    txd.ds_ctl4 = SM(AR_TXC4_PACKET_DUR0, dur[0]) | SM(AR_TXC4_PACKET_DUR1, dur[1]);
    txd.ds_ctl5 = SM(AR_TXC5_PACKET_DUR2, dur[2]) | SM(AR_TXC5_PACKET_DUR3, dur[3]);
    txd.ds_ctl6 = SM(AR_TXC6_ENCR_TYPE, AR_ENCR_TYPE_CLEAR);
    txd.ds_ctl7 = SM(AR_TXC7_CHAIN_SEL0, sc->txchainmask) | SM(AR_TXC7_CHAIN_SEL1, sc->txchainmask) |
                  SM(AR_TXC7_CHAIN_SEL2, sc->txchainmask) | SM(AR_TXC7_CHAIN_SEL3, sc->txchainmask);
    txd.ds_ctl9 = SM(AR_TXC9_XMIT_POWER1, AR_MAX_RATE_POWER);
    txd.ds_ctl10 = SM(AR_TXC10_XMIT_POWER2, AR_MAX_RATE_POWER);
    txd.ds_ctl11 = SM(AR_TXC11_XMIT_POWER3, AR_MAX_RATE_POWER);
    barrier(sc);
    AR_WRITE(sc, AR_QTXDP(0), phys(&txd));
    AR_WRITE(sc, AR_Q_TXE, 1);
    for (int i = 0; i < 3000; i++) {
        if (*(volatile uint32_t *)&txd.ds_status9 & AR_TXS9_DONE) return 1;
        udelay(10);
    }
    AR_WRITE(sc, AR_Q_TXD, 1);
    udelay(100);
    AR_WRITE(sc, AR_Q_TXD, 0);
    say("transmit timed out");
    return 0;
}

int ath_rx(uint8_t *buf, int cap) {
    if (!ready) return 0;
    for (int tries = 0; tries < NRX; tries++) {
        volatile struct ar_rx_desc *d = &rxd[rx_head];
        int next = (rx_head + 1) % NRX;
        /* the chip may set DONE late: a finished successor proves this one is finished */
        if (!(d->ds_status8 & AR_RXS8_DONE) && !(((volatile struct ar_rx_desc *)&rxd[next])->ds_status8 & AR_RXS8_DONE)) {
            if (!(AR_READ(sc, AR_CR) & AR_CR_RXE)) rx_enable(sc);       /* ring ran dry */
            return 0;
        }
        int ok = !(d->ds_status8 & (AR_RXS8_CRC_ERR | AR_RXS8_PHY_ERR)) && !(d->ds_status1 & AR_RXS1_MORE);
        int len = MS(d->ds_status1, AR_RXS1_DATA_LEN) - 4;
        if (ok && len >= 10 && len <= cap && len < RXSZ) { memcpy(buf, rxb[rx_head], len); ath_rssi = MS(d->ds_status4, AR_RXS4_RSSI_COMBINED); }
        else len = 0;
        int i = rx_head;
        rx_fill(i);
        barrier(sc);
        rxd[rx_tail].ds_link = phys(&rxd[i]);
        rx_tail = i;
        rx_head = next;
        if (len) return len;
    }
    return 0;
}
