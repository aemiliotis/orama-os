/* Just enough of the BSD kernel environment for OpenBSD's athn hardware code */
#ifndef ATHN_COMPAT_H
#define ATHN_COMPAT_H
#include "os.h"
#include "pci.h"
#define __packed __attribute__((packed))
#define __inline inline
#define __predict_false(x) (x)
#define __predict_true(x) (x)
#define NBPFILTER 0
#define NATHN_USB 0
#define IEEE80211_STA_ONLY 1
#define LITTLE_ENDIAN 1234
#define BIG_ENDIAN 4321
#define BYTE_ORDER LITTLE_ENDIAN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define nitems(a) (sizeof(a) / sizeof((a)[0]))
#define abs(x) __builtin_abs(x)
#define DELAY(us) udelay(us)
#define printf(...) ((void)0)
#define EPERM 1
#define EIO 5
#define ENOMEM 12
#define EBUSY 16
#define EINVAL 22
#define ETIMEDOUT 60
#define ENOTSUP 91
#define swap16(x) __builtin_bswap16(x)
#define swap32(x) __builtin_bswap32(x)
#define htole32(x) (x)
#define le32toh(x) (x)
#define htole16(x) (x)
#define letoh16(x) (x)
#define letoh32(x) (x)
typedef unsigned int u_int;
typedef char *caddr_t;
typedef uint32_t bus_addr_t;
typedef int bus_dma_tag_t;
typedef void *bus_dmamap_t;
typedef struct { int unused; } bus_dma_segment_t;
#define SIMPLEQ_HEAD(name, type) struct name { struct type *sqh_first, **sqh_last; }
#define SIMPLEQ_ENTRY(type) struct { struct type *sqe_next; }
#define SIMPLEQ_INIT(h) do { (h)->sqh_first = 0; (h)->sqh_last = &(h)->sqh_first; } while (0)
#define SIMPLEQ_EMPTY(h) ((h)->sqh_first == 0)
#define SIMPLEQ_FIRST(h) ((h)->sqh_first)

#define IEEE80211_ADDR_COPY(d, s) memcpy(d, s, 6)
#define IEEE80211_CHAN_2GHZ 0x0080
#define IEEE80211_CHAN_5GHZ 0x0100
#define IEEE80211_CHAN_HT 0x2000
#define IEEE80211_CHAN_40MHZ 0x8000
#define IEEE80211_IS_CHAN_2GHZ(c) (((c)->ic_flags & IEEE80211_CHAN_2GHZ) != 0)
#define IEEE80211_IS_CHAN_5GHZ(c) (((c)->ic_flags & IEEE80211_CHAN_5GHZ) != 0)
#define IEEE80211_FC1_RETRY 0x08
#define IEEE80211_FC1_PWR_MGT 0x10
#define IEEE80211_FC1_MORE_DATA 0x20
#define IEEE80211_RATE_MAXSIZE 15
#define IEEE80211_WEP_NKID 4
#define IEEE80211_F_SHSLOT 0x00080000
#define IEEE80211_F_USEPROT 0x00100000
#define IEEE80211_F_SHPREAMBLE 0x00040000
#define IEEE80211_F_HTON 0x02000000
#define EDCA_NUM_AC 4
#define EDCA_AC_BE 0
#define EDCA_AC_BK 1
#define EDCA_AC_VI 2
#define EDCA_AC_VO 3
enum ieee80211_phytype { IEEE80211_T_DS, IEEE80211_T_OFDM, IEEE80211_T_FH, IEEE80211_T_TURBO, IEEE80211_T_XR };
enum ieee80211_phymode { IEEE80211_MODE_AUTO, IEEE80211_MODE_11A, IEEE80211_MODE_11B, IEEE80211_MODE_11G, IEEE80211_MODE_11N };
enum ieee80211_opmode { IEEE80211_M_STA, IEEE80211_M_IBSS, IEEE80211_M_HOSTAP, IEEE80211_M_MONITOR, IEEE80211_M_AHDEMO };
enum ieee80211_state { IEEE80211_S_INIT };
struct ieee80211_channel { uint16_t ic_freq, ic_flags; };
struct ifnet { void *if_softc; int if_flags; };
struct ieee80211_node { struct ieee80211_channel *ni_chan; };
#define IEEE80211_CHAN_ANYC ((struct ieee80211_channel *)0xffff)
#define IEEE80211_DUR_DS_SIFS 10
#define IEEE80211_DUR_DS_SLOT 20
#define IEEE80211_DUR_DS_SHSLOT 9
/* only referenced on the 5 GHz path, which this 2.4 GHz card never takes */
struct ar5416_base_eep_header { uint8_t frac_n_5g; };
struct ieee80211com {
    struct ieee80211_node *ic_bss;
    void *ic_softc;
    struct ifnet ic_if;
    enum ieee80211_phymode ic_curmode;
    enum ieee80211_opmode ic_opmode;
    int ic_flags, ic_max_nnodes;
    uint8_t ic_myaddr[6];
};
struct ieee80211_radiotap_header { int unused; };
struct ieee80211_amrr { int unused; };
struct ieee80211_amrr_node { int unused; };
struct ieee80211_ra_node { int unused; };
struct device { char dv_xname[8]; };
struct timeout { int unused; };
struct mbuf;
struct athn_softc;
static inline void *athn_alloc(int size) {
    static uint32_t mem[1024];                  /* one EEPROM image */
    return size <= (int)sizeof(mem) ? mem : 0;
}
#define malloc(size, type, flags) athn_alloc(size)
#define M_DEVBUF 0
#define M_NOWAIT 0
#endif
/* paths for other chips, never taken on an AR9287 */
#define KASSERT(x) ((void)0)
#define ar5416_get_rf_rev(sc) 0
#define ar5416_init_calib(sc, c, e) 0
#define ar9003_init_calib(sc) 0
#define ar9285_init_calib(sc, c, e) 0
#define ar9003_reset_txsring(sc) ((void)0)
#define ar9271_pa_calib(sc) ((void)0)
#define ar9285_pa_calib(sc) ((void)0)
#define ar5416_reset_addac(sc, c) ((void)0)
#define ar5416_reset_bb_gain(sc, c) ((void)0)
#define ar5416_rf_reset(sc, c) ((void)0)
