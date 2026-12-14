#include "BasicRenderer.h"
#include "crypto/wipe.h"
#include "driver/net/ax210.h"
#include "driver/net/ax210_boot.h"
#include "driver/net/ax210_scan.h"
#include "driver/net/ax210_reorder.h"
#include "driver/net/dhcp.h"
#include "driver/net/ethernet.h"
#include "driver/net/ipv4.h"
#include "driver/net/net_device.h"
#include "driver/net/net_wire.h"
#include "driver/net/tcp.h"
#include "driver/system/pci.h"
#include "kernel.h"
#include "knet.h"
#include "memcmp.h"
#include "memory/allocator.h"
#include "memory/paging.h"
#include "memcpy.h"
#include "memset.h"
#include "micros.h"
#include "printd.h"
#include "random.h"
#include "smp_core.h"
#include "spinlock.h"
#include "strings/sprintf.h"
#include "strings/strings.h"

// First supported board. Match the PCI identity independently of its slot.
#define AX210_VENDOR_INTEL 0x8086u
#define AX210_DEVICE       0x2725u
#define AX210_SUBDEVICE    0x0024u
#define PCI_COMMAND_MEM    0x0002u
#define PCI_COMMAND_MASTER 0x0004u
#define AX210_PCI_CAP_PM   0x01u
#define AX210_PCI_CAP_EXP  0x10u
#define PCI_MSI_ENABLE     (1u << 16)
#define PCI_MSIX_ENABLE    (1u << 31)
#define PCI_PMCSR_OFFSET   4u
#define PCI_PMCSR_STATE    3u
#define PCI_EXP_DEVCTL     8u
#define PCI_EXP_PENDING    (1u << 21)  // Device Status, high half of DevCtl.

// CSR offsets and bits for the discrete AX210 from the pinned iwx reference.
#define AX210_CSR_HW_IF       0x000u
#define AX210_CSR_INT          0x008u
#define AX210_CSR_INT_MASK    0x00cu
#define AX210_CSR_FH_INT      0x010u
#define AX210_CSR_RESET       0x020u
#define AX210_CSR_GP_CTRL     0x024u
#define AX210_CSR_HW_REV      0x028u
#define AX210_CSR_GIO         0x03cu
#define AX210_CSR_UCODE_CLR   0x05cu
#define AX210_CSR_MBOX_SET    0x088u
#define AX210_CSR_HW_RF_ID    0x09cu
#define AX210_CSR_SHADOW      0x0a8u
#define AX210_CSR_LTR         0x0d4u
#define AX210_CSR_GIO_CHICKEN 0x100u
#define AX210_CSR_CONTEXT     0x118u
#define AX210_CSR_IML         0x120u
#define AX210_CSR_IML_SIZE    0x128u
#define AX210_CSR_IML_REPLY   0x12cu
#define AX210_CSR_HPET       0x240u
#define AX210_CSR_LINK_POWER 0x250u
#define AX210_CSR_MAC_OTP    0x380u
#define AX210_CSR_MAC_STRAP  0x388u
#define AX210_HBUS_MEM_RADDR  0x40cu
#define AX210_HBUS_MEM_RDATA  0x41cu
#define AX210_HBUS_PRPH_WADDR 0x444u
#define AX210_HBUS_PRPH_WDATA 0x44cu
#define AX210_CMD_DOORBELL    0x460u
#define AX210_RX_DOORBELL     0x1c80u
#define AX210_MSIX_FH_CAUSE  0x2800u
#define AX210_MSIX_FH_MASK   0x2804u
#define AX210_MSIX_HW_CAUSE  0x2808u
#define AX210_MSIX_HW_MASK   0x280cu
#define AX210_MSIX_AUTOMASK  0x2810u
#define AX210_MSIX_RX_IVAR   0x2880u
#define AX210_MSIX_IVAR      0x2890u
#define AX210_MSIX_EXPLICIT_ACK (1u << 7) // IVAR routes to table entry zero.
#define AX210_MSIX_RX         ((1u << 0) | (1u << 1))
#define AX210_MSIX_RF_KILL    (1u << 7) // HW cause bank; IVAR offset 0x10 + 7.
#define AX210_MSIX_FH_ERROR   (1u << 21)
#define AX210_MSIX_FH_EVENTS  (AX210_MSIX_RX | (1u << 16) | (1u << 17) | (1u << 19) | AX210_MSIX_FH_ERROR)

#define AX210_CONTEXT_AUTO_BOOT (1u << 1)
#define AX210_INT_ALIVE        (1u << 0)
#define AX210_INT_FW_ERROR     (1u << 25)
#define AX210_INT_HW_ERROR     (1u << 29)
#define AX210_FH_ERROR         (1u << 31)
#define AX210_HW_IF_READY      (1u << 22)
#define AX210_HW_IF_PREPARE    (1u << 27)
#define AX210_HW_IF_WAKE_L1A   (1u << 19)
#define AX210_OS_ALIVE        (1u << 5)  // Host ownership bit, distinct from firmware ALIVE.
#define AX210_LINK_PWR_OFF     (1u << 31)
#define AX210_SW_RESET         (1u << 7)
#define AX210_MASTER_DISABLED  (1u << 8)
#define AX210_STOP_MASTER      (1u << 9)
#define AX210_INIT_DONE        (1u << 2)
#define AX210_MAC_CLOCK_READY  (1u << 0)
#define AX210_MAC_ACCESS       (1u << 3)
#define AX210_MAC_SLEEPING     (1u << 4)
#define AX210_RADIO_ENABLED    (1u << 27)
#define AX210_L1A_NO_L0S_RX    (1u << 23)
#define AX210_L0S_DISABLED    (1u << 1)
#define AX210_HPET_THRESHOLD  0xffff0000u
#define AX210_MAC_TYPE_TY     0x42u
#define AX210_RF_TYPE_GF      0x10du
#define AX210_UMAC_OFFSET    0x300000u
#define AX210_UREG_CHICK     0xa05c00u
#define AX210_UREG_ISR6      0xa05c04u
#define AX210_UREG_INIT_RUN  0xa05c44u
#define AX210_CHICK_MSI      (1u << 24)
#define AX210_CHICK_MSIX     (1u << 25)
#define AX210_ISR6_PNVM      (1u << 20)
#define AX210_BOOT_LTR       0x88fa88fau
#define AX210_BAR_PAGES      2u
#define AX210_BAR_MSIX_PAGES 3u
#define AX210_BAR_BYTES      (4u * PAGE_SIZE)
#define AX210_FIRST_RX       8u
#define AX210_RX_BUDGET      16u
#define AX210_TARGET_SCAN_LIMIT 3u
#define AX210_HIGH_JOIN_LIMIT 2u
#define AX210_IMAGE_LIMIT   (8u * 1024u * 1024u)
#define AX210_MGMT_TFD_COUNT 256u
#define AX210_MGMT_BC_BYTES  (1024u * sizeof(uint16_t))
#define AX210_TX_QUEUE_COUNT 512u
#define AX210_MGMT_TID       15u
#define AX210_AUTH_ATTEMPT_LIMIT 3u
#define AX210_AUTH_ROUND_LIMIT   3u
#define AX210_AUTH_RETRY_SECONDS 16u
#define AX210_EAPOL_OBSERVE_US 6000000u
#define AX210_AUTHORIZED_OBSERVE_US 3000000u
#define AX210_RECYCLED_OBSERVE_US 25000000u
#define AX210_PNVM_LIMIT    (128u * 1024u)

// API 77 boot commands and notifications on the queue established by the Gen3 context.
#define AX210_LEGACY_GROUP         0x00u
#define AX210_LONG_GROUP           0x01u
#define AX210_SYSTEM_GROUP         0x02u
#define AX210_REGULATORY_GROUP     0x0cu
#define AX210_NOTIF_ALIVE          0x01u
#define AX210_NOTIF_ERROR          0x02u
#define AX210_NOTIF_INIT_COMPLETE  0x04u
#define AX210_NOTIF_PNVM_COMPLETE  0xfeu
#define AX210_INIT_EXTENDED_CFG    0x03u
#define AX210_NVM_ACCESS_COMPLETE  0x00u
#define AX210_NVM_GET_INFO         0x02u
#define AX210_BT_CONFIG            0x9bu
#define AX210_BT_COEX_NETWORK      0x01u
#define AX210_BT_COEX_HIGH_BAND_RET (1u << 4)
#define AX210_MCC_UPDATE           0xc8u
#define AX210_MCC_CHUB_UPDATE      0xc9u
#define AX210_MAC_CONF_GROUP       0x03u
#define AX210_STATISTICS           0x9cu
#define AX210_SESSION_PROTECTION   0x05u
#define AX210_SESSION_NOTIF        0xfbu
#define AX210_TX_CMD               0x1cu
#define AX210_TX_CMD_RATE          1u
#define AX210_TX_ENCRYPT_DISABLE   2u
#define AX210_TLC_CONFIG           0x0fu
#define AX210_MCC_GET_CURRENT      0x10u
#define AX210_MCC_WORLD            0x3030u
#define AX210_US_CA_2G_MASK        0x07ffu
#define AX210_PHY_CONTEXT          0x08u
#define AX210_RLC_CONFIG           0x08u
#define AX210_ADD_STA              0x18u
#define AX210_BAID_CONFIG           0x16u
#define AX210_BAR_RELEASE           0xc2u
#define AX210_FRAME_RELEASE         0xc3u
#define AX210_SCD_QUEUE_CONFIG     0x17u
#define AX210_MAC_CONTEXT          0x28u
#define AX210_MAC_RX_CONTROL_MGMT  (1u << 1)
#define AX210_BINDING_CONTEXT      0x2bu
#define AX210_DATA_PATH_GROUP      0x05u
#define AX210_SEC_KEY_CMD          0x18u
#define AX210_SEC_KEY_CCMP         0x02u
#define AX210_SEC_KEY_MULTICAST    0x40u
#define AX210_SCAN_CFG             0x0cu
#define AX210_SCAN_REQUEST         0x0du
#define AX210_NOTIF_SCAN_COMPLETE  0x0fu
#define AX210_DEVICE_POWER         0x77u
#define AX210_MAC_POWER            0xa9u
#define AX210_MISSED_BEACONS       0xa2u
#define AX210_NOTIF_BA             0xc5u
#define AX210_NOTIF_RX_MPDU        0xc1u
#define AX210_INIT_NVM             (1u << 1)
#define AX210_RX_UNSOLICITED       (1u << 7)

_Static_assert(PAGE_SIZE == AX210_BOOT_PAGE, "AX210 DMA page alignment");

typedef enum {
    AX210_IDLE,
    AX210_WAIT_STATION_START,
    AX210_RECONNECT_DELAY,
    AX210_PCI_SETUP,
    AX210_D0_WAIT,
    AX210_WAIT_PCI_IDLE,
    AX210_WAIT_OWNERSHIP,
    AX210_WAKE_LINK_WAIT,
    AX210_RETRY_OWNERSHIP,
    AX210_RESET_WAIT,
    AX210_WAIT_CLOCK,
    AX210_WAIT_ACCESS,
    AX210_WAIT_ALIVE,
    AX210_WAIT_PNVM_ACCESS,
    AX210_WAIT_PNVM,
    AX210_WAIT_INIT_CONFIG,
    AX210_WAIT_NVM_ACK,
    AX210_WAIT_INIT_COMPLETE,
    AX210_WAIT_NVM_INFO,
    AX210_WAIT_BT_CONFIG,
    AX210_WAIT_MCC,
    AX210_WAIT_SCAN_CONFIG,
    AX210_WAIT_SCAN_ACK,
    AX210_WAIT_SCAN_COMPLETE,
    AX210_WAIT_PHY_CONTEXT,
    AX210_WAIT_RLC_CONFIG,
    AX210_WAIT_MAC_CONTEXT,
    AX210_WAIT_BINDING,
    AX210_WAIT_AP_PEER,
    AX210_WAIT_MGMT_QUEUE,
    AX210_WAIT_MCC_REFRESH,
    AX210_WAIT_STATISTICS,
    AX210_WAIT_SESSION_ACK,
    AX210_WAIT_SESSION_START,
    AX210_WAIT_AUTH,
    AX210_WAIT_AUTH_RETRY,
    AX210_WAIT_ASSOC,
    AX210_WAIT_ASSOC_BEACON,
    AX210_WAIT_ASSOC_PHY,
    AX210_WAIT_ASSOC_RLC,
    AX210_WAIT_DATA_QUEUE,
    AX210_WAIT_ASSOC_PEER,
    AX210_WAIT_ASSOC_MAC,
    AX210_WAIT_TLC_CONFIG,
    AX210_WAIT_DEVICE_POWER,
    AX210_WAIT_MAC_POWER,
    AX210_WAIT_EAPOL,
    AX210_WAIT_PAIRWISE_KEY,
    AX210_WAIT_GROUP_REMOVE,
    AX210_WAIT_GROUP_KEY,
    AX210_AUTHORIZED,
    AX210_WAIT_FAULT_ACCESS,
    AX210_WAIT_STOP,
    AX210_WAIT_STOP_RESET,
} ax210_step_t;

// The network worker owns the device. Shutdown closes this gate before
// waiting, so a late startup cannot enable DMA after shutdown observes safe.
typedef enum {
    AX210_DMA_OPEN,
    AX210_DMA_ACTIVE,
    AX210_DMA_STOP_REQUESTED,
    AX210_DMA_SAFE,
    AX210_DMA_UNSAFE,
} ax210_dma_gate_t;

char kWifiMode[AX210_MODE_SIZE];
char kWifiSSID[AX210_SSID_MAX + 2];
char kWifiCountry[4];
bool kWifiIndoor, kWifiCompat, kWifiPhyTest;
static ax210_fw_image_t s_firmware;
static const pci_device_t *s_board;
static volatile uint32_t *s_mmio;
static uint8_t s_pm_cap, s_exp_cap;
static uint8_t s_entry_pm = UINT8_MAX;
static uint16_t s_entry_command;
static uint32_t s_hw, s_rf;
static uint64_t s_deadline, s_access_earliest;
static ax210_step_t s_step;
static ax210_dma_gate_t s_dma_gate;
static bool s_shutdown, s_recover_link;
static unsigned s_reconnect_delay;
static unsigned s_high_join_failures;
static struct {
    bool pending;
    uint8_t bssid[6];
} s_legacy_retry;

typedef enum { PHY_AUTO, PHY_LEGACY, PHY_WMM, PHY_HT20, PHY_HT20_RX2, PHY_HT20_PHY, PHY_HT40, PHY_RX_BA, PHY_RX_BA2, PHY_RX_64K } ax210_phy_limit_t;
static ax210_phy_limit_t s_requested_phy;
// knet keeps this across reconnects so a failed BA command cannot cause a retry loop.
static bool s_auto_ba_failed;

static bool ba_trial(ax210_phy_limit_t profile)
{
    return profile == PHY_RX_BA || profile == PHY_RX_BA2 || profile == PHY_RX_64K;
}
static const char *const phy_names[] = {"auto", "legacy", "wmm", "ht20", "ht20-rx2", "ht20-phy", "ht40", "rx-ba", "rx-ba2", "rx-64k"};

static uint64_t s_control_phys, s_rx_phys, s_image_phys, s_pnvm_phys;
static ax210_boot_dma_t *s_dma;
static bool s_msix_requested, s_msix_armed;
static bool s_scan_prepare;
static bool s_assoc_prepare, s_assoc_bind;
static bool s_assoc_queue;
static bool s_assoc_auth, s_assoc_join;
static bool s_wpa2_probe, s_wpa2_handshake, s_wpa2_keys, s_wpa2_rx, s_wpa2_traffic, s_wpa2_live;

#define AX210_EAPOL_INBOX 8u
#define AX210_EAPOL_TX_LIMIT 8u
#define AX210_EAPOL_TX_STRIDE 192u
#define AX210_PROBE_TX_STRIDE 400u
#define AX210_PROBE_TX_LIMIT 3u

// The service only owns the mailbox. Firmware, descriptors and deadlines
// belong to knet. The inbox copies EAPOL bytes out of DMA storage.
static int32_t station_transmit(net_device_t *dev, const void *data, uint16_t length);
static net_operations_t s_wifi_ops = { .transmit = station_transmit };
static net_device_t s_wifi_dev = { .name = "ax2100", .model = "Intel AX210", .mtu = 1500,
                                    .ops = &s_wifi_ops };

#define AX210_LIVE_TX_DEPTH 64u
#define AX210_LIVE_TX_WINDOW 16u
_Static_assert(AX210_MGMT_TFD_COUNT % AX210_LIVE_TX_WINDOW == 0, "DMA windows divide the TX ring");
static struct {
    uint16_t length;
    uint8_t replacements;
    uint8_t bytes[NET_FRAME_MAX];
} s_live_tx[AX210_LIVE_TX_DEPTH];

static unsigned s_live_tx_front, s_live_tx_count;
static uint64_t s_live_tx_full, s_live_tx_radio_errors;

static struct {
    spinlock_t lock;
    const struct task *owner;
    uint64_t generation;
    bool started, associated, assoc_pending, ended, keys_submitted;
    bool port_open, install_group, collecting_tx;
    bool merge_acks;
    uint64_t tx_wake_requests, tx_coalesced, acks_replaced;
    uint16_t outcome;
    unsigned head, count;
    os64_wifi_event_t assoc, rx[AX210_EAPOL_INBOX];
    os64_wifi_reply_t tx;
    os64_wifi_keys_t keys;
} s_station;
static bool s_scan_requested;
static uint32_t s_irq_hw, s_irq_fh, s_irqs, s_rx_irqs;
static struct {
    uint32_t hw, fh;
    uint32_t lmac[5], umac[5]; // valid, ID, and three assertion arguments.
    unsigned tx_next, tx_length;
    uint64_t generation;
    const char *association_step;
    uint8_t group, opcode, index, channel, width;
    bool capture;
} s_fault;
typedef struct {
    uint16_t queue, cursor;
    uint8_t scheduler_queue, tid, reserved[2];
} ax210_ba_tfd_t;

typedef struct {
    uint32_t flags;
    uint8_t station, tx_power, rate_info, retries;
    uint32_t query_bytes;
    uint16_t query_frames, sent, acked, reserved;
    uint32_t airtime, rate;
    uint16_t tfd_count, ratid_count;
} ax210_ba_header_t;

_Static_assert(sizeof(ax210_ba_header_t) == 32, "compressed BA v5 header");
_Static_assert(sizeof(ax210_ba_tfd_t) == 8, "compressed BA v5 TFD");

// Reset after DMA has drained, before starting a new firmware session.
static struct {
    uint16_t rx_cursor, rx_offered;
    uint64_t rx_seen[AX210_RX_COUNT / 64];
    uint32_t last_int, last_fh, iml_reply, boot_stage, ipc_status;
    bool msix_configured;
    bool scan_config_ack;
    bool phy_ack, rlc_ack;
    uint8_t rx_chain_count;
    bool mac_ack, binding_ack;
    bool peer_ack;
    bool session_started, auth_posted, tx_seen, auth_seen;
    bool assoc_posted, assoc_tx_seen, assoc_seen, assoc_beacon_seen;
    bool assoc_peer_ack, assoc_mac_ack;
    bool tlc_ready;
    ax210_phy_limit_t offer_limit;
    bool rx_recycling, rx_next_fragment;
    uint64_t rx_prepared, rx_published, rx_completed;
    uint64_t rx_owned[AX210_RX_COUNT / 64];
    uint64_t pairwise_pn[AX210_RX_TID_COUNT], group_pn[4][AX210_RX_TID_COUNT];
    // Owned by the serialized receive worker. No DMA pointers survive a completion.
    uint16_t split_sequence;
    uint8_t split_tid, split_next;
    uint8_t installed_groups;
    bool rekeying, receiving_beacons;
    uint64_t peer_seen, last_data_ack, radio_check_due;
    unsigned runtime_eapol, consecutive_tx_failures;
    unsigned protected_unicast, protected_group, protected_replays;
    bool pairwise_ack, group_ack, port_opened, key_dma_pending;
    uint8_t key_dma_index;
    unsigned eapol_m2_acked, eapol_m4_acked;
    uint16_t eapol_tx_kind;
    uint32_t probe_xid;
    uint64_t probe_due;
    unsigned probe_sent, probe_acked;
    uint8_t probe_tx_status;
    bool probe_tx_pending, probe_offer, probe_offer_group;
    unsigned live_tx_pending;
    // DEBUG_NET observations since the last accepted live TX completion.
    unsigned ignored_tx, ba_notices;
    unsigned last_ba_bytes;
    ax210_ba_tfd_t last_ba_first_tfd;
    uint16_t ignored_queue;
    uint32_t ignored_cursor;
    struct {
        uint16_t length;
        uint64_t deadline, rx_at_post;
    } live_tx[AX210_LIVE_TX_WINDOW];
    bool live_dhcp_started, live_lease_reported;
    unsigned eapol_rx_mpdus, eapol_keys, eapol_m1;
    uint16_t assoc_status, assoc_aid;
    uint8_t assoc_tx_status;
    unsigned auth_attempts, auth_mpdus, auth_unmatched;
    unsigned auth_round;
    unsigned auth_rx_total, auth_peer_beacons, auth_peer_departures;
    uint16_t auth_departure_reason, link_departure_reason;
    unsigned mgmt_next, data_next;
    uint16_t data_queue;
    bool live_mgmt;
    ax210_station_phy_t phy;
    ax210_ap_phy_t assoc_ap;
    unsigned ba_cursor;
    uint64_t ba_deadline;
    uint64_t ba_command_deadline;
    ax210_addba_t ba_request;
    uint8_t baid;
    bool ba_active, ba_removing, ba_cancel, ampdu_seen, ampdu_toggle;
    uint64_t session_deadline;
    uint16_t country, auth_status;
    uint16_t mcc_notice;
    uint8_t mcc_notice_source;
    bool mcc_refreshed;
    uint8_t tx_status;
    uint16_t mgmt_queue;
    uint16_t queue_reply_id, queue_reply_flags, queue_reply_write, queue_reply_reserved;
    unsigned queue_reply_bytes;
    const ax210_beacon_t *target;
    uint8_t phy_channel;
    bool scan_complete;
    unsigned scan_attempts;
    uint32_t scan_uid;
    uint8_t scan_status;
    unsigned scan_count, scan_dropped;
    unsigned scan_mpdus, scan_beacons;
    ax210_beacon_t scan_results[AX210_SCAN_RESULT_MAX];
    ax210_alive_t alive;
    ax210_pnvm_t selected_pnvm;
    uint32_t pnvm_version, pnvm_bytes, pnvm_status;
    uint16_t next_command;
    uint8_t expected_group, expected_opcode;
    unsigned command_replies;
    uint8_t last_rx_group, last_rx_opcode, last_rx_queue, last_rx_index;
    bool init_complete_seen, bt_config_ack;
    uint8_t mac[6];
    ax210_nvm_info_t nvm;
    ax210_mcc_info_t mcc;
    uint32_t scan_channels;
    bool retry_join, legacy_retry;
    const char *band_reason;
} link = { .scan_status = UINT8_MAX, .pnvm_status = UINT32_MAX };
static const char *s_stop_phase, *s_stop_reason;

// Knet formats privately. Sysfs copies a complete published snapshot under the lock.
static char s_boot_report[2048] = "phase: disabled\n";
static char s_work_report[AX210_SCAN_REPORT_SIZE];
static char s_published_report[AX210_SCAN_REPORT_SIZE];
static spinlock_t s_report_lock;

static void publish_report(const char *report)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_report_lock);
    memcpy(s_published_report, report, strlen(report) + 1);
    spinlock_release_irqrestore(&s_report_lock, flags);
}

static void enter_step(ax210_step_t step, unsigned delay_us);
static void offer_rx(uint16_t count);
static void install_station_key(bool group);
static bool post_protected_discover(void);
static void service_live_link(void);

static const pci_device_t *find_board(const pci_device_t *devices, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        const pci_device_t *dev = &devices[i];
        if (dev->vendor == AX210_VENDOR_INTEL && dev->device == AX210_DEVICE &&
            dev->subvendor == AX210_VENDOR_INTEL && dev->subdevice == AX210_SUBDEVICE)
            return dev;
    }
    return NULL;
}

static uint64_t bar_address(uint32_t low, uint32_t high)
{
    if ((low & 7) != 4)
        return 0;
    uint64_t bar = ((uint64_t)high << 32) | (low & ~0xfull);
    if (bar % PAGE_SIZE != 0 || bar > UINT64_MAX - kHHDMOffset - (AX210_BAR_BYTES - 1))
        return 0;
    return bar;
}

static uint32_t pci_read(uint16_t offset)
{
    return readPCIRegister(s_board->busNo, s_board->deviceNo, s_board->funcNo, offset);
}

static void pci_write(uint16_t offset, uint32_t value)
{
    writePCIRegister(s_board->busNo, s_board->deviceNo, s_board->funcNo, offset, value);
}

static uint8_t pci_cap(uint8_t id)
{
    return pci_find_capability(s_board->busNo, s_board->deviceNo, s_board->funcNo, id);
}

static bool disable_message_irq(uint8_t cap_id, uint32_t enable_bit)
{
    uint8_t cap = pci_cap(cap_id);
    if (cap == 0)
        return true;
    uint32_t value = pci_read(cap);
    if (value == UINT32_MAX)
        return false;
    if ((value & enable_bit) != 0)
        pci_write(cap, value & ~enable_bit);
    return (pci_read(cap) & enable_bit) == 0;
}

static uint32_t csr_read(unsigned offset)
{
    return s_mmio[offset / sizeof(uint32_t)];
}

// Each site has one writer (the BSP worker or the AX210 interrupt handler).
// The fences keep the volatile device load between the two TSC samples.
typedef struct {
    uint64_t reads, cycles, max_cycles;
} ax210_read_timing_t;

static ax210_read_timing_t s_radio_time, s_irq_fh_time, s_irq_hw_time;
typedef enum { AX210_RATE_AUTO, AX210_RATE_BASIC, AX210_RATE_54 } ax210_rate_policy_t;
static ax210_rate_policy_t s_rate_policy = AX210_RATE_AUTO;
static const char *const rate_names[] = { "auto", "basic", "54" };
static uint64_t s_auto_posts, s_success_by_rate[12];
static uint64_t s_rate54_frames;
static uint64_t s_feedback_reports, s_no_ack_attempts, s_ba_reclaimed;
static uint32_t s_last_rate_flags, s_last_rx_rate_flags;
static uint64_t s_ht_success, s_vht_success;
// Boot-wide DEBUG_NET counters for protected unicast data from our AP.
// Fragmented DMA buffers are counted separately before the peer is known.
// Only knet accesses the payload storage. Start clears the slot metadata
// for a fresh agreement before the new BAID can admit data.
static ax210_reorder_t s_order;
static uint64_t s_ba_starts, s_ba_rejects, s_ba_stops, s_ba_ordered, s_ba_ignored, s_ba_releases;
static uint64_t s_ampdu_runs, s_ampdu_descriptors;
static uint64_t s_addba_seen, s_addba_busy, s_addba_posted;
static uint32_t s_last_addba, s_addba_tid_mask, s_rx_tid_mask;
static uint64_t s_rx_ampdu, s_rx_legacy, s_rx_other, s_rx_mcs[2][8], s_rx_width[4], s_rx_nss2;
static uint64_t s_split_accepted, s_split_invalid, s_split_first, s_split_last;
static uint64_t s_ccmp_rx[AX210_CCMP_OK + 1], s_rx_retry, s_rx_retry_decoded, s_rx_key_drop;
static uint64_t s_rx_equal_pn, s_rx_older_pn, s_rx_fragment_buffers;
static uint64_t s_rx_crc_errors, s_rx_overrun_errors;

static inline uint64_t ordered_tsc(void)
{
    uint32_t low, high;
    __asm__ volatile("lfence\n\trdtsc\n\tlfence" : "=a"(low), "=d"(high) :: "memory");
    return ((uint64_t)high << 32) | low;
}

static uint32_t timed_csr_read(unsigned offset, ax210_read_timing_t *timing)
{
    if (!(kDebugLevel & DEBUG_NET))
        return csr_read(offset);
    uint64_t start = ordered_tsc();
    uint32_t value = csr_read(offset);
    uint64_t cycles = ordered_tsc() - start;
    __atomic_add_fetch(&timing->cycles, cycles, __ATOMIC_RELAXED);
    if (cycles > __atomic_load_n(&timing->max_cycles, __ATOMIC_RELAXED))
        __atomic_store_n(&timing->max_cycles, cycles, __ATOMIC_RELAXED);
    __atomic_add_fetch(&timing->reads, 1, __ATOMIC_RELAXED);
    return value;
}

static void csr_write(unsigned offset, uint32_t value)
{
    s_mmio[offset / sizeof(uint32_t)] = value;
}

static void csr_write_byte(unsigned offset, uint8_t value)
{
    ((volatile uint8_t *)s_mmio)[offset] = value;
}

static bool csr_set(unsigned offset, uint32_t flags)
{
    uint32_t value = csr_read(offset);
    if (value == UINT32_MAX)
        return false;
    csr_write(offset, value | flags);
    return true;
}

static unsigned station_tx_channels(void)
{
    if (link.country == 0 || (link.mcc.mcc != AX210_MCC_WORLD && link.mcc.mcc != link.country))
        return 0;
    // A managed join addresses an AP heard during the passive survey. In
    // a resolved country the LAR response supplies its 20 MHz permission.
    // ACTIVE governs probe transmission. Keep the strict default until the
    // firmware resolves the installation country.
    uint32_t high = 0;
    if (s_wpa2_live) {
        if (link.mcc.mcc == link.country)
            high = link.nvm.scan_5g & link.mcc.width_20_5g;
        else
            high = link.nvm.active_20_5g & link.mcc.active_20_5g;
    }
    if (!kWifiIndoor)
        high &= ~(link.nvm.indoor_5g | link.mcc.indoor_5g);
    return high | (link.nvm.tx_20_2g & link.mcc.tx_20_2g & AX210_US_CA_2G_MASK);
}

static void write_report(char *report, size_t capacity, const char *phase, const char *reason)
{
    const pci_device_t *dev = s_board;
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    bool port_open = s_station.port_open;
    uint64_t generation = s_station.generation;
    spinlock_release_irqrestore(&s_station.lock, flags);
    snprintf(report, capacity,
             "phase: %s\n"
             "reason: %s\n"
             "generation: %lu\n"
             "pci: %02x:%02x.%u 8086:2725 subsystem 8086:0024 rev %02x\n"
             "pci_entry: command=0x%04x pm_state=%u\n"
             "registers: hw_rev=0x%08x rf_id=0x%08x\n"
             "embedded_firmware: %u.%08x.%u\n"
             "sections: lmac=%lu umac=%lu paging=%lu iml=%lu\n"
             "interrupt_mode: %s\n"
             "msix: irqs=%u rx_irqs=%u\n"
             "boot_status: csr=0x%08x fh=0x%08x iml=0x%08x stage=0x%08x ipc=0x%08x rx=%u\n"
             "alive: status=0x%04x lmac=%u.%08x umac=%u.%08x sku=%08x/%08x/%08x pnvm_match=%08x\n"
             "pnvm: bytes=%u status=0x%08x\n"
             "commands: replies=%u last_group=0x%02x last_opcode=0x%02x init_complete=%u bt_config=%u\n"
             "last_rx: group=0x%02x opcode=0x%02x queue=0x%02x index=%u\n"
             "nvm: version=0x%04x sku=0x%08x channels=%u valid=%u lar=%u tx=0x%x rx=0x%x\n"
             "scan_config: ack=%u mcc=0x%04x status=%u nvm_2g=0x%04x mcc_2g=0x%04x eligible_2g=0x%04x\n"
             "band: %s\nband_selection: %s\nscan_5g: 0x%03x tx_20_5g: 0x%03x\n"
             "profile_5g: indoor=%u nvm_active20=0x%03x nvm_width20=0x%03x mcc_active20=0x%03x "
             "mcc_width20=0x%03x indoor_only=0x%03x\n"
             "firmware_active_2g: 0x%04x\n"
             "scan: status=%u bss=%u dropped=%u mpdus=%u beacons=%u\n"
             "scan_attempts: %u\n"
             "station_prepare: channel=%u phy=%u rlc=%u mac=%u binding=%u\n"
             "station_queue: peer=%u queue=%u\n"
             "firmware_rate_table: %s\n"
             "station_queue_reply: bytes=%u id=%u flags=0x%04x write=%u reserved=0x%04x\n"
             "station_auth: country=0x%04x tx_20_2g=0x%04x session=%u sent=%u tx_seen=%u tx_status=0x%02x reply=%u status=%u\n"
             "station_mcc_notice: country=0x%04x source=%u refreshed=%u\n"
             "station_auth_rx: attempts=%u auth_mpdus=%u unmatched=%u\n"
             "auth_round: %u\n"
             "auth_radio: rx=%u peer_beacons=%u peer_departures=%u reason=%u\n"
             "station_assoc: sent=%u tx_seen=%u tx_status=0x%02x reply=%u status=%u aid=%u beacon=%u peer=%u mac=%u\n"
             "station_eapol: key_frames=%u message1=%u rx_mpdus=%u message2_tx=%u message4_tx=%u\n"
             "station_keys: pairwise_ack=%u group_ack=%u port_opened=%u data_port=%s\n"
             "station_rx: completed=%lu recycled=%lu wraps=%lu unicast=%u group=%u replay=%u\n"
             "station_probe: discover=%u tx_ack=%u tx_status=0x%02x offer=%s\n"
             "link_departure_reason: %u\n"
             "mac: %02x:%02x:%02x:%02x:%02x:%02x\n",
             phase, reason, (unsigned long)generation, dev->busNo, dev->deviceNo, dev->funcNo, dev->revisionID,
             s_entry_command, s_entry_pm, s_hw, s_rf, s_firmware.api, s_firmware.build,
             s_firmware.revision,
             (unsigned long)s_firmware.groups[AX210_FW_LMAC].count,
             (unsigned long)s_firmware.groups[AX210_FW_UMAC].count,
             (unsigned long)s_firmware.groups[AX210_FW_PAGING].count,
             (unsigned long)s_firmware.loader.length,
             link.msix_configured ? "msix" : s_msix_requested ? "msix-unavailable" : "polled",
             __atomic_load_n(&s_irqs, __ATOMIC_RELAXED),
             __atomic_load_n(&s_rx_irqs, __ATOMIC_RELAXED),
             link.last_int, link.last_fh, link.iml_reply, link.boot_stage, link.ipc_status, link.rx_cursor,
             link.alive.status, link.alive.lmac_major, link.alive.lmac_minor,
             link.alive.umac_major, link.alive.umac_minor, link.alive.sku[0], link.alive.sku[1],
             link.alive.sku[2], link.pnvm_version, link.pnvm_bytes, link.pnvm_status,
             link.command_replies, link.expected_group, link.expected_opcode, (unsigned)link.init_complete_seen,
             (unsigned)link.bt_config_ack,
             link.last_rx_group, link.last_rx_opcode, link.last_rx_queue, link.last_rx_index,
             link.nvm.version, link.nvm.sku_flags, link.nvm.channels, link.nvm.valid_channels, link.nvm.lar_enabled,
             link.nvm.tx_chains, link.nvm.rx_chains,
             (unsigned)link.scan_config_ack, link.mcc.mcc, link.mcc.status,
             link.nvm.channels_2g, link.mcc.channels_2g, link.scan_channels & AX210_LOW_BAND_MASK,
             !link.phy_channel ? "none" : link.phy_channel <= AX210_CHANNEL_2G_COUNT ? "2.4 GHz" : "5 GHz",
             link.band_reason ? link.band_reason : "pending", link.scan_channels >> AX210_CHANNEL_2G_COUNT,
             station_tx_channels() >> AX210_CHANNEL_2G_COUNT,
             (unsigned)kWifiIndoor, link.nvm.active_20_5g >> AX210_CHANNEL_2G_COUNT,
             link.nvm.width_20_5g >> AX210_CHANNEL_2G_COUNT,
             link.mcc.active_20_5g >> AX210_CHANNEL_2G_COUNT, link.mcc.width_20_5g >> AX210_CHANNEL_2G_COUNT,
             (link.nvm.indoor_5g | link.mcc.indoor_5g) >> AX210_CHANNEL_2G_COUNT,
             link.nvm.active_2g & link.mcc.active_2g,
             link.scan_status, link.scan_count, link.scan_dropped, link.scan_mpdus, link.scan_beacons,
             link.scan_attempts,
             link.phy_channel, (unsigned)link.phy_ack, (unsigned)link.rlc_ack,
             (unsigned)link.mac_ack, (unsigned)link.binding_ack,
             (unsigned)link.peer_ack, link.mgmt_queue,
             link.tlc_ready ? "configured" : "unconfigured",
             link.queue_reply_bytes, link.queue_reply_id, link.queue_reply_flags,
             link.queue_reply_write, link.queue_reply_reserved,
             link.country, station_tx_channels() & AX210_LOW_BAND_MASK,
             (unsigned)link.session_started, (unsigned)link.auth_posted, (unsigned)link.tx_seen,
             link.tx_status, (unsigned)link.auth_seen, link.auth_status,
             link.mcc_notice, link.mcc_notice_source, (unsigned)link.mcc_refreshed,
             link.auth_attempts, link.auth_mpdus, link.auth_unmatched, link.auth_round,
             link.auth_rx_total, link.auth_peer_beacons, link.auth_peer_departures, link.auth_departure_reason,
             (unsigned)link.assoc_posted, (unsigned)link.assoc_tx_seen, link.assoc_tx_status,
             (unsigned)link.assoc_seen, link.assoc_status, link.assoc_aid, (unsigned)link.assoc_beacon_seen,
             (unsigned)link.assoc_peer_ack, (unsigned)link.assoc_mac_ack,
             link.eapol_keys, link.eapol_m1, link.eapol_rx_mpdus, link.eapol_m2_acked, link.eapol_m4_acked,
             (unsigned)link.pairwise_ack, (unsigned)link.group_ack, (unsigned)link.port_opened,
             port_open ? "open" : "closed",
             (unsigned long)(link.rx_recycling ? link.rx_completed : link.rx_cursor),
             (unsigned long)(link.rx_recycling ? link.rx_published - link.rx_offered : 0),
             (unsigned long)(link.rx_recycling ? link.rx_completed / AX210_RX_COUNT : 0),
             link.protected_unicast, link.protected_group, link.protected_replays,
             link.probe_sent, link.probe_acked, link.probe_tx_status,
             link.probe_offer ? (link.probe_offer_group ? "group" : "unicast") : "none",
             link.link_departure_reason,
             link.mac[0], link.mac[1], link.mac[2], link.mac[3], link.mac[4], link.mac[5]);
    if ((s_fault.hw | s_fault.fh) != 0 && (s_fault.generation == generation || (kDebugLevel & DEBUG_NET))) {
        size_t used = strlen(report);
        snprintf(report + used, capacity - used,
                 "fault_irq: hw=0x%08x fh=0x%08x tx_next=%u tx_pending=%u\n"
                 "fault_fw: lmac=0x%08x/%u data=%08x,%08x,%08x umac=0x%08x/%u data=%08x,%08x,%08x\n",
                 s_fault.hw, s_fault.fh, s_fault.tx_next, s_fault.tx_length,
                 s_fault.lmac[1], s_fault.lmac[0], s_fault.lmac[2], s_fault.lmac[3], s_fault.lmac[4],
                 s_fault.umac[1], s_fault.umac[0], s_fault.umac[2], s_fault.umac[3], s_fault.umac[4]);
        if (kDebugLevel & DEBUG_NET) {
            used = strlen(report);
            snprintf(report + used, capacity - used,
                     "fault_context: generation=%lu stage=%s last_command=%02x:%02x index=%u channel=%u width_mhz=%u\n",
                     (unsigned long)s_fault.generation, s_fault.association_step,
                     s_fault.group, s_fault.opcode, s_fault.index, s_fault.channel, s_fault.width);
        }
    }
}

static const char *beacon_incompatibility(const ax210_beacon_t *bss)
{
    if (bss->channel_switch)
        return "channel-switch";
    if (bss->ssid_length == 0)
        return "hidden-ssid";
    if (bss->legacy_rates == 0 || bss->basic_rates == 0 || bss->unsupported_basic_rate)
        return "legacy-rates";
    if (bss->rsn && !bss->rsn_valid)
        return "malformed-rsn";
    if (!bss->privacy || !bss->wpa2_psk_ccmp)
        return "security";
    if (bss->pmf_required)
        return "pmf-required";
    return NULL;
}

static void append_scan_results(char *report, size_t capacity)
{
    static const char hex[] = "0123456789abcdef";
    size_t used = strlen(report);
    // Put the selected AP ahead of the scan list even on a crowded channel.
    if (link.target && used < capacity) {
        const ax210_ap_phy_t *phy = &link.target->phy;
        int wrote = snprintf(report + used, capacity - used,
                             "station_data: mode=%s width_mhz=%u qos_queue=%u management_queue=%u\n"
                             "rx_profile: rx_two=%u ampdu_64k=%u\n"
                             "ap_advertised: wmm_params=%u ht=%u vht=%u width_mhz=%s invalid=0x%02x\n",
                             link.assoc_mac_ack ? (link.phy.mode == 2 ? "VHT" : link.phy.mode ? "HT" : "legacy") : "pending",
                             link.assoc_mac_ack ? 20u << link.phy.width : 0, link.data_queue, link.mgmt_queue,
                             link.phy.rx_two, link.phy.ampdu_64k,
                             !!(phy->present & AX210_AP_WMM), !!(phy->present & AX210_AP_HT_CAP),
                             !!(phy->present & AX210_AP_VHT_CAP), ax210_ap_width(link.target), phy->invalid);

        if (wrote < 0 || (size_t)wrote >= capacity - used) {
            report[used] = 0;
            return;
        }
        used += (size_t)wrote;
    }
    if (link.target && (kDebugLevel & DEBUG_NET) && used < capacity) {
        const ax210_ap_phy_t *phy = &link.target->phy;
        int wrote = snprintf(report + used, capacity - used,
                             "rx_chain_count: %u\n"
                             "wide_profile_5g: nvm40=0x%03x nvm80=0x%03x mcc40=0x%03x mcc80=0x%03x mcc_cap=0x%04x\n"
                             "ap_channels: ht_primary=%u ht_secondary=%u vht_width_code=%u center0=%u center1=%u\n"
                             "ap_rates: ht_rx_mcs_0_7=0x%02x ht_rx_mcs_8_15=0x%02x vht_rx_map=0x%04x vht_tx_map=0x%04x\n"
                             "ap_vht_basic: present=%u map=0x%04x unsupported=%u\n",
                             link.rx_chain_count, link.nvm.wide_5g.mhz40 >> AX210_CHANNEL_2G_COUNT, link.nvm.wide_5g.mhz80 >> AX210_CHANNEL_2G_COUNT,
                             link.mcc.wide_5g.mhz40 >> AX210_CHANNEL_2G_COUNT, link.mcc.wide_5g.mhz80 >> AX210_CHANNEL_2G_COUNT, link.mcc.capabilities,
                             (phy->present & AX210_AP_HT_OP) ? phy->ht_primary : 0,
                             (phy->present & AX210_AP_HT_OP) ? phy->ht_operation & 3u : 0,
                             (phy->present & AX210_AP_VHT_OP) ? phy->vht_width : 0,
                             (phy->present & AX210_AP_VHT_OP) ? phy->center0 : 0,
                             (phy->present & AX210_AP_VHT_OP) ? phy->center1 : 0,
                             (phy->present & AX210_AP_HT_CAP) ? phy->ht_rx_mcs[0] : 0,
                             (phy->present & AX210_AP_HT_CAP) ? phy->ht_rx_mcs[1] : 0,
                             (phy->present & AX210_AP_VHT_CAP) ? phy->vht_rx_mcs : 0xffff,
                             (phy->present & AX210_AP_VHT_CAP) ? phy->vht_tx_mcs : 0xffff,
                             !!(phy->present & AX210_AP_VHT_OP),
                             (phy->present & AX210_AP_VHT_OP) ? phy->vht_basic_mcs : 0,
                             !!(phy->present & AX210_AP_VHT_OP) && phy->unsupported_vht_basic);
        if (wrote < 0 || (size_t)wrote >= capacity - used) {
            report[used] = 0;
            return;
        }
        used += (size_t)wrote;
    }
    for (unsigned i = 0; i < link.scan_count && used < capacity; ++i) {
        const ax210_beacon_t *bss = &link.scan_results[i];
        char name[4 * sizeof(bss->ssid) + 1];
        size_t end = 0;
        for (unsigned j = 0; j < bss->ssid_length; ++j) {
            uint8_t c = bss->ssid[j];
            if (c >= ' ' && c <= '~' && c != '"' && c != '\\') {
                name[end++] = c;
            } else {
                name[end++] = '\\';
                name[end++] = 'x';
                name[end++] = hex[c >> 4];
                name[end++] = hex[c & 15u];
            }
        }
        name[end] = '\0';
        const uint8_t *mac = bss->bssid;
        const char *security = bss->rsn ? "rsn" : bss->privacy ? "privacy" : "open";
        const char *pmf = bss->pmf_required ? "required" : bss->pmf_capable ? "optional" : "none";
        const char *incompatible = beacon_incompatibility(bss);
        int wrote = snprintf(report + used, capacity - used,
                             "bss: %02x:%02x:%02x:%02x:%02x:%02x channel=%u signal_dbm=%d security=%s ssid=\"%s\" "
                             "rates=0x%03x basic=0x%03x wpa2_psk_ccmp=%u pmf=%s assoc_check=%s selected=%u\n",
                             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                             bss->channel, bss->signal_dbm, security, name,
                             bss->legacy_rates, bss->basic_rates, (unsigned)bss->wpa2_psk_ccmp,
                             pmf, incompatible != NULL ? incompatible : "compatible", (unsigned)(bss == link.target));
        if (wrote < 0 || (size_t)wrote >= capacity - used) {
            report[used] = '\0';
            return;
        }
        used += (size_t)wrote;
    }
}

bool ax210_wants_uplink(void)
{
    return strcmp(kWifiMode, "dhcp") == 0;
}

// A cumulative ACK can supersede the preceding one while it still belongs
// to the mailbox. Exclude options, fragments, window closure, control flags,
// payloads and any change of flow or sequence. Compare padded Ethernet input.
static bool advancing_ack(const uint8_t *old, const uint8_t *next)
{
    if (memcmp(old, next, ETH_HDR_LEN) || net_read16(old + 12) != ETH_TYPE_IPV4)
        return false;
    const uint8_t *a = old + ETH_HDR_LEN, *b = next + ETH_HDR_LEN;
    if (a[0] != 0x45 || a[9] != IPV4_PROTO_TCP || net_read16(a + 2) != IPV4_HDR_MIN + TCP_HDR_MIN ||
        (net_read16(a + 6) & ~0x4000u) || memcmp(a, b, 4) || memcmp(a + 6, b + 6, 4) ||
        memcmp(a + 12, b + 12, 16)) // Both addresses, both ports and TCP sequence.
        return false;
    a += IPV4_HDR_MIN;
    b += IPV4_HDR_MIN;
    if (net_read16(a + 12) != (0x5000u | TCP_ACK) || net_read16(b + 12) != (0x5000u | TCP_ACK) ||
        !net_read16(a + 14) || !net_read16(b + 14))
        return false;
    uint32_t progress = net_read32(b + 8) - net_read32(a + 8);
    return progress && progress < 0x80000000u;
}

// Under the station lock. Keep a preceding ACK as evidence that the tail
// itself advanced, so the last member of a duplicate train survives.
// Bound thinning to four submissions per entry and leave short bursts alone.
static bool merge_pending_ack(const void *data, uint16_t length)
{
    if (length != ETH_MIN_FRAME || s_live_tx_count < 4 || !s_station.merge_acks)
        return false;
    unsigned tail = (s_live_tx_front + s_live_tx_count - 1) % AX210_LIVE_TX_DEPTH;
    unsigned prev = (tail + AX210_LIVE_TX_DEPTH - 1) % AX210_LIVE_TX_DEPTH;
    if (s_live_tx[tail].length != length || s_live_tx[prev].length != length ||
        s_live_tx[tail].replacements >= 3 ||
        !advancing_ack(s_live_tx[prev].bytes, s_live_tx[tail].bytes) ||
        !advancing_ack(s_live_tx[tail].bytes, data))
        return false;
    memcpy(s_live_tx[tail].bytes, data, length);
    ++s_live_tx[tail].replacements;
    ++s_station.acks_replaced;
    return true;
}

static int32_t station_transmit(net_device_t *dev, const void *data, uint16_t length)
{
    int32_t result = -1;
    bool wake = false;
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    if (s_station.port_open &&
        length >= ETH_HDR_LEN && length <= NET_FRAME_MAX &&
        memcmp((const uint8_t *)data + 6, dev->mac, 6) == 0) {
        if (merge_pending_ack(data, length)) {
            result = 0;
        } else if (s_live_tx_count == AX210_LIVE_TX_DEPTH) {
            __atomic_add_fetch(&s_live_tx_full, 1, __ATOMIC_RELAXED);
            result = NET_TX_BUSY;
        } else {
            unsigned tail = (s_live_tx_front + s_live_tx_count) % AX210_LIVE_TX_DEPTH;
            s_live_tx[tail].replacements = 0;
            s_live_tx[tail].length = length;
            memcpy(s_live_tx[tail].bytes, data, length);
            // An empty mailbox needs a wake unless knet is already going
            // to check it after RX. Further frames share that first wake or
            // the firmware completion that frees the next TX slot.
            wake = !s_station.collecting_tx && s_live_tx_count == 0;
            if (wake)
                ++s_station.tx_wake_requests;
            else
                ++s_station.tx_coalesced;
            ++s_live_tx_count;
            result = 0;
        }
    }
    if (result != 0)
        __atomic_add_fetch(&dev->tx_errors, 1, __ATOMIC_RELAXED);
    spinlock_release_irqrestore(&s_station.lock, flags);
    if (wake)
        doorbell_ring(&kNetDoorbell);
    return result;
}

bool ax210_station_wants_service(void)
{
    return s_wpa2_handshake && s_mmio != NULL;
}

void ax210_station_bind(struct task *task)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    s_station.owner = task;
    s_station.ended = task == NULL;
    spinlock_release_irqrestore(&s_station.lock, flags);
}

bool ax210_station_owns(const struct task *task)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    bool owns = task != NULL && s_station.owner == task;
    spinlock_release_irqrestore(&s_station.lock, flags);
    return owns;
}

static void station_end_locked(void)
{
    s_station.ended = true;
    s_station.port_open = false;
    s_station.merge_acks = false;
    if (s_wpa2_live) {
        __atomic_store_n(&s_wifi_dev.link_up, false, __ATOMIC_RELEASE);
        s_live_tx_count = 0;
    }
    crypto_wipe(&s_station.keys, sizeof(s_station.keys));
    s_station.tx.length = 0;
    s_station.install_group = false;
    s_station.assoc_pending = false;
    s_station.count = 0;
}

void ax210_station_departed(const struct task *task)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    bool owns = s_station.owner == task;
    if (owns) {
        s_station.owner = NULL;
        station_end_locked();
    }
    spinlock_release_irqrestore(&s_station.lock, flags);
    if (owns)
        doorbell_ring(&kNetDoorbell);
}

int ax210_station_start(const struct task *task)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    bool accepted = s_station.owner == task && !s_station.started && !s_station.ended;
    if (accepted) {
        ++s_station.generation;
        s_station.started = true;
    }
    spinlock_release_irqrestore(&s_station.lock, flags);
    if (accepted)
        doorbell_ring(&kNetDoorbell);
    return accepted ? 0 : -1;
}

int ax210_station_read(const struct task *task, os64_wifi_event_t *event)
{
    int result = 0;
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    if (s_station.owner != task) {
        result = -1;
    } else if (s_station.outcome != 0) {
        *event = (os64_wifi_event_t){
            .generation = s_station.generation,
            .kind = s_station.outcome,
        };
        result = 1;
    } else if (s_station.assoc_pending) {
        *event = s_station.assoc;
        s_station.assoc_pending = false;
        result = 1;
    } else if (s_station.associated && s_station.count != 0) {
        *event = s_station.rx[s_station.head];
        s_station.head = (s_station.head + 1) % AX210_EAPOL_INBOX;
        --s_station.count;
        result = 1;
    }
    spinlock_release_irqrestore(&s_station.lock, flags);
    return result;
}

static uint16_t station_reply_kind(const os64_wifi_reply_t *reply)
{
    const uint8_t *data = reply->data;
    if (reply->length < 99 || reply->length > sizeof(reply->data) ||
        data[0] == 0 || data[0] > 3 || data[1] != 3 ||
        ((data[2] << 8) | data[3]) != reply->length - 4 ||
        data[4] != 2 || ((data[97] << 8) | data[98]) != reply->length - 99)
        return 0;
    uint16_t kind = (data[5] << 8) | data[6];
    if ((kind == 0x010a && reply->length == OS64_WIFI_REPLY_MAX) ||
        ((kind == 0x030a || kind == 0x0302) && reply->length == 99))
        return kind;
    return 0;
}

int ax210_station_send(const struct task *task, const os64_wifi_reply_t *reply,
                       const os64_wifi_keys_t *keys)
{
    uint16_t kind = station_reply_kind(reply);
    if (kind == 0 ||
        (keys != NULL && (keys->group_id > 3 || keys->reserved != 0)))
        return -1;
    int result = -1;
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    bool initial = !s_station.keys_submitted && kind != 0x0302 &&
                   (keys != NULL) == (s_wpa2_keys && kind == 0x030a);
    bool maintenance = s_station.port_open && s_wpa2_live &&
                       (kind == 0x0302 || (kind == 0x030a && keys == NULL));
    if (task != NULL && s_station.owner == task && s_station.associated && !s_station.ended &&
        (initial || maintenance) && s_station.generation == reply->generation) {
        result = 0;
        if (s_station.tx.length == 0) {
            s_station.tx = *reply;
            if (keys != NULL) {
                s_station.install_group = maintenance;
                s_station.keys = *keys;
                s_station.keys_submitted = true;
            }
            result = 1;
        }
    }
    spinlock_release_irqrestore(&s_station.lock, flags);
    if (result == 1)
        doorbell_ring(&kNetDoorbell);
    return result;
}

static void station_associated(void)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    if (!s_station.ended) {
        os64_wifi_event_t *event = &s_station.assoc;
        *event = (os64_wifi_event_t){
            .kind = s_wpa2_keys ? OS64_WIFI_ASSOCIATED_KEYS : OS64_WIFI_ASSOCIATED,
            .generation = s_station.generation,
            .length = link.target->rsne_length, .ssid_length = link.target->ssid_length,
        };
        memcpy(event->station, link.mac, sizeof(event->station));
        memcpy(event->bssid, link.target->bssid, sizeof(event->bssid));
        memcpy(event->ssid, link.target->ssid, event->ssid_length);
        memcpy(event->data, link.target->rsne, event->length);
        s_station.associated = s_station.assoc_pending = true;
    }
    spinlock_release_irqrestore(&s_station.lock, flags);
}

static bool station_queue_eapol(ax210_fw_span_t frame)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    bool queued = s_station.ended || frame.length > OS64_WIFI_EAPOL_MAX;
    if (!s_station.ended && frame.length <= OS64_WIFI_EAPOL_MAX && s_station.count < AX210_EAPOL_INBOX) {
        unsigned tail = (s_station.head + s_station.count) % AX210_EAPOL_INBOX;
        os64_wifi_event_t *event = &s_station.rx[tail];
        *event = (os64_wifi_event_t){
            .kind = OS64_WIFI_EAPOL, .generation = s_station.generation, .length = frame.length,
        };
        memcpy(event->data, frame.data, frame.length);
        ++s_station.count;
        queued = true;
    }
    spinlock_release_irqrestore(&s_station.lock, flags);
    return queued;
}

static void finish(const char *phase, const char *reason)
{
    s_step = AX210_IDLE;
    if (s_wpa2_handshake) {
        uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
        station_end_locked();
        if (strcmp(phase, "station-keys-verified") == 0 || strcmp(phase, "station-rx-observed") == 0 ||
            strcmp(phase, "station-traffic-verified") == 0)
            s_station.outcome = OS64_WIFI_KEYS_VERIFIED;
        else if (strcmp(phase, "station-wpa2-exchanged") == 0)
            s_station.outcome = OS64_WIFI_EXCHANGED;
        else if ((s_recover_link || link.retry_join) &&
                 (strcmp(phase, "failed") == 0 || strcmp(phase, "reassociating") == 0) &&
                 s_station.owner && !__atomic_load_n(&s_shutdown, __ATOMIC_ACQUIRE) &&
                 s_dma == NULL)
            enter_step(AX210_RECONNECT_DELAY, (uint64_t)s_reconnect_delay * 1000000);
        else
            s_station.outcome = OS64_WIFI_ENDED;
        spinlock_release_irqrestore(&s_station.lock, flags);
    }
    write_report(s_work_report, sizeof(s_work_report), s_step == AX210_RECONNECT_DELAY ? "reconnecting" : phase, reason);
    append_scan_results(s_work_report, sizeof(s_work_report));
    publish_report(s_work_report);
    printd(DEBUG_BOOT, "ax210: %s, %s, hw_rev=0x%08x rf_id=0x%08x\n",
           phase, reason, s_hw, s_rf);
    const pci_device_t *dev = s_board;
    if (strcmp(phase, "nvm-ready") == 0) {
        printf("ax210: Intel AX210 at %02x:%02x.%u, firmware %u.%08x.%u, "
               "MAC %02x:%02x:%02x:%02x:%02x:%02x, probe complete\n",
               dev->busNo, dev->deviceNo, dev->funcNo,
               s_firmware.api, s_firmware.build, s_firmware.revision,
               link.mac[0], link.mac[1], link.mac[2], link.mac[3], link.mac[4], link.mac[5]);
    } else if (strcmp(phase, "scan-configured") == 0) {
        printf("ax210: passive scan setup acknowledged, 2.4 GHz channel mask 0x%04x\n",
               link.scan_channels);
    } else if (strcmp(phase, "scan-complete") == 0) {
        printf("ax210: passive 2.4 GHz scan complete, %u BSS%s\n",
               link.scan_count, link.scan_count == 1 ? "" : "s");
    } else if (strcmp(phase, "station-phy-ready") == 0) {
        printf("ax210: 20 MHz station PHY acknowledged on channel %u\n", link.phy_channel);
    } else if (strcmp(phase, "station-bound") == 0) {
        printf("ax210: station MAC binding acknowledged on channel %u\n", link.phy_channel);
    } else if (strcmp(phase, "station-queue-ready") == 0) {
        printf("ax210: station management queue %u acknowledged on channel %u\n", link.mgmt_queue, link.phy_channel);
    } else if (strcmp(phase, "station-authenticated") == 0) {
        printf("ax210: open-system authentication accepted on channel %u\n", link.phy_channel);
    } else if (strcmp(phase, "station-associated") == 0) {
        printf("ax210: associated on channel %u, AID %u, data port closed\n", link.phy_channel, link.assoc_aid);
    } else if (strcmp(phase, "station-eapol-ready") == 0) {
        printf("ax210: WPA2 receive probe complete, message 1 seen %u time(s), data port closed\n", link.eapol_m1);
    } else if (strcmp(phase, "station-wpa2-exchanged") == 0) {
        printf("ax210: WPA2 message 4 TX completed, data port closed\n");
    } else if (strcmp(phase, "station-keys-verified") == 0) {
        printf("ax210: WPA2 key diagnostic complete, data port closed\n");
    } else if (strcmp(phase, "station-rx-observed") == 0) {
        printf("ax210: sustained RX diagnostic complete, %lu ring wraps, %u protected unicast, %u group\n",
               (unsigned long)(link.rx_completed / AX210_RX_COUNT), link.protected_unicast, link.protected_group);
    } else if (strcmp(phase, "station-traffic-verified") == 0) {
        printf("ax210: protected DHCP discover and %s offer verified, data port closed\n",
               link.probe_offer_group ? "group" : "unicast");
    } else if (strcmp(phase, "stopped") != 0) {
        printf("ax210: Intel AX210 at %02x:%02x.%u, %s. %s\n",
               dev->busNo, dev->deviceNo, dev->funcNo, phase, reason);
    }
}

static void enter_step(ax210_step_t step, unsigned delay_us)
{
    s_step = step;
    if (step == AX210_AUTHORIZED)
        link.radio_check_due = 0;
    s_deadline = micros_now() + delay_us;
}

static bool expired(void)
{
    return micros_now() >= s_deadline;
}

static void clear_key_dma(void)
{
    if (link.key_dma_pending) {
        ax210_command_packet_t *packet = &s_dma->command_payloads[link.key_dma_index];
        crypto_wipe(packet->payload, packet->length);
        link.key_dma_pending = false;
    }
}

static void release_dma(void)
{
    clear_key_dma();
    if (s_pnvm_phys != 0)
        free_memory(s_pnvm_phys);
    if (s_image_phys != 0)
        free_memory(s_image_phys);
    if (s_rx_phys != 0)
        free_memory(s_rx_phys);
    if (s_control_phys != 0)
        free_memory(s_control_phys);
    s_pnvm_phys = s_image_phys = s_rx_phys = s_control_phys = 0;
    s_dma = NULL;
}

static size_t dma_rounded(size_t length)
{
    return (length + PAGE_SIZE - 1) & ~(size_t)(PAGE_SIZE - 1);
}

static bool prepare_dma(void)
{
    size_t image_bytes = dma_rounded(s_firmware.loader.length);
    for (unsigned group = 0; group < AX210_FW_GROUP_COUNT; ++group) {
        const ax210_fw_sections_t *sections = &s_firmware.groups[group];
        for (size_t i = 0; i < sections->count; ++i) {
            size_t length = sections->sections[i].length;
            if (length > AX210_IMAGE_LIMIT || image_bytes > AX210_IMAGE_LIMIT - dma_rounded(length))
                return false;
            image_bytes += dma_rounded(length);
        }
    }

    size_t control_size = sizeof(*s_dma) + (s_scan_requested ? PAGE_SIZE : 0);
    if (s_assoc_queue)
        control_size += AX210_MGMT_TFD_COUNT * sizeof(ax210_command_tfd_t) + PAGE_SIZE;
    if (s_wpa2_handshake)
        control_size += PAGE_SIZE;
    if (s_wpa2_live)
        control_size += AX210_LIVE_TX_WINDOW * PAGE_SIZE + AX210_MGMT_TFD_COUNT * sizeof(ax210_command_tfd_t);
    s_control_phys = allocate_memory_try(control_size);
    s_rx_phys = allocate_memory_try(AX210_RX_COUNT * PAGE_SIZE);
    s_image_phys = allocate_memory_try(image_bytes);
    if (s_control_phys == 0 || s_rx_phys == 0 || s_image_phys == 0) {
        release_dma();
        return false;
    }
    s_dma = (ax210_boot_dma_t *)PHYS_TO_VIRT(s_control_phys);
    ax210_gen3_set_rings(s_dma, s_control_phys, s_rx_phys, (uint16_t)s_hw);
    uint8_t *images = (uint8_t *)PHYS_TO_VIRT(s_image_phys);
    memcpy(images, s_firmware.loader.data, s_firmware.loader.length);
    size_t offset = dma_rounded(s_firmware.loader.length);
    for (unsigned group = 0; group < AX210_FW_GROUP_COUNT; ++group) {
        const ax210_fw_sections_t *sections = &s_firmware.groups[group];
        for (size_t i = 0; i < sections->count; ++i) {
            ax210_fw_span_t section = sections->sections[i];
            memcpy(images + offset, section.data, section.length);
            uint64_t address = s_image_phys + offset;
            if (group == AX210_FW_LMAC)
                s_dma->scratch.lmac[i] = address;
            else if (group == AX210_FW_UMAC)
                s_dma->scratch.umac[i] = address;
            else
                s_dma->scratch.paging[i] = address;
            offset += dma_rounded(section.length);
        }
    }
    return true;
}

static void csr_write64(unsigned offset, uint64_t value)
{
    csr_write(offset, (uint32_t)value);
    csr_write(offset + 4, (uint32_t)(value >> 32));
}

static void umac_write(uint32_t offset, uint32_t value)
{
    csr_write(AX210_HBUS_PRPH_WADDR, (offset + AX210_UMAC_OFFSET) | (3u << 24));
    csr_write(AX210_HBUS_PRPH_WDATA, value);
}

static bool configure_msix(void)
{
    uint8_t cap = pci_cap(PCI_CAP_MSIX);
    if (cap == 0)
        return false;
    uint32_t ctrl = pci_read(cap), location = pci_read(cap + 4);
    uint32_t offset = location & ~7u;
    unsigned entries = ((ctrl >> 16) & 0x7ffu) + 1;
    if (ctrl == UINT32_MAX || (location & 7u) != 0 ||
        offset < 0x2000 || offset > AX210_BAR_BYTES ||
        entries * 16u > AX210_BAR_BYTES - offset)
        return false;

    csr_write(AX210_MSIX_FH_MASK, UINT32_MAX);
    csr_write(AX210_MSIX_HW_MASK, UINT32_MAX);
    umac_write(AX210_UREG_CHICK, AX210_CHICK_MSIX);
    csr_write(AX210_MSIX_FH_MASK, UINT32_MAX);
    csr_write(AX210_MSIX_HW_MASK, UINT32_MAX);
    csr_write(AX210_MSIX_FH_CAUSE, UINT32_MAX);
    csr_write(AX210_MSIX_HW_CAUSE, UINT32_MAX);
    csr_write_byte(AX210_MSIX_RX_IVAR, AX210_MSIX_EXPLICIT_ACK);
    csr_write_byte(AX210_MSIX_RX_IVAR + 1, AX210_MSIX_EXPLICIT_ACK);
    // FH DMA channels 0 and 1, S2D and FH error, then ALIVE, RF-kill and both HW-bank errors.
    static const uint8_t causes[] = { 0x00, 0x01, 0x03, 0x05, 0x10, 0x17, 0x29, 0x2d };
    for (size_t i = 0; i < sizeof(causes); ++i)
        csr_write_byte(AX210_MSIX_IVAR + causes[i], AX210_MSIX_EXPLICIT_ACK);

    const pci_device_t *dev = s_board;
    uint8_t bsp = (uint8_t)kCPUs[BSP_CPU].apic.id;
    pci_msix_result_t result = pci_msix_enable_one(dev->busNo, dev->deviceNo, dev->funcNo,
                                                  dev->baseAdd, AX210_MSIX_VECTOR, bsp);
    printd(DEBUG_BOOT, "ax210: MSI-X table BAR %u offset 0x%x, %u entries, entry 0 data 0x%x control 0x%04x\n",
           result.bar, result.offset, result.entries, result.data, result.control_after);
    return result.took;
}

void ax210_isr(void)
{
    if (!__atomic_load_n(&s_msix_armed, __ATOMIC_ACQUIRE))
        return;

    uint32_t fh = timed_csr_read(AX210_MSIX_FH_CAUSE, &s_irq_fh_time);
    uint32_t hw = timed_csr_read(AX210_MSIX_HW_CAUSE, &s_irq_hw_time);
    if (fh != 0)
        csr_write(AX210_MSIX_FH_CAUSE, fh);
    if (hw != 0)
        csr_write(AX210_MSIX_HW_CAUSE, hw);
    if ((fh | hw) != 0) {
        __atomic_fetch_or(&s_irq_fh, fh, __ATOMIC_RELAXED);
        __atomic_fetch_or(&s_irq_hw, hw, __ATOMIC_RELAXED);
        __atomic_add_fetch(&s_irqs, 1, __ATOMIC_RELAXED);
        if (fh != UINT32_MAX && (fh & AX210_MSIX_RX) != 0)
            __atomic_add_fetch(&s_rx_irqs, 1, __ATOMIC_RELAXED);
        doorbell_ring(&kNetDoorbell);
    }
    csr_write(AX210_MSIX_AUTOMASK, 1);
}

static void release_mac_access(void)
{
    uint32_t value = csr_read(AX210_CSR_GP_CTRL);
    if (value != UINT32_MAX)
        csr_write(AX210_CSR_GP_CTRL, value & ~AX210_MAC_ACCESS);
}

static bool clear_bus_master(void)
{
    uint32_t command = pci_read(4);
    if (command == UINT32_MAX)
        return false;
    pci_write(4, (command & 0xffffu) & ~PCI_COMMAND_MASTER);
    return (pci_read(4) & PCI_COMMAND_MASTER) == 0;
}

static void stop_failed(const char *reason)
{
    (void)clear_bus_master();
    // Keep published pages when neither reset nor DMA drain was proved.
    finish("unsafe-stop", reason);
    __atomic_store_n(&s_dma_gate, AX210_DMA_UNSAFE, __ATOMIC_RELEASE);
}

static void request_dma_stop(void)
{
    release_mac_access();
    if (csr_set(AX210_CSR_RESET, AX210_STOP_MASTER))
        enter_step(AX210_WAIT_STOP, 150000);
    else
        stop_failed("unable to request device DMA stop");
}

static void read_firmware_assert(uint32_t address, unsigned data_offset, uint32_t out[5])
{
    if (address < 0x400000 || (address & 3u) != 0 || address > UINT32_MAX - 40u)
        return;
    csr_write(AX210_HBUS_MEM_RADDR, address);
    uint32_t valid = csr_read(AX210_HBUS_MEM_RDATA);
    if (valid == 0 || valid == UINT32_MAX)
        return;
    out[0] = valid;
    out[1] = csr_read(AX210_HBUS_MEM_RDATA);
    csr_write(AX210_HBUS_MEM_RADDR, address + data_offset);
    for (unsigned i = 2; i < 5; ++i)
        out[i] = csr_read(AX210_HBUS_MEM_RDATA);
}

// These are the setup steps eligible for a clean legacy retry.
static const char *qos_setup_step(void)
{
    if (!link.phy.qos)
        return NULL;
    switch (s_step) {
    case AX210_WAIT_ASSOC:        return "association";
    case AX210_WAIT_ASSOC_PHY:    return "phy-modify";
    case AX210_WAIT_ASSOC_RLC:    return "rx-chain-update";
    case AX210_WAIT_ASSOC_PEER:   return "peer-update";
    case AX210_WAIT_ASSOC_BEACON: return "post-association-beacon";
    case AX210_WAIT_ASSOC_MAC:    return "mac-update";
    case AX210_WAIT_DATA_QUEUE:   return "data-queue";
    default:                      return NULL;
    }
}

static void begin_stop(const char *phase, const char *reason)
{
    // A failed live diagnostic must not repeat on each automatic reconnect.
    // Keep a profile change requested by the operator during teardown.
    if (link.port_opened && ba_trial(link.offer_limit)) {
        ax210_phy_limit_t trial = link.offer_limit;
        __atomic_compare_exchange_n(&s_requested_phy, &trial, PHY_AUTO, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    }
    const char *setup = qos_setup_step();
    if (setup && strcmp(phase, "failed") == 0) {
        // Keep the fallback across the DMA stop and rescan. The AP must
        // still pass the new generation's channel and compatibility checks.
        s_legacy_retry.pending = true;
        memcpy(s_legacy_retry.bssid, link.target->bssid, sizeof(s_legacy_retry.bssid));
        link.retry_join = true;
        if (!s_reconnect_delay)
            s_reconnect_delay = 2;
        printd(DEBUG_NET, "ax210: %s at %u MHz on channel %u: %s; retrying with legacy association\n",
               setup, 20u << link.phy.width, link.phy_channel, reason);
    }
    if (s_wpa2_handshake) {
        uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
        station_end_locked();
        spinlock_release_irqrestore(&s_station.lock, flags);
    }
    s_stop_phase = phase;
    s_stop_reason = reason;
    if (link.live_dhcp_started) {
        dhcp_stop_link(&s_wifi_dev);
        tcp_disconnect_device(&s_wifi_dev);
        link.live_dhcp_started = false;
    }
    if (s_step == AX210_AUTHORIZED) {
        write_report(s_work_report, sizeof(s_work_report), "station-closing",
                     "controlled port closed, stopping DMA");
        append_scan_results(s_work_report, sizeof(s_work_report));
        publish_report(s_work_report);
    }
    __atomic_store_n(&s_dma_gate, AX210_DMA_STOP_REQUESTED, __ATOMIC_RELEASE);
    link.iml_reply = csr_read(AX210_CSR_IML_REPLY);
    link.boot_stage = __atomic_load_n(&s_dma->peripheral_info[0], __ATOMIC_RELAXED);
    link.ipc_status = __atomic_load_n(&s_dma->peripheral_info[1], __ATOMIC_RELAXED);
    csr_write(AX210_CSR_INT_MASK, 0);
    if (s_msix_requested) {
        // Both this worker and the handler use the BSP. Close the handler
        // before masking, so an interrupt already in the LAPIC cannot rearm it.
        __atomic_store_n(&s_msix_armed, false, __ATOMIC_RELEASE);
        csr_write(AX210_MSIX_FH_MASK, UINT32_MAX);
        csr_write(AX210_MSIX_HW_MASK, UINT32_MAX);
        if (!disable_message_irq(PCI_CAP_MSIX, PCI_MSIX_ENABLE)) {
            stop_failed("could not disable PCI MSI-X before reset");
            return;
        }
    }
    if (s_fault.capture) {
        s_fault.capture = false;
        if (csr_set(AX210_CSR_GP_CTRL, AX210_MAC_ACCESS)) {
            s_access_earliest = micros_now() + 2;
            enter_step(AX210_WAIT_FAULT_ACCESS, 10000);
            return;
        }
    }
    request_dma_stop();
}

static void begin_firmware(void)
{
    if (!prepare_dma()) {
        finish("failed", "could not allocate Gen3 firmware and RX buffers");
        return;
    }
    if (!csr_set(AX210_CSR_SHADOW, 0x800fffffu) ||
        !csr_set(AX210_CSR_GP_CTRL, AX210_MAC_ACCESS)) {
        release_dma();
        finish("failed", "could not request firmware register access");
        return;
    }
    s_access_earliest = micros_now() + 2;
    enter_step(AX210_WAIT_ACCESS, 150000);
}

static void start_firmware(void)
{
    ax210_dma_gate_t expected = AX210_DMA_OPEN;
    if (!__atomic_compare_exchange_n(&s_dma_gate, &expected, AX210_DMA_ACTIVE,
                                      false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        release_mac_access();
        release_dma();
        finish("stopped", "shutdown closed firmware startup");
        return;
    }

    if (s_msix_requested) {
        link.msix_configured = configure_msix();
        if (!link.msix_configured) {
            begin_stop("failed", "could not configure AX210 MSI-X entry zero");
            return;
        }
    } else {
        // Select the legacy cause registers with PCI IRQ delivery disabled.
        umac_write(AX210_UREG_CHICK, AX210_CHICK_MSI);
        csr_write(AX210_CSR_INT_MASK, 0);
        csr_write(AX210_CSR_INT, UINT32_MAX);
        csr_write(AX210_CSR_FH_INT, UINT32_MAX);
    }
    // Clear the uCode/host handshake flags. Hardware RF-kill is independent.
    csr_write(AX210_CSR_UCODE_CLR, (1u << 1) | (1u << 2));
    csr_write_byte(4, 0x40); // Interrupt coalescing byte.
    csr_write(AX210_CSR_LTR, AX210_BOOT_LTR);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    csr_write64(AX210_CSR_CONTEXT, s_control_phys);
    csr_write64(AX210_CSR_IML, s_image_phys);
    csr_write(AX210_CSR_IML_SIZE, (uint32_t)s_firmware.loader.length);
    if (!csr_set(AX210_CSR_HW_IF, AX210_CONTEXT_AUTO_BOOT)) {
        begin_stop("failed", "could not program automatic firmware boot");
        return;
    }

    uint32_t command = pci_read(4);
    if (command == UINT32_MAX || (command & (PCI_COMMAND_MEM | PCI_COMMAND_MASTER)) != PCI_COMMAND_MEM) {
        begin_stop("failed", "PCI command changed before firmware start");
        return;
    }
    pci_write(4, (command & 0xffffu) | PCI_COMMAND_MASTER);
    command = pci_read(4);
    if (command == UINT32_MAX || (command & PCI_COMMAND_MASTER) == 0) {
        begin_stop("failed", "PCI bus mastering did not enable for firmware download");
        return;
    }
    if (link.msix_configured) {
        __atomic_store_n(&s_msix_armed, true, __ATOMIC_RELEASE);
        csr_write(AX210_MSIX_AUTOMASK, 1);
        csr_write(AX210_MSIX_FH_MASK, ~AX210_MSIX_FH_EVENTS);
        csr_write(AX210_MSIX_HW_MASK, ~(AX210_INT_ALIVE | AX210_MSIX_RF_KILL | AX210_INT_FW_ERROR | AX210_INT_HW_ERROR));
    } else {
        csr_write(AX210_CSR_INT_MASK, AX210_INT_ALIVE | (1u << 31)); // ALIVE and FH RX.
    }
    umac_write(AX210_UREG_INIT_RUN, 1);
    release_mac_access();
    write_report(s_work_report, sizeof(s_work_report), "waiting-alive", "firmware loader started");
    publish_report(s_work_report);
    enter_step(AX210_WAIT_ALIVE, 2000000);
}

static void begin_pnvm(void)
{
    size_t length = (uintptr_t)ax210_pnvm_end - (uintptr_t)ax210_pnvm_start;
    if (s_firmware.fragmented_pnvm ||
        ax210_pnvm_select(ax210_pnvm_start, length, link.alive.sku, AX210_MAC_TYPE_TY,
                          AX210_RF_TYPE_GF, &link.selected_pnvm) != AX210_FW_OK) {
        begin_stop("failed", "no supported PNVM layout for the ALIVE SKU");
        return;
    }
    link.pnvm_version = link.selected_pnvm.version;

    const ax210_fw_sections_t *image = &link.selected_pnvm.image;
    size_t bytes = 0;
    for (size_t i = 0; i < image->count; ++i) {
        if (image->sections[i].length > AX210_PNVM_LIMIT - bytes) {
            begin_stop("failed", "PNVM image exceeds the boot limit");
            return;
        }
        bytes += image->sections[i].length;
    }
    s_pnvm_phys = allocate_memory_try(dma_rounded(bytes));
    if (s_pnvm_phys == 0) {
        begin_stop("failed", "could not allocate PNVM DMA memory");
        return;
    }
    uint8_t *dst = (uint8_t *)PHYS_TO_VIRT(s_pnvm_phys);
    for (size_t i = 0; i < image->count; ++i) {
        memcpy(dst, image->sections[i].data, image->sections[i].length);
        dst += image->sections[i].length;
    }
    link.pnvm_bytes = bytes;
    if (!csr_set(AX210_CSR_GP_CTRL, AX210_MAC_ACCESS)) {
        begin_stop("failed", "could not request MAC access for PNVM");
        return;
    }
    // Keep the MAC awake through PNVM and the bounded init command sequence.
    s_access_earliest = micros_now() + 2;
    enter_step(AX210_WAIT_PNVM_ACCESS, 150000);
}

static void publish_pnvm(void)
{
    s_dma->scratch.pnvm_address = s_pnvm_phys;
    s_dma->scratch.pnvm_bytes = link.pnvm_bytes;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    umac_write(AX210_UREG_ISR6, AX210_ISR6_PNVM);
    enter_step(AX210_WAIT_PNVM, 2000000);
}

static bool queue_command(ax210_step_t wait, uint8_t group, uint8_t opcode, uint8_t version,
                          const void *payload, size_t length)
{
    // Queue zero serializes requests. Reuse the low-byte slot after its reply.
    if (!ax210_gen3_command(s_dma, s_control_phys, link.next_command, group, opcode, version, payload, length))
        return false;
    link.expected_group = group;
    link.expected_opcode = opcode;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    csr_write(AX210_CMD_DOORBELL, ++link.next_command); // Queue zero.
    enter_step(wait, 1000000);
    return true;
}

static void send_command(ax210_step_t wait, uint8_t group, uint8_t opcode, uint8_t version,
                         const void *payload, size_t length)
{
    if (!queue_command(wait, group, opcode, version, payload, length))
        begin_stop("failed", "firmware command exceeds its DMA buffer");
}

static void send_command_word(ax210_step_t wait, uint8_t group, uint8_t opcode, uint32_t word)
{
    send_command(wait, group, opcode, 0, &word, sizeof(word));
}

static bool read_mac(unsigned offset)
{
    uint32_t first = csr_read(offset), last = csr_read(offset + 4);
    if (first == UINT32_MAX || last == UINT32_MAX)
        return false;
    uint8_t mac[6] = { first >> 24, first >> 16, first >> 8, first, last >> 8, last };
    static const uint8_t zero[6], reserved[6] = { 0x02, 0xcc, 0xaa, 0xff, 0xee, 0 };
    if ((mac[0] & 1u) != 0 || memcmp(mac, zero, sizeof(mac)) == 0 ||
        memcmp(mac, reserved, sizeof(mac)) == 0)
        return false;
    memcpy(link.mac, mac, sizeof(mac));
    return true;
}

static void configure_coexistence(const ax210_notification_t *packet)
{
    if (!ax210_decode_nvm_info(packet, &link.nvm) || (link.nvm.flags & 1u) != 0) {
        begin_stop("failed", "invalid NVM_GET_INFO response");
        return;
    }
    if (!read_mac(AX210_CSR_MAC_STRAP) && !read_mac(AX210_CSR_MAC_OTP)) {
        begin_stop("failed", "NVM reply received but no valid MAC address");
        return;
    }
    printd(DEBUG_BOOT, "ax210: NVM_GET_INFO reply, version 0x%04x, %u/%u valid SKU channels\n",
           link.nvm.version, link.nvm.valid_channels, link.nvm.channels);
    // BT_CONFIG v6: use network arbitration and the high-band retention module.
    const uint32_t config[] = { AX210_BT_COEX_NETWORK, AX210_BT_COEX_HIGH_BAND_RET };
    send_command(AX210_WAIT_BT_CONFIG, AX210_LONG_GROUP, AX210_BT_CONFIG, 0, config, sizeof(config));
}

static void request_nvm_info(void)
{
    send_command_word(AX210_WAIT_NVM_INFO, AX210_REGULATORY_GROUP, AX210_NVM_GET_INFO, 0);
}

static void send_channel_profile(ax210_step_t wait, uint16_t mcc, uint8_t source)
{
    const uint32_t request[7] = { mcc | (uint32_t)source << 16 };
    send_command(wait, AX210_LONG_GROUP, AX210_MCC_UPDATE, 0, request, sizeof(request));
}

static void request_channel_profile(void)
{
    if (!link.nvm.lar_enabled || !s_firmware.mcc_11ax || !s_firmware.reduced_scan_config ||
        !ax210_fw_command_version(&s_firmware, AX210_LONG_GROUP, AX210_MCC_UPDATE, 1, 6) ||
        !ax210_fw_command_version(&s_firmware, AX210_LONG_GROUP, AX210_SCAN_CFG, 5, 0)) {
        begin_stop("failed", "unsupported firmware scan configuration API");
        return;
    }
    // Ask for the current profile. ZZ requests the firmware's NVM default
    // when it has no current country; this phase leaves frame transmission off.
    if (s_assoc_auth) {
        // Intersect the installation country with the firmware channel profile.
        if (strcmp(kWifiCountry, "US") != 0 && strcmp(kWifiCountry, "CA") != 0) {
            begin_stop("failed", "station transmit mode requires WIFICOUNTRY=US or CA matching the installation");
            return;
        }
        link.country = (uint16_t)kWifiCountry[0] << 8 | (uint8_t)kWifiCountry[1];
    }
    send_channel_profile(AX210_WAIT_MCC, 'Z' << 8 | 'Z', AX210_MCC_GET_CURRENT);
}

static void configure_scan(const ax210_notification_t *packet)
{
    if (!ax210_decode_mcc(packet, &link.mcc) || link.mcc.status > 1) {
        begin_stop("failed", "invalid MCC_UPDATE channel profile");
        return;
    }
    if (s_assoc_auth && link.mcc.mcc != AX210_MCC_WORLD && link.mcc.mcc != link.country) {
        begin_stop("failed", "firmware channel profile conflicts with the configured country");
        return;
    }
    link.scan_channels = link.nvm.channels_2g & link.mcc.channels_2g;
    if (s_wpa2_live)
        link.scan_channels |= link.nvm.scan_5g & link.mcc.scan_5g;
    if (link.scan_channels == 0) {
        begin_stop("failed", "firmware supplied no eligible scan channels");
        return;
    }
    if (link.nvm.tx_chains == 0 || link.nvm.rx_chains == 0 ||
        ((link.nvm.tx_chains | link.nvm.rx_chains) & ~7u) != 0) {
        begin_stop("failed", "invalid NVM antenna masks for SCAN_CFG");
        return;
    }
    // Reduced SCAN_CFG v5 has four control/reserved bytes followed by TX
    // and RX antenna masks. Firmware no longer uses a broadcast station ID.
    const uint32_t config[] = { 0, link.nvm.tx_chains, link.nvm.rx_chains };
    printd(DEBUG_BOOT, "ax210: MCC_UPDATE 0x%04x status=%u scan mask=0x%x\n",
           link.mcc.mcc, link.mcc.status, link.scan_channels);
    send_command(AX210_WAIT_SCAN_CONFIG, AX210_LONG_GROUP, AX210_SCAN_CFG, 0, config, sizeof(config));
}

static bool scan_running(void)
{
    return s_step == AX210_WAIT_SCAN_ACK || s_step == AX210_WAIT_SCAN_COMPLETE;
}

static bool radio_enabled(void)
{
    uint32_t value = timed_csr_read(AX210_CSR_GP_CTRL, &s_radio_time);
    return value != UINT32_MAX && (value & AX210_RADIO_ENABLED) != 0;
}

static void start_passive_scan(void)
{
    if (!ax210_fw_command_version(&s_firmware, AX210_LONG_GROUP, AX210_SCAN_REQUEST, 15, 0) ||
        !ax210_fw_command_version(&s_firmware, AX210_LEGACY_GROUP, AX210_NOTIF_RX_MPDU, 99, 5)) {
        begin_stop("failed", "unsupported passive scan or MPDU API");
        return;
    }
    if (!radio_enabled()) {
        begin_stop("failed", "radio switch disabled before passive scan");
        return;
    }
    // The retry path reaches here after both the previous command reply
    // and the matching scan completion. The command page can be reused.
    link.scan_uid = link.scan_attempts;
    link.scan_complete = false;
    link.scan_status = UINT8_MAX;
    if (!ax210_gen3_passive_scan(s_dma, s_control_phys, link.next_command, link.scan_channels, link.scan_uid)) {
        begin_stop("failed", "invalid passive scan channels");
        return;
    }

    // Seed the RX window once. Live scans recycle it across passes on either band.
    if (link.scan_attempts++ == 0)
        offer_rx(AX210_RX_COUNT - AX210_FIRST_RX);
    link.expected_group = AX210_LONG_GROUP;
    link.expected_opcode = AX210_SCAN_REQUEST;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    csr_write(AX210_CMD_DOORBELL, ++link.next_command);
    enter_step(AX210_WAIT_SCAN_ACK, 1000000);
}

static bool matches_ssid(const ax210_beacon_t *bss)
{
    return bss->ssid_length == strlen(kWifiSSID) &&
           memcmp(bss->ssid, kWifiSSID, bss->ssid_length) == 0;
}

static void prepare_station_phy(void)
{
    if (!s_firmware.ultra_high_band ||
        !ax210_fw_command_version(&s_firmware, AX210_LONG_GROUP, AX210_PHY_CONTEXT, 4, 0) ||
        !ax210_fw_command_version(&s_firmware, AX210_DATA_PATH_GROUP, AX210_RLC_CONFIG, 2, 0)) {
        begin_stop("failed", "unsupported station PHY or RLC API");
        return;
    }
    uint32_t channels = 0;
    link.target = NULL;
    bool target_seen = false;
    const unsigned active = s_assoc_auth ? station_tx_channels() : link.nvm.active_2g & link.mcc.active_2g;
    bool awaiting_country = false;
    bool retry_target_found = false;
    for (unsigned i = 0; i < link.scan_count; ++i) {
        const ax210_beacon_t *bss = &link.scan_results[i];
        unsigned channel = ax210_channel_bit(bss->channel);
        if (s_assoc_bind) {
            if (!matches_ssid(bss))
                continue;
            target_seen = true;
            if (bss->beacon_interval == 0)
                continue;
        }
        if (beacon_incompatibility(bss) != NULL)
            continue;
        if ((channel & active) == 0) {
            if (s_wpa2_live && link.mcc.mcc == AX210_MCC_WORLD && (channel & link.nvm.scan_5g) &&
                (kWifiIndoor || !(channel & (link.nvm.indoor_5g | link.mcc.indoor_5g))))
                awaiting_country = true;
            continue;
        }
        channels |= channel;
        bool high = bss->channel > AX210_CHANNEL_2G_COUNT;
        if (high && s_high_join_failures >= AX210_HIGH_JOIN_LIMIT)
            continue;
        if (s_legacy_retry.pending && !memcmp(bss->bssid, s_legacy_retry.bssid, sizeof(bss->bssid))) {
            link.target = bss;
            retry_target_found = true;
            break;
        }
        bool selected_high = link.target && link.target->channel > AX210_CHANNEL_2G_COUNT;
        if (!link.target || (high && !selected_high) ||
            (high == selected_high && bss->signal_dbm > link.target->signal_dbm))
            link.target = bss;
    }
    if (!retry_target_found && awaiting_country && (!link.target || link.target->channel <= AX210_CHANNEL_2G_COUNT) &&
        s_high_join_failures < AX210_HIGH_JOIN_LIMIT && link.scan_attempts < AX210_TARGET_SCAN_LIMIT) {
        start_passive_scan();
        return;
    }
    if (s_assoc_auth && active == 0) {
        begin_stop("failed", "no eligible 20 MHz transmit channels");
        return;
    }
    if (link.target == NULL) {
        if (s_assoc_bind && (!target_seen || s_high_join_failures >= AX210_HIGH_JOIN_LIMIT)) {
            if (link.scan_attempts < AX210_TARGET_SCAN_LIMIT)
                start_passive_scan();
            else {
                s_high_join_failures = 0;
                begin_stop("failed", target_seen ? "5 GHz join budget exhausted and no eligible fallback" :
                           "configured SSID was absent from three passive scans");
            }
        } else {
            begin_stop("failed", s_assoc_bind ? "configured SSID has no compatible beacon on an eligible channel" :
                       "no compatible AP on a firmware-active channel");
        }
        return;
    }
    if (!s_assoc_bind && (channels & (channels - 1)) != 0) {
        begin_stop("failed", "compatible APs span multiple firmware-active channels");
        return;
    }
    bool high = link.target->channel > AX210_CHANNEL_2G_COUNT;
    bool high_allowed = (active & ~AX210_LOW_BAND_MASK) != 0;
    if (!retry_target_found && !high && high_allowed && s_high_join_failures < AX210_HIGH_JOIN_LIMIT &&
        link.scan_attempts < AX210_TARGET_SCAN_LIMIT) {
        start_passive_scan();
        return;
    }
    // If the failed AP disappeared, carry the legacy attempt to the best
    // eligible replacement. Changing signal rank must not restart QoS setup.
    link.legacy_retry = s_legacy_retry.pending;
    s_legacy_retry.pending = false;
    link.phy_channel = link.target->channel;
    link.band_reason = retry_target_found && !high ? "legacy retry on eligible 2.4 GHz AP" :
                       high ? "preferred 5 GHz" :
                       s_high_join_failures >= AX210_HIGH_JOIN_LIMIT ? "5 GHz join retries exhausted" :
                       high_allowed ? "no eligible 5 GHz AP after scanning" : "2.4 GHz eligible";

    // PHY_CONTEXT v4 puts the channel number and the band in separate words.
    unsigned lmac = high && s_firmware.concurrent_dual_band;
    const uint32_t phy[] = { 0, 1, link.phy_channel, high ? 0u : 1u, lmac, 0, 0, 0 };
    send_command(AX210_WAIT_PHY_CONTEXT, AX210_LONG_GROUP, AX210_PHY_CONTEXT, 0, phy, sizeof(phy));
}

static bool ht20_comparison(void)
{
    return link.offer_limit == PHY_HT20 || link.offer_limit == PHY_HT20_RX2 ||
           link.offer_limit == PHY_HT20_PHY;
}

static bool firmware_rx_ba(void)
{
    return s_firmware.baid_ml &&
           ax210_fw_command_version(&s_firmware, AX210_DATA_PATH_GROUP, AX210_BAID_CONFIG, 2, 1);
}

static bool automatic_rx_ba(void)
{
    return link.offer_limit == PHY_AUTO && link.phy.ampdu_64k;
}

static ax210_station_phy_t station_profile(const ax210_ap_phy_t *ap)
{
    if (!s_wpa2_live || link.offer_limit == PHY_LEGACY || link.legacy_retry ||
        (link.phy_channel > 14 && (link.mcc.geo_info & 1u)))
        return (ax210_station_phy_t){0};
    uint32_t allowed = link.mcc.mcc == link.country ? station_tx_channels() : 0;
    // MCC response v6 uses regulatory capability v2, in addition to
    // per-channel NVM and MCC width permissions.
    uint32_t wide40 = (link.mcc.capabilities & (1u << 8)) ?
                      allowed & link.nvm.wide_5g.mhz40 & link.mcc.wide_5g.mhz40 : 0;
    uint32_t wide80 = (link.mcc.capabilities & (1u << 4)) ?
                      allowed & link.nvm.wide_5g.mhz80 & link.mcc.wide_5g.mhz80 : 0;
    // Apply the same ceiling to the offer, the association reply and later beacons.
    unsigned sku = link.offer_limit == PHY_WMM ? 0 : link.nvm.sku_flags;
    if (link.offer_limit == PHY_HT40)
        wide80 = 0;
    ax210_station_phy_t profile = ax210_select_phy(ap, link.phy_channel, sku, ht20_comparison() ? 0 : wide40, wide80);
    unsigned antennas = link.nvm.rx_chains;
    bool can_two = profile.mode == 2 && !(sku & (1u << 5)) &&
                   (antennas & (antennas - 1)) && ((ap->vht_tx_mcs >> 2) & 3u) != 3;
    bool automatic = link.offer_limit == PHY_AUTO && !kWifiCompat && !s_auto_ba_failed &&
                     can_two && firmware_rx_ba();
    profile.ampdu_64k = automatic || (link.offer_limit == PHY_RX_64K && profile.mode == 2);
    profile.rx_two = can_two && (link.offer_limit == PHY_RX_BA2 || profile.ampdu_64k);
    return profile;
}

// Association can narrow the offer. A different beacon or response cannot
// promote the station above the capabilities actually sent to the AP.
static void confirm_station_profile(void)
{
    ax210_station_phy_t confirmed = station_profile(&link.assoc_ap);
    if (confirmed.width > link.phy.width) {
        confirmed.width = link.phy.width;
        confirmed.control_position = link.phy.control_position;
    }
    if (confirmed.mode > link.phy.mode) {
        confirmed.mode = link.phy.mode;
        confirmed.mcs = link.phy.mcs;
    }
    // The AP has seen the receive capability even if its reply narrows the width.
    confirmed.rx_two = link.phy.rx_two && confirmed.mode;
    confirmed.ampdu_64k = link.phy.ampdu_64k && confirmed.mode == 2;
    confirmed.qos &= link.phy.qos;
    printd(DEBUG_NET, "ax210: association channel=%u offered_mhz=%u confirmed_mhz=%u "
           "beacon_ies=0x%02x reply_ies=0x%02x beacon_vht_basic_unsupported=%u reply_vht_basic_unsupported=%u\n",
           link.phy_channel, 20u << link.phy.width, 20u << confirmed.width,
           link.target->phy.present, link.assoc_ap.present,
           link.target->phy.unsupported_vht_basic, link.assoc_ap.unsupported_vht_basic);
    link.phy = confirmed;
}

static bool beacon_supports_station(const ax210_beacon_t *beacon)
{
    if (!link.phy.qos)
        return true;
    ax210_station_phy_t current = station_profile(&beacon->phy);
    return current.qos && current.mode >= link.phy.mode && current.width >= link.phy.width &&
           (current.width != link.phy.width || current.control_position == link.phy.control_position) &&
           beacon->phy.ht_protection == link.target->phy.ht_protection &&
           memcmp(beacon->phy.ac, link.target->phy.ac, sizeof(beacon->phy.ac)) == 0;
}

static unsigned associated_rx_chains(void)
{
    const unsigned mimo_disabled = 1u << 5;
    unsigned antennas = link.nvm.rx_chains;
    if (link.phy.rx_two)
        return 2;
    if (link.offer_limit == PHY_HT20_RX2 && link.phy.mode == 1 &&
        !(link.nvm.sku_flags & mimo_disabled) && (antennas & (antennas - 1)))
        return 2;
    return 1;
}

static void configure_station_rx(ax210_step_t wait)
{
    // Use one chain during setup and the selected count for both idle and active receive after association.
    unsigned count = wait == AX210_WAIT_ASSOC_RLC ? associated_rx_chains() : 1;
    const uint32_t rlc[] = { 0, (link.nvm.rx_chains << 1) | (count << 10) | (count << 12), 0, 0, 0, 0, 0, 0 };
    send_command(wait, AX210_DATA_PATH_GROUP, AX210_RLC_CONFIG, 2, rlc, sizeof(rlc));
}

// MAC_CONTEXT v5 has four access categories followed by the multicast slot.
typedef struct {
    uint32_t id, action, type, tsf_id;
    uint8_t address[6];
    uint16_t reserved_address;
    uint8_t bssid[6];
    uint16_t reserved_bssid;
    uint32_t cck_rates, ofdm_rates, protection, short_preamble, short_slot, filters;
    uint32_t qos_flags;
    struct {
        uint16_t cw_min, cw_max;
        uint8_t aifsn, fifos;
        uint16_t txop_us;
    } edca[5];
    uint32_t associated, dtim_time, dtim_tsf[2], beacon_interval, reserved_station;
    uint32_t dtim_interval, data_policy, listen_interval, aid, beacon_arrival, reserved_p2p;
} ax210_station_mac_t;

_Static_assert(sizeof(ax210_station_mac_t) == 148, "MAC_CONTEXT v5 size");
_Static_assert(offsetof(ax210_station_mac_t, associated) == 100, "MAC_CONTEXT station data offset");

static void configure_station_mac(const ax210_beacon_t *timing)
{
    if (!ax210_fw_command_version(&s_firmware, AX210_LONG_GROUP, AX210_MAC_CONTEXT, 5, 0) ||
        !ax210_fw_command_version(&s_firmware, AX210_LONG_GROUP, AX210_BINDING_CONTEXT, 2, 1)) {
        begin_stop("failed", "unsupported MAC_CONTEXT or BINDING_CONTEXT API");
        return;
    }
    unsigned cck = link.target->basic_rates & 0x0fu;
    unsigned ofdm = link.target->basic_rates >> 4;
    // Include mandatory response rates below the lowest basic rate of
    // each modulation. CCK response rates apply to the 2.4 GHz PHY.
    if (link.phy_channel <= AX210_CHANNEL_2G_COUNT)
        cck |= cck == 0 ? 0x0fu : (cck & -cck) - 1u;
    unsigned lowest_ofdm = ofdm & -ofdm;
    ofdm |= 1u;
    if (lowest_ofdm == 0 || lowest_ofdm > (1u << 2))
        ofdm |= 1u << 2;
    if (lowest_ofdm == 0 || lowest_ofdm > (1u << 4))
        ofdm |= 1u << 4;
    bool short_slot = link.phy_channel > AX210_CHANNEL_2G_COUNT || (link.target->capabilities & (1u << 10));
    ax210_station_mac_t mac = {
        .action = timing ? 2 : 1, .type = 5, // MODIFY or ADD, managed station.
        .cck_rates = cck, .ofdm_rates = ofdm,
        .short_preamble = link.target->capabilities & (1u << 5),
        .short_slot = short_slot ? 1u << 4 : 0,
        .filters = (1u << 2) | (1u << 6), // Group frames and beacons.
        .beacon_interval = link.target->beacon_interval,
        .dtim_interval = link.target->beacon_interval * (uint32_t)link.target->dtim_period,
        .listen_interval = AX210_STATION_LISTEN_INTERVAL,
    };
    // Receive authentication-management traffic before the station is
    // associated. The associated MAC update restores the normal filters.
    if (s_wpa2_live && timing == NULL)
        mac.filters |= AX210_MAC_RX_CONTROL_MGMT;
    memcpy(mac.address, link.mac, sizeof(mac.address));
    memcpy(mac.bssid, link.target->bssid, sizeof(mac.bssid));
    if (timing != NULL) {
        uint32_t dtim_offset = (uint32_t)timing->beacon_interval * timing->dtim_count * 1024u;
        uint64_t dtim_tsf = timing->tsf + dtim_offset;
        if (link.phy.qos) {
            mac.qos_flags = link.phy.mode ? 3 : 1;
            unsigned protection = timing->phy.ht_protection;
            if (link.phy.mode && protection && (protection != 2 || link.phy.width))
                mac.protection = (1u << 23) | (1u << 24);
            // WMM orders BE before BK. Firmware orders BK before BE,
            // and Gen2 reserves FIFO zero for commands.
            static const uint8_t firmware_ac[] = {1, 0, 2, 3};
            for (unsigned i = 0; i < 4; ++i) {
                unsigned ac = firmware_ac[i];
                unsigned ecw = link.assoc_ap.ac[i].ecw;
                mac.edca[ac].cw_min = (1u << (ecw & 15)) - 1;
                mac.edca[ac].cw_max = (1u << (ecw >> 4)) - 1;
                mac.edca[ac].aifsn = link.assoc_ap.ac[i].aifsn_acm & 15;
                mac.edca[ac].fifos = 1u << (ac + 1);
                unsigned txop = link.assoc_ap.ac[i].txop;
                mac.edca[ac].txop_us = (txop > 2047 ? 2047 : txop) * 32;
            }
        }
        mac.associated = 1;
        mac.aid = link.assoc_aid;
        mac.beacon_interval = timing->beacon_interval;
        mac.dtim_interval = (uint32_t)timing->beacon_interval * timing->dtim_period;
        mac.beacon_arrival = timing->arrival_gp2;
        mac.dtim_time = timing->arrival_gp2 + dtim_offset;
        mac.dtim_tsf[0] = dtim_tsf;
        mac.dtim_tsf[1] = dtim_tsf >> 32;
    }
    send_command(timing ? AX210_WAIT_ASSOC_MAC : AX210_WAIT_MAC_CONTEXT,
                 AX210_LONG_GROUP, AX210_MAC_CONTEXT, 0, &mac, sizeof(mac));
}

static void bind_station_mac(void)
{
    // Bind the station to the same LMAC as its PHY.
    unsigned lmac = link.phy_channel > AX210_CHANNEL_2G_COUNT && s_firmware.concurrent_dual_band;
    const uint32_t binding[] = { 0, 1, 0, UINT32_MAX, UINT32_MAX, 0, lmac };
    send_command(AX210_WAIT_BINDING, AX210_LONG_GROUP, AX210_BINDING_CONTEXT, 0, binding, sizeof(binding));
}

// ADD_STA uses the same 48-byte layout for this firmware's legacy station
// mode. The peer belongs to the bound station MAC context.
typedef struct {
    uint8_t action, awake_acs;
    uint16_t tid_disable_tx;
    uint32_t mac_context;
    uint8_t bssid[6];
    uint16_t reserved_address;
    uint8_t sta_id, modify_mask;
    uint16_t reserved;
    uint32_t flags, flags_mask;
    uint32_t block_ack;
    uint16_t sleep_tx_count;
    uint8_t sleep_flags, station_type;
    uint16_t aid, beamform_flags;
    uint32_t queue_mask;
    uint16_t rx_ba_window;
    uint8_t service_period, uapsd_acs;
} ax210_ap_peer_t;

_Static_assert(sizeof(ax210_ap_peer_t) == 48, "ADD_STA size");
_Static_assert(offsetof(ax210_ap_peer_t, flags_mask) == 24, "ADD_STA flags mask offset");

static void configure_ap_peer(bool update)
{
    if (!ax210_fw_command_version(&s_firmware, AX210_LONG_GROUP, AX210_ADD_STA, 12, 2) ||
        !ax210_fw_command_version(&s_firmware, AX210_DATA_PATH_GROUP, AX210_SCD_QUEUE_CONFIG, 3, 2)) {
        begin_stop("failed", "unsupported ADD_STA or SCD_QUEUE_CONFIG API");
        return;
    }
    ax210_ap_peer_t peer = {
        .action = update ? 1 : 0,
        // Start with TX aggregation disabled. A width update leaves the TIDs alone.
        .tid_disable_tx = UINT16_MAX,
        .flags = update ? (uint32_t)link.phy.width << 26 : 0,
        .flags_mask = (3u << 26) | (3u << 28), // Channel width and single-stream mode.
    };
    if (!update)
        memcpy(peer.bssid, link.target->bssid, sizeof(peer.bssid));
    send_command(update ? AX210_WAIT_ASSOC_PEER : AX210_WAIT_AP_PEER,
                 AX210_LONG_GROUP, AX210_ADD_STA, 0, &peer, sizeof(peer));
}

// TLC_MNG_CONFIG v4 uses the same CCK-then-OFDM bitmap as the association
// request. The first MCS bitmap covers NSS1 at widths through 80 MHz.
// A zero max_mpdu_len leaves firmware A-MSDU transmission disabled.
typedef struct {
    uint8_t station, reserved[3], width, mode, chains, short_gi;
    uint16_t flags, legacy_rates, ht_rates[2][3], max_mpdu_len, max_txop;
} ax210_tlc_config_t;

_Static_assert(sizeof(ax210_tlc_config_t) == 28, "TLC config v4 size");
_Static_assert(offsetof(ax210_tlc_config_t, legacy_rates) == 10, "TLC legacy mask offset");

static void configure_peer_rates(void)
{
    unsigned chains = link.nvm.tx_chains & 3u; // TLC exposes chains A and B.
    if (!chains || !ax210_fw_command_version(&s_firmware, AX210_DATA_PATH_GROUP, AX210_TLC_CONFIG, 4, 0)) {
        send_command_word(AX210_WAIT_DEVICE_POWER, AX210_LONG_GROUP, AX210_DEVICE_POWER, 1);
        return;
    }
    ax210_tlc_config_t config = {
        .chains = chains & -chains,
        .legacy_rates = link.target->legacy_rates,
        .width = link.phy.width, .mode = link.phy.mode, .ht_rates = {{link.phy.mcs}},
    };
    send_command(AX210_WAIT_TLC_CONFIG, AX210_DATA_PATH_GROUP, AX210_TLC_CONFIG, 0, &config, sizeof(config));
}

static size_t mgmt_ring_offset(void)
{
    return sizeof(*s_dma) + PAGE_SIZE;
}

static size_t mgmt_bc_offset(void)
{
    return mgmt_ring_offset() + AX210_MGMT_TFD_COUNT * sizeof(ax210_command_tfd_t);
}

static size_t data_ring_offset(void)
{
    return mgmt_bc_offset() + (1 + AX210_LIVE_TX_WINDOW) * PAGE_SIZE;
}

static size_t data_bc_offset(void)
{
    return data_ring_offset() + AX210_MGMT_TFD_COUNT * sizeof(ax210_command_tfd_t);
}

static unsigned live_cursor(void)
{
    return link.data_queue && !link.live_mgmt ? link.data_next : link.mgmt_next;
}

static void configure_tx_queue(bool data)
{
    if (data && !ax210_fw_command_version(&s_firmware, AX210_LEGACY_GROUP, AX210_NOTIF_BA, 99, 5)) {
        begin_stop("failed", "unsupported QoS queue completion API");
        return;
    }
    // The extended control allocation holds an empty descriptor ring and
    // a Gen3 scheduler byte-count table after the scan command page.
    size_t ring_offset = data ? data_ring_offset() : mgmt_ring_offset();
    size_t bc_offset = data ? data_bc_offset() : mgmt_bc_offset();
    memset((uint8_t *)s_dma + ring_offset, 0, bc_offset - ring_offset + AX210_MGMT_BC_BYTES);
    const struct __attribute__((packed)) {
        uint32_t operation, sta_mask;
        uint8_t tid, reserved[3];
        uint32_t flags, size_code;
        uint64_t byte_counts, descriptors;
    } queue = {
        .sta_mask = 1u, .tid = data ? 0 : AX210_MGMT_TID,
        .size_code = 5, // log2(256) - 3.
        .byte_counts = s_control_phys + bc_offset,
        .descriptors = s_control_phys + ring_offset,
    };
    _Static_assert(sizeof(queue) == 36, "SCD_QUEUE_CONFIG v3 size");
    send_command(data ? AX210_WAIT_DATA_QUEUE : AX210_WAIT_MGMT_QUEUE, AX210_DATA_PATH_GROUP, AX210_SCD_QUEUE_CONFIG, 0, &queue, sizeof(queue));
}

static void join_failed(const char *reason)
{
    if (s_wpa2_live && !qos_setup_step() && !link.live_lease_reported && link.phy_channel > AX210_CHANNEL_2G_COUNT &&
        s_high_join_failures < AX210_HIGH_JOIN_LIMIT) {
        ++s_high_join_failures;
        if (s_step == AX210_WAIT_AUTH && link.auth_round >= AX210_AUTH_ROUND_LIMIT)
            s_high_join_failures = AX210_HIGH_JOIN_LIMIT;
        link.retry_join = true;
        if (!s_reconnect_delay)
            s_reconnect_delay = 2;
    }
    begin_stop("failed", reason);
}

static void start_auth_preparation(void)
{
    if (link.mcc_notice != 0 && !link.mcc_refreshed) {
        send_channel_profile(AX210_WAIT_MCC_REFRESH, link.mcc_notice == AX210_MCC_WORLD ? 'Z' << 8 | 'Z' : link.mcc_notice,
                             link.mcc_notice == AX210_MCC_WORLD ? AX210_MCC_GET_CURRENT : link.mcc_notice_source);
        return;
    }
    if (link.mgmt_queue >= AX210_RX_UNSOLICITED ||
        !ax210_fw_command_version(&s_firmware, AX210_LONG_GROUP, AX210_STATISTICS, 2, 0) ||
        !ax210_fw_command_version(&s_firmware, AX210_MAC_CONF_GROUP, AX210_SESSION_PROTECTION, 1, 0) ||
        !ax210_fw_command_version(&s_firmware, AX210_MAC_CONF_GROUP, AX210_SESSION_NOTIF, 99, 2) ||
        !ax210_fw_command_version(&s_firmware, AX210_LONG_GROUP, AX210_TX_CMD, 10, 7)) {
        begin_stop("failed", "unsupported authentication queue or firmware API");
        return;
    }
    send_command_word(AX210_WAIT_STATISTICS, AX210_LONG_GROUP, AX210_STATISTICS, 1);
}

static void protect_auth_session(void)
{
    // MAC zero, ADD, association session, duration in TU, no repetitions.
    // Each join round reserves time for its authentication requests and association.
    ++link.auth_round;
    link.session_started = false;
    const uint32_t session[] = { 0, 1, 0, s_assoc_join ? 1600 : 900, 0, 0 };
    send_command(AX210_WAIT_SESSION_ACK, AX210_MAC_CONF_GROUP, AX210_SESSION_PROTECTION, 0,
                 session, sizeof(session));
}

typedef struct __attribute__((packed, aligned(4))) {
    uint8_t opcode, header_flags, index, queue;
    uint16_t frame_bytes, tx_flags;
    uint32_t offload;
    uint8_t security[8];
    uint32_t rate;
    uint8_t reserved[8];
    uint8_t header[24], body[AX210_ASSOC_BODY_MAX];
} ax210_mgmt_tx_t;

_Static_assert(sizeof(ax210_mgmt_tx_t) <= AX210_EAPOL_TX_STRIDE, "handshake DMA command slot");
_Static_assert(offsetof(ax210_mgmt_tx_t, header) == 32, "Gen3 TX header offset");
_Static_assert(offsetof(ax210_mgmt_tx_t, body) == 56, "Gen3 TX body offset");
_Static_assert(offsetof(ax210_mgmt_tx_t, rate) == 20, "Gen3 TX rate offset");

static void submit_station_tx(ax210_mgmt_tx_t *cmd, size_t offset, bool qos,
                              unsigned next, unsigned header_bytes, unsigned body_bytes)
{
    unsigned index = (next - 1) % AX210_MGMT_TFD_COUNT;
    size_t body_offset = offsetof(ax210_mgmt_tx_t, header) + ((header_bytes + 3u) & ~3u);
    uint64_t phys = s_control_phys + offset;
    size_t ring_offset = qos ? data_ring_offset() : mgmt_ring_offset();
    size_t bc_offset = qos ? data_bc_offset() : mgmt_bc_offset();
    ax210_command_tfd_t *ring = (void *)((uint8_t *)s_dma + ring_offset);
    ring[index] = (ax210_command_tfd_t) {
        .count = 3, .length = 20, .address = phys,
        .length2 = body_offset - 20, .address2 = phys + 20,
        .length3 = body_bytes, .address3 = phys + body_offset,
    };
    uint16_t *counts = (void *)((uint8_t *)s_dma + bc_offset);
    counts[index] = cmd->frame_bytes;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    csr_write(AX210_CMD_DOORBELL, (uint32_t)cmd->queue << 16 | (uint16_t)next);
}

static void post_station_frame(bool associate)
{
    if (!radio_enabled()) {
        begin_stop("failed", "radio switch disabled before sending a station frame");
        return;
    }
    uint64_t now = micros_now();
    if (now >= link.session_deadline) {
        begin_stop("failed", "station session expired before transmit");
        return;
    }
    unsigned index = link.mgmt_next++;
    size_t bc_offset = mgmt_bc_offset();
    // Each authentication attempt and the association request get separate DMA slots.
    _Static_assert(AX210_MGMT_BC_BYTES + (AX210_AUTH_ROUND_LIMIT * AX210_AUTH_ATTEMPT_LIMIT + 1) *
                   sizeof(ax210_mgmt_tx_t) <= PAGE_SIZE,
                   "station command DMA space");
    size_t cmd_offset = bc_offset + AX210_MGMT_BC_BYTES + index * sizeof(ax210_mgmt_tx_t);
    ax210_mgmt_tx_t *cmd = (void *)((uint8_t *)s_dma + cmd_offset);
    unsigned rate_index = __builtin_ctz((unsigned)link.target->basic_rates);
    unsigned antenna = link.nvm.tx_chains & -link.nvm.tx_chains;
    unsigned rate = antenna << 14;
    rate |= rate_index >= 4 ? (1u << 8) | (rate_index - 4) : rate_index;

    *cmd = (ax210_mgmt_tx_t) {
        .opcode = AX210_TX_CMD, .index = index, .queue = link.mgmt_queue,
        .tx_flags = AX210_TX_CMD_RATE | AX210_TX_ENCRYPT_DISABLE,
        .rate = rate, .header = { associate ? 0x00 : 0xb0 },
    };
    memcpy(cmd->header + 4, link.target->bssid, 6);
    memcpy(cmd->header + 10, link.mac, 6);
    memcpy(cmd->header + 16, link.target->bssid, 6);
    cmd->header[22] = index << 4;
    const uint8_t auth[] = { 0, 0, 1, 0, 0, 0 };
    size_t body_bytes = sizeof(auth);
    if (associate) {
        link.offer_limit = __atomic_load_n(&s_requested_phy, __ATOMIC_ACQUIRE);
        link.phy = station_profile(&link.target->phy);
        body_bytes = ax210_encode_assoc_body(link.target, link.phy, cmd->body);
    } else
        memcpy(cmd->body, auth, body_bytes);
    cmd->frame_bytes = sizeof(cmd->header) + body_bytes;

    if (associate) {
        link.assoc_posted = true;
    } else {
        link.auth_posted = true;
        ++link.auth_attempts;
        link.tx_seen = false;
        link.tx_status = 0;
    }
    uint64_t remaining = link.session_deadline - now;
    unsigned wait = s_assoc_join && !associate ? 300000 : 700000;
    enter_step(associate ? AX210_WAIT_ASSOC : AX210_WAIT_AUTH, remaining < wait ? remaining : wait);
    submit_station_tx(cmd, cmd_offset, false, index + 1, 24, body_bytes);
    if (associate)
        printf("ax210: association request queued on channel %u\n", link.phy_channel);
}

static void post_block_ack_response(const ax210_addba_t *request, bool accept)
{
    size_t offset = data_bc_offset() + AX210_MGMT_BC_BYTES;
    unsigned sequence = link.mgmt_next++;
    unsigned basic = __builtin_ctz((unsigned)link.target->basic_rates);
    unsigned antenna = link.nvm.tx_chains & -link.nvm.tx_chains;
    unsigned rate = basic >= 4 ? (1u << 8) | (basic - 4) : basic;
    ax210_mgmt_tx_t *cmd = (void *)((uint8_t *)s_dma + offset);
    *cmd = (ax210_mgmt_tx_t) {
        .opcode = AX210_TX_CMD, .index = (uint8_t)sequence, .queue = link.mgmt_queue,
        .frame_bytes = 33, .tx_flags = AX210_TX_CMD_RATE | AX210_TX_ENCRYPT_DISABLE,
        .rate = antenna << 14 | rate, .header = {0xd0},
    };
    memcpy(cmd->header + 4, link.target->bssid, 6);
    memcpy(cmd->header + 10, link.mac, 6);
    memcpy(cmd->header + 16, link.target->bssid, 6);
    cmd->header[22] = sequence << 4;
    cmd->header[23] = sequence >> 4;
    memcpy(cmd->body, request->decline, sizeof(request->decline));
    if (accept) {
        cmd->body[3] = 0;
        // Immediate policy, TID 0, 64 slots. Keep A-MSDU within BA disabled.
        cmd->body[5] = 2;
        cmd->body[6] = AX210_BA_WINDOW >> 2;
    } else if (kDebugLevel & DEBUG_NET) {
        __atomic_add_fetch(&s_addba_posted, 1, __ATOMIC_RELAXED);
    }
    link.ba_cursor = (uint16_t)link.mgmt_next;
    link.ba_deadline = micros_now() + 1000000;
    submit_station_tx(cmd, offset, false, link.mgmt_next, 24, 9);
}

static void fail_rx_ba(const char *reason)
{
    if (automatic_rx_ba())
        s_auto_ba_failed = true;
    begin_stop("failed", reason);
}

// RX_BAID_ALLOCATION_CONFIG v2. Keep the authorized RX and TX paths
// running while queue zero is reserved for this command. Group rekey
// waits on its deadline independently of the DHCP/association timer.
static void configure_baid(bool remove)
{
    uint32_t command[4] = {remove ? 2u : 0u, 1, 0, 0}; // Station mask 1, TID 0.
    if (!remove)
        command[3] = link.ba_request.start_sequence | (AX210_BA_WINDOW << 16);
    if (!ax210_gen3_command(s_dma, s_control_phys, link.next_command, AX210_DATA_PATH_GROUP,
                            AX210_BAID_CONFIG, 0, command, sizeof(command))) {
        fail_rx_ba("could not enqueue receive Block Ack configuration");
        return;
    }
    link.expected_group = AX210_DATA_PATH_GROUP;
    link.expected_opcode = AX210_BAID_CONFIG;
    link.ba_removing = remove;
    link.ba_command_deadline = micros_now() + 1000000;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    csr_write(AX210_CMD_DOORBELL, ++link.next_command);
}

static void handle_addba(const ax210_addba_t *request)
{
    unsigned tid = (request->parameters >> 2) & 15u;
    bool busy = link.ba_deadline || link.ba_command_deadline || link.rekeying ||
                (link.live_mgmt && link.live_tx_pending);
    if (kDebugLevel & DEBUG_NET) {
        uint32_t sample = request->parameters | (uint32_t)request->start_sequence << 16;
        __atomic_store_n(&s_last_addba, sample, __ATOMIC_RELAXED);
        __atomic_fetch_or(&s_addba_tid_mask, 1u << tid, __ATOMIC_RELAXED);
        __atomic_add_fetch(&s_addba_seen, 1, __ATOMIC_RELAXED);
        if (busy)
            __atomic_add_fetch(&s_addba_busy, 1, __ATOMIC_RELAXED);
    }
    if (busy)
        return;
    if (!tid && link.ba_active) {
        // Reissue a lost reply without resetting the receive window.
        if (request->decline[2] == link.ba_request.decline[2] &&
            request->start_sequence == link.ba_request.start_sequence &&
            request->parameters == link.ba_request.parameters) {
            post_block_ack_response(request, true);
            return;
        }
        link.ba_cancel = true;
    } else if ((automatic_rx_ba() || ba_trial(link.offer_limit)) && link.phy.mode == 2 && !tid &&
               (request->parameters & 2u) && (request->parameters >> 6) >= AX210_BA_WINDOW &&
               firmware_rx_ba()) {
        link.ba_request = *request;
        link.ba_cancel = false;
        configure_baid(false);
        return;
    }
    post_block_ack_response(request, false);
}


static void finish_station_exchange(void)
{
    if (s_step == AX210_WAIT_AUTH && link.tx_seen && link.auth_seen) {
        if (!s_assoc_join) {
            begin_stop("station-authenticated", "AP accepted open-system authentication. PCI bus mastering disabled");
        } else {
            printf("ax210: open-system authentication accepted on channel %u\n", link.phy_channel);
            post_station_frame(true);
        }
    } else if (s_step == AX210_WAIT_ASSOC && link.assoc_tx_seen && link.assoc_seen) {
        printf("ax210: AP accepted association, AID %u\n", link.assoc_aid);
        confirm_station_profile();
        // Program the channel geometry before the receive chains. The HT20
        // diagnostic can request a PHY_CONTEXT replay at unchanged width.
        if (link.phy.width || (link.offer_limit == PHY_HT20_PHY && link.phy.mode == 1)) {
            unsigned band = link.phy_channel > 14 ? 0 : 1;
            unsigned geometry = band | link.phy.width << 8 | link.phy.control_position << 16;
            const uint32_t phy[] = {0, 2, link.phy_channel, geometry,
                                    !band && s_firmware.concurrent_dual_band, 0, 0, 0};
            send_command(AX210_WAIT_ASSOC_PHY, AX210_LONG_GROUP, AX210_PHY_CONTEXT, 0, phy, sizeof(phy));
        } else if (link.phy.rx_two || (ht20_comparison() && link.phy.mode == 1)) {
            configure_station_rx(AX210_WAIT_ASSOC_RLC);
        } else
            configure_ap_peer(true);
    }
}

static void count_auth_rx(const ax210_notification_t *packet)
{
    ++link.auth_rx_total;
    if (packet->failed)
        return;

    ax210_beacon_t beacon;
    if (ax210_decode_beacon(packet->payload, ax210_channel_bit(link.phy_channel), &beacon) &&
        memcmp(beacon.bssid, link.target->bssid, 6) == 0) {
        ++link.auth_peer_beacons;
    } else if (ax210_decode_departure(packet->payload, link.target, link.mac, &link.auth_departure_reason)) {
        ++link.auth_peer_departures;
    }
}

// Firmware cursors point just beyond completed descriptors and wrap at 16 bits.
static unsigned completed_live_tx(uint16_t cursor)
{
    unsigned first = live_cursor() - link.live_tx_pending;
    unsigned count = (uint16_t)(cursor - first);
    return count <= link.live_tx_pending ? count : 0;
}

static void retire_live_tx(unsigned reclaimed, bool first_acked)
{
    unsigned first = live_cursor() - link.live_tx_pending;
    if (kDebugLevel & DEBUG_NET) {
        link.ignored_tx = 0;
        link.ba_notices = 0;
    }
    if (!first_acked) {
        __atomic_add_fetch(&s_live_tx_radio_errors, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&s_wifi_dev.tx_errors, 1, __ATOMIC_RELAXED);
        ++link.consecutive_tx_failures;
    }
    unsigned acked = reclaimed - !first_acked;
    if (acked) {
        link.last_data_ack = micros_now();
        link.consecutive_tx_failures = 0;
        s_wifi_dev.tx_frames += acked;
        for (unsigned i = reclaimed - acked; i < reclaimed; ++i)
            s_wifi_dev.tx_bytes += link.live_tx[(first + i) % AX210_LIVE_TX_WINDOW].length;
    }
    link.live_tx_pending -= reclaimed;
    if (link.consecutive_tx_failures >= 8)
        begin_stop("failed", "AP stopped acknowledging station transmissions");
}

// BA_NOTIF v5 puts the TFD progress entries first, followed by optional
// RA/TID diagnostics. The TFD index is the first unacknowledged descriptor.
static void handle_ba_progress(const ax210_notification_t *packet)
{
    if (kDebugLevel & DEBUG_NET) {
        ++link.ba_notices;
        link.last_ba_bytes = packet->payload.length;
        link.last_ba_first_tfd = (ax210_ba_tfd_t){0};
    }
    ax210_ba_header_t header;
    if (link.live_mgmt || !link.data_queue || !link.live_tx_pending || packet->failed ||
        packet->payload.length < sizeof(header))
        return;
    memcpy(&header, packet->payload.data, sizeof(header));
    size_t bytes = sizeof(header) + header.tfd_count * sizeof(ax210_ba_tfd_t) + header.ratid_count * 4u;
    if (header.station != 0 || bytes > packet->payload.length)
        return;
    for (unsigned i = 0; i < header.tfd_count; ++i) {
        ax210_ba_tfd_t entry;
        memcpy(&entry, packet->payload.data + sizeof(header) + i * sizeof(entry), sizeof(entry));
        if (i == 0 && (kDebugLevel & DEBUG_NET))
            link.last_ba_first_tfd = entry;
        if (entry.queue != link.data_queue || entry.tid != 0)
            continue;
        unsigned reclaimed = completed_live_tx(entry.cursor);
        if (reclaimed) {
            retire_live_tx(reclaimed, true);
            if (kDebugLevel & DEBUG_NET)
                __atomic_add_fetch(&s_ba_reclaimed, reclaimed, __ATOMIC_RELAXED);
        }
    }
}

static bool handle_auth_packet(const ax210_notification_t *packet)
{
    if ((s_step == AX210_WAIT_SESSION_ACK || s_step == AX210_WAIT_SESSION_START || s_step == AX210_WAIT_AUTH || s_step == AX210_WAIT_ASSOC) &&
        packet->group == AX210_MAC_CONF_GROUP && packet->opcode == AX210_SESSION_NOTIF &&
        (packet->queue & AX210_RX_UNSOLICITED) != 0) {
        uint32_t event[4]; // MAC ID, success, start, configuration ID.
        if (packet->failed || packet->payload.length != sizeof(event)) {
            begin_stop("failed", "invalid session protection notification");
            return true;
        }
        memcpy(event, packet->payload.data, sizeof(event));
        if (event[0] == 0 && event[3] == 0) {
            if (event[1] != 1 || event[2] != 1) {
                begin_stop("failed", "authentication session protection failed or ended");
            } else {
                if (!link.session_started)
                    link.session_deadline = micros_now() + (s_assoc_join ? 1550000 : 850000);
                link.session_started = true;
                if (s_step == AX210_WAIT_SESSION_START)
                    post_station_frame(false);
            }
        }
        return true;
    }
    bool rx_mpdu = packet->group == AX210_LEGACY_GROUP && packet->opcode == AX210_NOTIF_RX_MPDU &&
                   (packet->queue & AX210_RX_UNSOLICITED) != 0;
    if (s_step == AX210_WAIT_ASSOC_BEACON && rx_mpdu) {
        ax210_beacon_t beacon;
        if (!packet->failed &&
            ax210_decode_beacon(packet->payload, ax210_channel_bit(link.phy_channel), &beacon) &&
            memcmp(beacon.bssid, link.target->bssid, 6) == 0 && beacon.beacon_interval != 0 &&
            beacon.dtim_period != 0 && beacon.dtim_count < beacon.dtim_period) {
            if (!beacon_supports_station(&beacon)) {
                join_failed("AP changed its parameters during association");
                return true;
            }
            link.assoc_beacon_seen = true;
            configure_station_mac(&beacon);
        }
        return true;
    }
    if (link.ba_deadline && (packet->group == AX210_LEGACY_GROUP || packet->group == AX210_LONG_GROUP) &&
        packet->opcode == AX210_TX_CMD && packet->payload.length >= 48) {
        const uint8_t *p = packet->payload.data;
        uint32_t cursor;
        memcpy(&cursor, p + 44, sizeof(cursor));
        if ((p[36] | (uint16_t)p[37] << 8) == link.mgmt_queue && cursor == link.ba_cursor) {
            if (packet->failed || p[0] != 1)
                fail_rx_ba("invalid Block Ack response completion");
            else
                link.ba_deadline = 0;
            return true;
        }
    }
    if (s_wpa2_live && s_step == AX210_AUTHORIZED && link.live_tx_pending &&
        (packet->group == AX210_LEGACY_GROUP || packet->group == AX210_LONG_GROUP) &&
        packet->opcode == AX210_TX_CMD) {
        const uint8_t *p = packet->payload.data;
        // Multi-frame TX status precedes completion. Its trailing word does
        // not release data descriptors; BA_NOTIF supplies the queue cursor.
        if (!packet->failed && packet->payload.length >= 48 && p[0] > 1 &&
            link.data_queue && !link.live_mgmt && (p[36] | (uint16_t)p[37] << 8) == link.data_queue &&
            packet->payload.length >= 44u + 4u * p[0])
            return true;
        if (packet->failed || packet->payload.length < 48 || p[0] != 1) {
            begin_stop("failed", "invalid Wi-Fi TX completion");
            return true;
        }
        // The completion cursor follows the 16-bit hardware write pointer.
        uint32_t cursor;
        memcpy(&cursor, p + 44, sizeof(cursor));
        unsigned reclaimed = completed_live_tx((uint16_t)cursor);
        uint16_t queue = link.data_queue && !link.live_mgmt ? link.data_queue : link.mgmt_queue;
        uint16_t reply_queue = p[36] | (uint16_t)p[37] << 8;
        if (reply_queue != queue || cursor > UINT16_MAX || !reclaimed) {
            if (kDebugLevel & DEBUG_NET) {
                ++link.ignored_tx;
                link.ignored_queue = reply_queue;
                link.ignored_cursor = cursor;
            }
            return true;
        }
        // The status describes the first reclaimed frame. A cursor that
        // advances farther also releases frames already acknowledged by the AP.
        bool first_acked = p[40] == 1 || p[40] == 2;
        if (kDebugLevel & DEBUG_NET) {
            // The single-frame TX response carries one failure_frame and rate_n_flags
            // sample even when its cursor releases several descriptors.
            uint32_t rate_flags;
            memcpy(&rate_flags, p + 4, sizeof(rate_flags));
            unsigned modulation = (rate_flags >> 8) & 7u;
            unsigned code = rate_flags & 7u;
            if (p[40] == 1 && (modulation == 1 || (modulation == 0 && code < 4))) {
                unsigned index = modulation == 1 ? 4 + code : code;
                __atomic_add_fetch(&s_success_by_rate[index], 1, __ATOMIC_RELAXED);
            }
            if (p[40] == 1 && (modulation == 2 || modulation == 3))
                __atomic_add_fetch(modulation == 2 ? &s_ht_success : &s_vht_success, 1, __ATOMIC_RELAXED);
            __atomic_store_n(&s_last_rate_flags, rate_flags, __ATOMIC_RELAXED);
            __atomic_add_fetch(&s_no_ack_attempts, p[3], __ATOMIC_RELAXED);
            __atomic_add_fetch(&s_feedback_reports, 1, __ATOMIC_RELAXED);
        }
        retire_live_tx(reclaimed, first_acked);
        return true;
    }
    if (s_wpa2_traffic && s_step == AX210_AUTHORIZED && link.probe_tx_pending &&
        (packet->group == AX210_LEGACY_GROUP || packet->group == AX210_LONG_GROUP) &&
        packet->opcode == AX210_TX_CMD) {
        const uint8_t *p = packet->payload.data;
        if (packet->failed || packet->payload.length < 48 || p[0] != 1) {
            begin_stop("failed", "invalid protected TX completion");
        } else if ((p[36] | (uint16_t)p[37] << 8) == link.mgmt_queue &&
                   p[44] == link.mgmt_next && p[45] == 0) {
            link.probe_tx_status = p[40];
            link.probe_tx_pending = false;
            link.probe_due = micros_now() + 2000000;
            if (p[40] == 1 || p[40] == 2) {
                ++link.probe_acked;
                printf("ax210: protected DHCP discover TX completed\n");
            }
        }
        return true;
    }
    if (s_wpa2_handshake && s_step == AX210_WAIT_EAPOL && link.eapol_tx_kind != 0 &&
        (packet->group == AX210_LEGACY_GROUP || packet->group == AX210_LONG_GROUP) &&
        packet->opcode == AX210_TX_CMD) {
        const uint8_t *p = packet->payload.data;
        if (packet->failed || packet->payload.length < 48 || p[0] != 1) {
            begin_stop("failed", "invalid EAPOL TX completion");
        } else if ((p[36] | (uint16_t)p[37] << 8) == link.mgmt_queue &&
                   p[44] == link.mgmt_next && p[45] == 0) {
            if (p[40] != 1 && p[40] != 2) {
                join_failed("firmware failed to transmit WPA2 EAPOL");
            } else if (link.eapol_tx_kind == 0x030a) {
                ++link.eapol_m4_acked;
                if (s_wpa2_keys) {
                    printf("ax210: WPA2 message 4 TX completed, installing CCMP keys\n");
                    install_station_key(false);
                } else {
                    begin_stop("station-wpa2-exchanged", "WPA2 message 4 TX completed. PCI bus mastering disabled");
                }
            } else {
                ++link.eapol_m2_acked;
                printf("ax210: WPA2 message 2 TX completed\n");
            }
            link.eapol_tx_kind = 0;
        }
        return true;
    }
    bool associate = s_step == AX210_WAIT_ASSOC;
    if (s_step != AX210_WAIT_AUTH && !associate)
        return false;
    if ((packet->group == AX210_LEGACY_GROUP || packet->group == AX210_LONG_GROUP) &&
        packet->opcode == AX210_TX_CMD) {
        const uint8_t *p = packet->payload.data;
        // TX response v7 identifies the queue and next descriptor in
        // the payload. Each management exchange has one outstanding descriptor.
        if (packet->failed || packet->payload.length < 48 || p[0] != 1) {
            begin_stop("failed", associate ? "invalid association TX completion" : "invalid authentication TX completion");
        } else if ((p[36] | (uint16_t)p[37] << 8) == link.mgmt_queue && p[44] == link.mgmt_next && p[45] == 0) {
            if (associate) {
                link.assoc_tx_seen = true;
                link.assoc_tx_status = p[40];
            } else {
                link.tx_seen = true;
                link.tx_status = p[40];
            }
            if (p[40] != 1 && p[40] != 2)
                join_failed(associate ? "firmware failed to transmit the association request" :
                           "firmware failed to transmit the authentication request");
            else
                finish_station_exchange();
        }
        return true;
    }
    if (rx_mpdu) {
        if (!associate && s_wpa2_live)
            count_auth_rx(packet);
        bool auth_mpdu = !associate && ax210_is_auth_mpdu(packet->payload);
        if (auth_mpdu)
            ++link.auth_mpdus;
        if (packet->failed) {
            if (auth_mpdu)
                ++link.auth_unmatched;
            return true;
        }
        if (associate) {
            if (ax210_decode_assoc_reply(packet->payload, link.target, link.mac, &link.assoc_status, &link.assoc_aid, &link.assoc_ap)) {
                link.assoc_seen = true;
                if (link.assoc_status != 0)
                    join_failed("AP rejected association");
                else if (link.assoc_aid == 0 || link.assoc_aid > 2007)
                    begin_stop("failed", "AP returned an invalid association ID");
                else
                    finish_station_exchange();
            }
        } else if (ax210_decode_auth_reply(packet->payload, link.target, link.mac, &link.auth_status)) {
            link.auth_seen = true;
            if (link.auth_status != 0)
                join_failed("AP rejected open-system authentication");
            else
                finish_station_exchange();
        } else if (auth_mpdu) {
            ++link.auth_unmatched;
        }
        return true;
    }
    return false;
}

static void record_country_notice(const ax210_notification_t *packet)
{
    const uint8_t *p = packet->payload.data;
    if (packet->failed || packet->payload.length != 4) {
        begin_stop("failed", "invalid firmware country notification");
        return;
    }
    uint16_t mcc = p[0] | (uint16_t)p[1] << 8;
    if (mcc == 0)
        mcc = AX210_MCC_WORLD;
    if (mcc == link.mcc_notice && p[2] == link.mcc_notice_source)
        return;
    bool already_notified = link.mcc_notice != 0;
    link.mcc_notice = mcc;
    link.mcc_notice_source = p[2];
    link.mcc_refreshed = false;
    if (mcc != AX210_MCC_WORLD && mcc != link.country) {
        begin_stop("failed", "firmware country notification conflicts with the configured country");
    } else if ((already_notified && !scan_running()) ||
               (s_step >= AX210_WAIT_STATISTICS && s_step <= AX210_AUTHORIZED)) {
        begin_stop("failed", "firmware country changed during authentication setup");
    }
}

static void finish_passive_scan(void)
{
    if (link.scan_status == 1 && s_wpa2_live && link.mcc_notice && !link.mcc_refreshed) {
        send_channel_profile(AX210_WAIT_MCC_REFRESH, link.mcc_notice == AX210_MCC_WORLD ? 'Z' << 8 | 'Z' : link.mcc_notice,
                             link.mcc_notice == AX210_MCC_WORLD ? AX210_MCC_GET_CURRENT : link.mcc_notice_source);
        return;
    }
    if (link.scan_status != 1)
        begin_stop("failed", "firmware aborted or failed the passive scan");
    else if (s_assoc_prepare)
        prepare_station_phy();
    else
        begin_stop("scan-complete", "Passive scan completed. PCI bus mastering disabled");
}

static void record_beacon(const ax210_notification_t *packet)
{
    ax210_beacon_t beacon;
    ++link.scan_mpdus;
    if (packet->failed || !ax210_decode_beacon(packet->payload, link.scan_channels, &beacon))
        return;
    ++link.scan_beacons;
    for (unsigned i = 0; i < link.scan_count; ++i) {
        ax210_beacon_t *known = &link.scan_results[i];
        if (known->channel != beacon.channel || memcmp(known->bssid, beacon.bssid, sizeof(beacon.bssid)) != 0)
            continue;
        if ((known->ssid_length == 0 && beacon.ssid_length != 0) ||
            (beacon.ssid_length != 0 && beacon.signal_dbm > known->signal_dbm))
            *known = beacon;
        return;
    }
    if (link.scan_count < AX210_SCAN_RESULT_MAX) {
        link.scan_results[link.scan_count++] = beacon;
        return;
    }
    ++link.scan_dropped;
    // Preserve the configured network when an earlier channel filled the survey.
    if (s_assoc_bind && matches_ssid(&beacon)) {
        for (unsigned i = 0; i < link.scan_count; ++i) {
            if (!matches_ssid(&link.scan_results[i])) {
                link.scan_results[i] = beacon;
                break;
            }
        }
    }
}

typedef struct {
    uint32_t action, station_mask, key_id, flags;
    uint8_t key[32], tkip_mic_keys[16];
    uint64_t rx_sequence, tx_sequence;
} ax210_sec_key_t;

_Static_assert(sizeof(ax210_sec_key_t) == 80, "SEC_KEY_CMD v1 size");
_Static_assert(offsetof(ax210_sec_key_t, rx_sequence) == 64, "SEC_KEY_CMD RX sequence offset");

static void install_station_key(bool group)
{
    ax210_sec_key_t command = { .action = 1, .station_mask = 1, .flags = AX210_SEC_KEY_CCMP };
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    bool live = s_station.owner != NULL && !s_station.ended && s_station.keys_submitted &&
                s_station.tx.generation == s_station.generation;
    bool queued = false;
    if (live) {
        const os64_wifi_keys_t *keys = &s_station.keys;
        if (group) {
            command.key_id = keys->group_id;
            command.flags |= AX210_SEC_KEY_MULTICAST;
            // The EAPOL RSC is the little-endian 48-bit CCMP receive floor.
            for (unsigned i = 0; i < sizeof(keys->group_rsc); ++i)
                command.rx_sequence |= (uint64_t)keys->group_rsc[i] << (8 * i);
            link.installed_groups |= 1u << keys->group_id;
            for (unsigned tid = 0; tid < AX210_RX_TID_COUNT; ++tid)
                link.group_pn[keys->group_id][tid] = command.rx_sequence;
            memcpy(command.key, keys->group, sizeof(keys->group));
            crypto_wipe(&s_station.keys, sizeof(s_station.keys));
        } else {
            memcpy(command.key, keys->pairwise, sizeof(keys->pairwise));
            crypto_wipe(s_station.keys.pairwise, sizeof(s_station.keys.pairwise));
        }
        link.key_dma_index = link.next_command;
        queued = queue_command(group ? AX210_WAIT_GROUP_KEY : AX210_WAIT_PAIRWISE_KEY,
                               AX210_DATA_PATH_GROUP, AX210_SEC_KEY_CMD, 0,
                               &command, sizeof(command));
        link.key_dma_pending = queued;
    }
    crypto_wipe(&command, sizeof(command));
    spinlock_release_irqrestore(&s_station.lock, flags);
    if (!queued)
        begin_stop("failed", live ? "could not queue SEC_KEY_CMD" : "station key install lost its owner");
}

static void finish_key_install(void)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    bool live = s_station.owner != NULL && !s_station.ended;
    if (live)
        s_station.port_open = link.port_opened = true;
    spinlock_release_irqrestore(&s_station.lock, flags);
    if (live && s_wpa2_live) {
        s_recover_link = true;
        if (s_reconnect_delay == 0)
            s_reconnect_delay = 2;
    }
    if (!live) {
        begin_stop("failed", "station service exited before port authorization");
        return;
    }

    printf("ax210: group CCMP key acknowledged, station data port open\n");
    write_report(s_work_report, sizeof(s_work_report), "station-authorized",
                 s_wpa2_live ? "both keys acknowledged, starting Wi-Fi DHCP" :
                               "both keys acknowledged, observing the controlled port");
    append_scan_results(s_work_report, sizeof(s_work_report));
    publish_report(s_work_report);
    if (s_wpa2_traffic)
        link.probe_xid = random_u32();
    enter_step(AX210_AUTHORIZED, s_wpa2_rx ? AX210_RECYCLED_OBSERVE_US : AX210_AUTHORIZED_OBSERVE_US);
}

static void handle_command_reply(const ax210_notification_t *packet)
{
    if (s_step != AX210_WAIT_INIT_CONFIG && s_step != AX210_WAIT_NVM_ACK &&
        s_step != AX210_WAIT_NVM_INFO && s_step != AX210_WAIT_BT_CONFIG &&
        s_step != AX210_WAIT_MCC && s_step != AX210_WAIT_SCAN_CONFIG && s_step != AX210_WAIT_SCAN_ACK &&
        s_step != AX210_WAIT_PHY_CONTEXT && s_step != AX210_WAIT_RLC_CONFIG &&
        s_step != AX210_WAIT_MAC_CONTEXT && s_step != AX210_WAIT_BINDING &&
        s_step != AX210_WAIT_AP_PEER && s_step != AX210_WAIT_MGMT_QUEUE &&
        s_step != AX210_WAIT_ASSOC_PHY && s_step != AX210_WAIT_ASSOC_RLC && s_step != AX210_WAIT_DATA_QUEUE &&
        s_step != AX210_WAIT_MCC_REFRESH && s_step != AX210_WAIT_STATISTICS && s_step != AX210_WAIT_SESSION_ACK &&
        s_step != AX210_WAIT_ASSOC_PEER && s_step != AX210_WAIT_ASSOC_MAC && s_step != AX210_WAIT_TLC_CONFIG &&
        s_step != AX210_WAIT_GROUP_REMOVE && s_step != AX210_WAIT_DEVICE_POWER && s_step != AX210_WAIT_MAC_POWER && s_step != AX210_WAIT_PAIRWISE_KEY && s_step != AX210_WAIT_GROUP_KEY)
        return;
    if (packet->queue != 0 || packet->index != (uint8_t)(link.next_command - 1))
        return;
    // These legacy opcodes are sent with wide headers in the long group.
    bool group_matches = packet->group == link.expected_group ||
                         ((s_step == AX210_WAIT_BT_CONFIG || s_step == AX210_WAIT_MCC || s_step == AX210_WAIT_MCC_REFRESH ||
                           s_step == AX210_WAIT_PHY_CONTEXT || s_step == AX210_WAIT_ASSOC_PHY || s_step == AX210_WAIT_MAC_CONTEXT ||
                           s_step == AX210_WAIT_BINDING || s_step == AX210_WAIT_AP_PEER ||
                           s_step == AX210_WAIT_STATISTICS || s_step == AX210_WAIT_ASSOC_PEER ||
                           s_step == AX210_WAIT_ASSOC_MAC || s_step == AX210_WAIT_DEVICE_POWER || s_step == AX210_WAIT_MAC_POWER) &&
                          packet->group == AX210_LEGACY_GROUP);
    if (s_step == AX210_WAIT_TLC_CONFIG && group_matches && packet->opcode == link.expected_opcode) {
        // A completed but rejected optional table leaves command-rate TX usable.
        link.tlc_ready = !packet->failed && packet->payload.length == 0;
        ++link.command_replies;
        printd(DEBUG_NET, "ax210: station rate table %s (channel %u mask 0x%03x)\n",
               link.tlc_ready ? "accepted" : "unavailable", link.phy_channel, link.target->legacy_rates);
        send_command_word(AX210_WAIT_DEVICE_POWER, AX210_LONG_GROUP, AX210_DEVICE_POWER, 1);
        return;
    }
    bool key_reply = s_step == AX210_WAIT_PAIRWISE_KEY || s_step == AX210_WAIT_GROUP_KEY;
    if (key_reply && group_matches && packet->opcode == link.expected_opcode)
        clear_key_dma();
    if (packet->failed || !group_matches || packet->opcode != link.expected_opcode) {
        begin_stop("failed", key_reply ?
                   (s_step == AX210_WAIT_PAIRWISE_KEY ? "firmware rejected the pairwise CCMP key command" :
                    "firmware rejected the group CCMP key command") :
                   "firmware rejected the current command or returned the wrong ID");
        return;
    }
    ++link.command_replies;
    if (s_step == AX210_WAIT_GROUP_REMOVE) {
        if (packet->payload.length == 0)
            install_station_key(true);
        else
            begin_stop("failed", "unexpected group-key removal reply");
    } else if (key_reply) {
        if (packet->payload.length != 0) {
            begin_stop("failed", "unexpected SEC_KEY_CMD reply payload");
        } else if (s_step == AX210_WAIT_PAIRWISE_KEY) {
            link.pairwise_ack = true;
            printf("ax210: pairwise CCMP key acknowledged\n");
            install_station_key(true);
        } else {
            link.group_ack = true;
            if (link.rekeying) {
                // The reserved reply can now be transmitted with the existing PTK.
                link.rekeying = false;
                enter_step(AX210_AUTHORIZED, AX210_RECYCLED_OBSERVE_US);
                printd(DEBUG_BOOT, "ax210: installed rotated group key\n");
            } else {
                finish_key_install();
            }
        }
    } else if (s_step == AX210_WAIT_INIT_CONFIG) {
        send_command_word(AX210_WAIT_NVM_ACK, AX210_REGULATORY_GROUP, AX210_NVM_ACCESS_COMPLETE, 0);
    } else if (s_step == AX210_WAIT_NVM_ACK) {
        if (link.init_complete_seen)
            request_nvm_info();
        else
            enter_step(AX210_WAIT_INIT_COMPLETE, 2000000);
    } else if (s_step == AX210_WAIT_NVM_INFO) {
        configure_coexistence(packet);
    } else if (s_step == AX210_WAIT_BT_CONFIG) {
        link.bt_config_ack = true;
        printd(DEBUG_BOOT, "ax210: BT_CONFIG acknowledged\n");
        if (s_scan_prepare)
            request_channel_profile();
        else
            begin_stop("nvm-ready", "NVM_GET_INFO and BT_CONFIG replies received. PCI bus mastering disabled");
    } else if (s_step == AX210_WAIT_MCC) {
        configure_scan(packet);
    } else if (s_step == AX210_WAIT_SCAN_CONFIG) {
        link.scan_config_ack = true;
        if (s_scan_requested)
            start_passive_scan();
        else
            begin_stop("scan-configured", "SCAN_CFG reply received. PCI bus mastering disabled");
    } else if (s_step == AX210_WAIT_ASSOC_PHY) {
        configure_station_rx(AX210_WAIT_ASSOC_RLC);
    } else if (s_step == AX210_WAIT_ASSOC_RLC) {
        link.rx_chain_count = associated_rx_chains();
        configure_ap_peer(true);
    } else if (s_step == AX210_WAIT_PHY_CONTEXT) {
        link.phy_ack = true;
        configure_station_rx(AX210_WAIT_RLC_CONFIG);
    } else if (s_step == AX210_WAIT_RLC_CONFIG) {
        link.rlc_ack = true;
        link.rx_chain_count = 1;
        if (s_assoc_bind)
            configure_station_mac(NULL);
        else
            begin_stop("station-phy-ready", "Station PHY and RLC replies received. PCI bus mastering disabled");
    } else if (s_step == AX210_WAIT_MAC_CONTEXT) {
        link.mac_ack = true;
        bind_station_mac();
    } else if (s_step == AX210_WAIT_BINDING) {
        const ax210_fw_span_t status = packet->payload;
        if (status.length != 4 || status.data[0] || status.data[1] || status.data[2] || status.data[3]) {
            begin_stop("failed", "firmware rejected the station binding or returned invalid status");
            return;
        }
        link.binding_ack = true;
        if (s_assoc_queue)
            configure_ap_peer(false);
        else
            begin_stop("station-bound", "Station MAC and binding replies received. PCI bus mastering disabled");
    } else if (s_step == AX210_WAIT_AP_PEER) {
        // The low byte of ADD_STA status is 1 on success.
        if (packet->payload.length != 4 || packet->payload.data[0] != 1) {
            begin_stop("failed", "firmware rejected the AP peer or returned invalid ADD_STA status");
            return;
        }
        link.peer_ack = true;
        configure_tx_queue(false);
    } else if (s_step == AX210_WAIT_MGMT_QUEUE || s_step == AX210_WAIT_DATA_QUEUE) {
        const uint8_t *reply = packet->payload.data;
        link.queue_reply_bytes = packet->payload.length;
        if (packet->payload.length != 8) {
            begin_stop("failed", "invalid SCD_QUEUE_CONFIG reply size");
            return;
        }
        link.queue_reply_id = reply[0] | (uint16_t)reply[1] << 8;
        link.queue_reply_flags = reply[2] | (uint16_t)reply[3] << 8;
        link.queue_reply_write = reply[4] | (uint16_t)reply[5] << 8;
        link.queue_reply_reserved = reply[6] | (uint16_t)reply[7] << 8;
        // iwlwifi and iwx use the queue ID and cursor in this reply. Keep
        // the reply flags for diagnostics and use the packet's failed bit.
        if (link.queue_reply_id == 0 || link.queue_reply_id >= AX210_TX_QUEUE_COUNT) {
            begin_stop("failed", "SCD_QUEUE_CONFIG returned an invalid queue ID");
            return;
        }
        if (s_step == AX210_WAIT_MGMT_QUEUE && link.queue_reply_write != 0) {
            begin_stop("failed", "SCD_QUEUE_CONFIG returned a nonzero initial write pointer");
            return;
        }
        if (s_step == AX210_WAIT_DATA_QUEUE) {
            if (link.queue_reply_id == link.mgmt_queue || link.queue_reply_id >= AX210_RX_UNSOLICITED) {
                begin_stop("failed", "invalid or shared QoS transmit queue");
                return;
            }
            link.data_queue = link.queue_reply_id;
            link.data_next = link.queue_reply_write;
            configure_peer_rates();
            return;
        }
        link.mgmt_queue = link.queue_reply_id;
        if (s_assoc_auth)
            start_auth_preparation();
        else
            begin_stop("station-queue-ready", "AP peer and empty management queue acknowledged. PCI bus mastering disabled");
    } else if (s_step == AX210_WAIT_MCC_REFRESH) {
        if (!ax210_decode_mcc(packet, &link.mcc) || link.mcc.status > 1 ||
            (link.mcc.mcc != link.country && link.mcc.mcc != AX210_MCC_WORLD)) {
            begin_stop("failed", "firmware rejected the country profile refresh");
            return;
        }
        link.mcc_refreshed = true;
        if (!link.phy_channel) {
            link.scan_channels = (link.nvm.channels_2g & link.mcc.channels_2g) |
                                 (link.nvm.scan_5g & link.mcc.scan_5g);
            prepare_station_phy();
            return;
        }
        if ((station_tx_channels() & ax210_channel_bit(link.phy_channel)) == 0) {
            join_failed("the refreshed firmware profile disallows the selected transmit channel");
            return;
        }
        start_auth_preparation();
    } else if (s_step == AX210_WAIT_STATISTICS) {
        protect_auth_session();
    } else if (s_step == AX210_WAIT_SESSION_ACK) {
        if (link.session_started)
            post_station_frame(false);
        else
            enter_step(AX210_WAIT_SESSION_START, 200000);
    } else if (s_step == AX210_WAIT_ASSOC_PEER) {
        if (packet->payload.length != 4 || packet->payload.data[0] != 1) {
            begin_stop("failed", "firmware rejected the associated AP peer update");
            return;
        }
        link.assoc_peer_ack = true;
        printf("ax210: associated AP peer update acknowledged\n");
        enter_step(AX210_WAIT_ASSOC_BEACON, 400000);
    } else if (s_step == AX210_WAIT_ASSOC_MAC || s_step == AX210_WAIT_DEVICE_POWER || s_step == AX210_WAIT_MAC_POWER) {
        link.assoc_mac_ack = true;
        if (s_wpa2_live && s_step == AX210_WAIT_ASSOC_MAC) {
            if (link.phy.qos)
                configure_tx_queue(true);
            else
                configure_peer_rates();
        } else if (s_step == AX210_WAIT_DEVICE_POWER) {
            // MAC_PM_POWER_TABLE has a 40-byte client power table. Firmware
            // sends idle keepalives independently of client power saving.
            uint8_t power[40] = {0};
            uint64_t dtim_us = (uint64_t)link.target->beacon_interval * link.target->dtim_period * 1024;
            uint32_t seconds = (3 * dtim_us + 999999) / 1000000;
            if (seconds < 25)
                seconds = 25;
            uint16_t interval = seconds > UINT16_MAX ? UINT16_MAX : (uint16_t)seconds;
            power[4] = 1;
            memcpy(power + 6, &interval, sizeof(interval));
            send_command(AX210_WAIT_MAC_POWER, AX210_LONG_GROUP, AX210_MAC_POWER, 0, power, sizeof(power));
        } else if (s_wpa2_probe) {
            printf("ax210: associated on channel %u, AID %u, listening for WPA2 EAPOL\n", link.phy_channel, link.assoc_aid);
            enter_step(AX210_WAIT_EAPOL, AX210_EAPOL_OBSERVE_US);
            if (s_wpa2_handshake)
                station_associated();
        } else {
            begin_stop("station-associated", "AP and firmware accepted association. PCI bus mastering disabled");
        }
    } else if (link.scan_complete) {
        finish_passive_scan();
    } else {
        enter_step(AX210_WAIT_SCAN_COMPLETE, (link.scan_channels & ~AX210_LOW_BAND_MASK) ? 8000000 : 5000000);
    }
}

static void deliver_station_frame(const ax210_ccmp_rx_t *rx)
{
    size_t length;
    if (rx->ethertype == ETH_TYPE_ARP) {
        length = 28;
    } else if (rx->ethertype == ETH_TYPE_IPV4 && rx->network.length >= 20) {
        length = net_read16(rx->network.data + 2);
        if (length < 20)
            return;
    } else {
        return;
    }
    if (length > s_wifi_dev.mtu || length > rx->network.length)
        return;

    uint8_t frame[NET_FRAME_MAX];
    memcpy(frame, rx->destination, 6);
    memcpy(frame + 6, rx->source, 6);
    net_write16(frame + 12, rx->ethertype);
    memcpy(frame + ETH_HDR_LEN, rx->network.data, length);
    net_device_rx(&s_wifi_dev, frame, ETH_HDR_LEN + length);
}

// Sample accepted unicast descriptors, including each piece of a split
// A-MSDU. The PHY A-MPDU flag does not imply a negotiated Block Ack session.
static void record_unicast_rate(const uint8_t *desc, uint8_t tid)
{
    uint32_t rate;
    memcpy(&rate, desc + 36, sizeof(rate)); // RX_MPDU v3 rate_n_flags.
    __atomic_store_n(&s_last_rx_rate_flags, rate, __ATOMIC_RELAXED);
    __atomic_fetch_or(&s_rx_tid_mask, 1u << tid, __ATOMIC_RELAXED);
    if (desc[5] & (1u << 5))
        __atomic_add_fetch(&s_rx_ampdu, 1, __ATOMIC_RELAXED);
    unsigned mode = (rate >> 8) & 7u;
    unsigned width = (rate >> 11) & 7u;
    unsigned mcs = rate & (mode == 2 ? 7u : 15u);
    if ((mode == 2 || mode == 3) && (rate & (1u << 4)))
        __atomic_add_fetch(&s_rx_nss2, 1, __ATOMIC_RELAXED);
    if (mode <= 1)
        __atomic_add_fetch(&s_rx_legacy, 1, __ATOMIC_RELAXED);
    else if (mode <= 3 && mcs < 8)
        __atomic_add_fetch(&s_rx_mcs[mode - 2][mcs], 1, __ATOMIC_RELAXED);
    else
        __atomic_add_fetch(&s_rx_other, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&s_rx_width[width < 3 ? width : 3], 1, __ATOMIC_RELAXED);
}

static void observe_protected_rx(ax210_fw_span_t payload)
{
    ax210_ccmp_rx_t rx;
    ax210_ccmp_result_t result = ax210_decode_ccmp_rx(payload, link.target, link.mac, &rx);
    uint8_t expected = link.split_next;
    link.split_next = 0;
    if (result == AX210_CCMP_OTHER)
        return;
    if (result == AX210_CCMP_OK && rx.split && (!s_wpa2_live || !link.phy.mode))
        result = AX210_CCMP_FW_AMSDU;
    bool count = (kDebugLevel & DEBUG_NET) && !rx.group && s_wpa2_live;
    if (count) {
        __atomic_add_fetch(&s_ccmp_rx[result], 1, __ATOMIC_RELAXED);
        if (rx.retry) {
            __atomic_add_fetch(&s_rx_retry, 1, __ATOMIC_RELAXED);
            // Match the decoded denominator before key and packet number checks.
            if (result == AX210_CCMP_OK)
                __atomic_add_fetch(&s_rx_retry_decoded, 1, __ATOMIC_RELAXED);
        }
    }
    if (result != AX210_CCMP_OK)
        return;

    bool accepted = false;
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    if (s_station.port_open && (rx.group ? (link.installed_groups & (1u << rx.key_id)) != 0 : rx.key_id == 0)) {
        uint64_t *last = rx.group ? &link.group_pn[rx.key_id][rx.tid] : &link.pairwise_pn[rx.tid];
        // A split aggregate consumes one PN. Index 0 must advance it.
        // Later descriptors belong to that MPDU only while TID, sequence,
        // current pairwise PN and the next index all agree.
        bool continuation = rx.split && rx.subframe != 0;
        if (continuation && (rx.subframe != expected || rx.tid != link.split_tid ||
                             rx.sequence != link.split_sequence || rx.pn != *last)) {
            if (count)
                __atomic_add_fetch(&s_split_invalid, 1, __ATOMIC_RELAXED);
        } else if (!continuation && rx.pn <= *last) {
            ++link.protected_replays;
            if (count)
                __atomic_add_fetch(rx.pn == *last ? &s_rx_equal_pn : &s_rx_older_pn, 1, __ATOMIC_RELAXED);
        } else {
            *last = rx.pn;
            accepted = true;
            if (rx.split) {
                if (count) {
                    __atomic_add_fetch(&s_split_accepted, 1, __ATOMIC_RELAXED);
                    if (rx.subframe == 0)
                        __atomic_add_fetch(&s_split_first, 1, __ATOMIC_RELAXED);
                    if (rx.last_subframe)
                        __atomic_add_fetch(&s_split_last, 1, __ATOMIC_RELAXED);
                }
                if (!rx.last_subframe && rx.subframe < 127) {
                    link.split_sequence = rx.sequence;
                    link.split_tid = rx.tid;
                    link.split_next = rx.subframe + 1;
                }
            }
            if (rx.group)
                ++link.protected_group;
            else
                ++link.protected_unicast;
            if (s_wpa2_traffic && link.probe_sent != 0 && !link.probe_offer && rx.ethertype == 0x0800 &&
                ax210_match_offer(rx.network, link.mac, link.probe_xid)) {
                link.probe_offer = true;
                link.probe_offer_group = rx.group;
            }
        }
    } else if (count)
        __atomic_add_fetch(&s_rx_key_drop, 1, __ATOMIC_RELAXED);
    spinlock_release_irqrestore(&s_station.lock, flags);
    // Protocol handlers can enqueue a reply and therefore take the same lock.
    if (accepted && s_wpa2_live) {
        if (count)
            record_unicast_rate(payload.data, rx.tid);
        link.peer_seen = micros_now();
        if (rx.ethertype == 0x888e && !rx.group && memcmp(rx.source, link.target->bssid, 6) == 0) {
            if (rx.network.length < 4)
                return;
            // CCMP and link-layer padding can follow the EAPOL packet. The
            // EAPOL length delimits the authenticated input to the supplicant.
            size_t length = 4u + net_read16(rx.network.data + 2);
            if (length < 99 || length > rx.network.length || length > OS64_WIFI_EAPOL_MAX ||
                rx.network.data[0] == 0 || rx.network.data[0] > 3 || rx.network.data[1] != 3 ||
                rx.network.data[4] != 2 || net_read16(rx.network.data + 97) != length - 99)
                return;
            rx.network.length = length;
            ++link.runtime_eapol;
            // An encrypted pairwise initiation requests a fresh association.
            if (net_read16(rx.network.data + 5) == 0x008a)
                begin_stop("failed", "AP requested a new pairwise key");
            else if (!station_queue_eapol(rx.network))
                begin_stop("failed", "station service EAPOL receive window exhausted");
            return;
        }
    }
    if (accepted && s_wpa2_live && link.live_dhcp_started &&
        __atomic_load_n(&s_wifi_dev.link_up, __ATOMIC_ACQUIRE))
        deliver_station_frame(&rx);
}

// The firmware correlates one BAID with station zero and TID zero.
// Validate the MPDU before moving the receive window. Packet numbers
// are checked by observe_protected_rx in delivery order.
static void deliver_ordered(ax210_fw_span_t payload)
{
    if (s_step == AX210_AUTHORIZED || link.rekeying)
        observe_protected_rx(payload);
}

static bool order_rx_data(ax210_fw_span_t payload)
{
    if (!link.ba_active || payload.length < 64)
        return false;
    uint32_t info;
    memcpy(&info, payload.data + 16, sizeof(info));
    if (((info >> 24) & 127u) != link.baid)
        return false;
    ax210_ccmp_rx_t rx;
    ax210_ccmp_result_t result = ax210_decode_ccmp_rx(payload, link.target, link.mac, &rx);
    if (result != AX210_CCMP_OK || rx.group || rx.tid != 0 || rx.key_id != 0)
        return false;
    // Measure in DMA order. The PHY toggle tracks an aggregate, whereas
    // the ordered delivery path can cross releases and skip duplicates.
    if ((kDebugLevel & DEBUG_NET) && (payload.data[5] & (1u << 5))) {
        bool toggle = (payload.data[5] & (1u << 6)) != 0;
        if (!link.ampdu_seen || toggle != link.ampdu_toggle)
            __atomic_add_fetch(&s_ampdu_runs, 1, __ATOMIC_RELAXED);
        link.ampdu_seen = true;
        link.ampdu_toggle = toggle;
        __atomic_add_fetch(&s_ampdu_descriptors, 1, __ATOMIC_RELAXED);
    }
    unsigned sn = (info >> 12) & 4095u;
    bool queued = sn == rx.sequence && !(info & (1u << 31)) &&
        ax210_reorder_push(&s_order, micros_now(), sn, info & 4095u, rx.pn,
                           rx.subframe, !rx.split || rx.last_subframe, payload);
    __atomic_add_fetch(queued ? &s_ba_ordered : &s_ba_ignored, 1, __ATOMIC_RELAXED);
    return true;
}

// knet owns the reorder window. The transmit mailbox reads its ACK policy
// under the station lock. Diagnostic trials leave that policy to the operator.
static void set_rx_ba_active(bool active)
{
    link.ba_active = active;
    if (automatic_rx_ba()) {
        uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
        s_station.merge_acks = active && !link.ba_cancel && s_station.port_open;
        spinlock_release_irqrestore(&s_station.lock, flags);
    }
}

static void handle_baid_reply(const ax210_notification_t *packet)
{
    link.ba_command_deadline = 0;
    if (packet->failed || packet->payload.length != 4) {
        fail_rx_ba("invalid receive Block Ack command reply");
        return;
    }
    uint32_t id;
    memcpy(&id, packet->payload.data, sizeof(id));
    if (link.ba_removing) {
        if (id != 0 && id != link.baid) {
            fail_rx_ba("firmware did not remove receive Block Ack session");
            return;
        }
        // The link stays authorized on DELBA. Firmware has stopped releasing
        // this BAID, so deliver its buffered frames before resuming direct RX.
        ax210_reorder_flush(&s_order);
        set_rx_ba_active(false);
        link.ba_removing = link.ba_cancel = false;
        __atomic_add_fetch(&s_ba_stops, 1, __ATOMIC_RELAXED);
    } else if (id >= 32) {
        __atomic_add_fetch(&s_ba_rejects, 1, __ATOMIC_RELAXED);
        if (!link.ba_cancel)
            post_block_ack_response(&link.ba_request, false);
        link.ba_cancel = false;
    } else {
        link.baid = id;
        link.ampdu_seen = false;
        ax210_reorder_start(&s_order, link.ba_request.start_sequence, deliver_ordered);
        set_rx_ba_active(true);
        __atomic_add_fetch(&s_ba_starts, 1, __ATOMIC_RELAXED);
        if (!link.ba_cancel)
            post_block_ack_response(&link.ba_request, true);
    }
}

static void handle_rx_release(const ax210_notification_t *packet)
{
    uint32_t info;
    if (packet->opcode == AX210_FRAME_RELEASE && packet->payload.length == 4) {
        memcpy(&info, packet->payload.data, sizeof(info));
        if ((info & 255u) != link.baid)
            return;
        info >>= 16;
    } else if (packet->opcode == AX210_BAR_RELEASE && packet->payload.length == 8) {
        uint32_t sta_tid;
        memcpy(&sta_tid, packet->payload.data, sizeof(sta_tid));
        memcpy(&info, packet->payload.data + 4, sizeof(info));
        if ((sta_tid & 511u) || ((info >> 24) & 63u) != link.baid)
            return;
    } else
        return;
    __atomic_add_fetch(&s_ba_releases, 1, __ATOMIC_RELAXED);
    ax210_reorder_release(&s_order, info & 4095u);
}

static void handle_packet(const ax210_notification_t *packet)
{
    link.last_rx_group = packet->group;
    link.last_rx_opcode = packet->opcode;
    link.last_rx_queue = packet->queue;
    link.last_rx_index = packet->index;
    if (link.ba_command_deadline && packet->group == AX210_DATA_PATH_GROUP &&
        packet->opcode == AX210_BAID_CONFIG && packet->queue == 0 &&
        packet->index == (uint8_t)(link.next_command - 1)) {
        handle_baid_reply(packet);
        return;
    }
    if (link.ba_active && !packet->failed && packet->group == AX210_LEGACY_GROUP &&
        (packet->queue & AX210_RX_UNSOLICITED) &&
        (packet->opcode == AX210_BAR_RELEASE || packet->opcode == AX210_FRAME_RELEASE)) {
        handle_rx_release(packet);
        return;
    }
    if (packet->opcode == AX210_NOTIF_BA && packet->group == AX210_LEGACY_GROUP &&
        s_step == AX210_AUTHORIZED) {
        handle_ba_progress(packet);
        return;
    }
    if (packet->group == AX210_LEGACY_GROUP && packet->opcode == AX210_NOTIF_ERROR) {
        begin_stop("failed", "firmware reported an error during initialization");
        return;
    }
    if (s_step == AX210_WAIT_ALIVE && packet->group == AX210_LEGACY_GROUP &&
        packet->opcode == AX210_NOTIF_ALIVE) {
        if (!ax210_decode_alive(packet, &link.alive) || link.alive.status != 0xcafe || packet->failed) {
            begin_stop("failed", "firmware returned an invalid ALIVE notification");
            return;
        }
        printd(DEBUG_BOOT, "ax210: firmware ALIVE, status 0x%04x sku %08x/%08x/%08x\n",
               link.alive.status, link.alive.sku[0], link.alive.sku[1], link.alive.sku[2]);
        begin_pnvm();
        return;
    }
    if (s_assoc_auth && link.country != 0 &&
        (packet->group == AX210_LEGACY_GROUP || packet->group == AX210_LONG_GROUP) &&
        packet->opcode == AX210_MCC_CHUB_UPDATE && (packet->queue & AX210_RX_UNSOLICITED) != 0) {
        record_country_notice(packet);
        return;
    }
    if (s_wpa2_live && s_step == AX210_AUTHORIZED && !packet->failed &&
        packet->group == AX210_LEGACY_GROUP && packet->opcode == AX210_MISSED_BEACONS &&
        (packet->queue & AX210_RX_UNSOLICITED) != 0 && packet->payload.length == 20) {
        uint32_t id, missed;
        memcpy(&id, packet->payload.data, sizeof(id));
        memcpy(&missed, packet->payload.data + 4, sizeof(missed));
        if (id == 0 && missed >= 20)
            join_failed("lost associated AP beacons");
        return;
    }
    if (s_wpa2_rx && (s_step == AX210_AUTHORIZED || link.rekeying) && !packet->failed &&
        packet->group == AX210_LEGACY_GROUP && packet->opcode == AX210_NOTIF_RX_MPDU &&
        (packet->queue & AX210_RX_UNSOLICITED) != 0) {
        // Count firmware-reported errors before decode_mpdu discards the frame.
        // With a failed CRC even the addresses can be corrupt, so these are radio-wide.
        if (s_wpa2_live && (kDebugLevel & DEBUG_NET) && packet->payload.length >= 14) {
            unsigned status = packet->payload.data[12];
            if (!(status & 1u))
                __atomic_add_fetch(&s_rx_crc_errors, 1, __ATOMIC_RELAXED);
            if (!(status & 2u))
                __atomic_add_fetch(&s_rx_overrun_errors, 1, __ATOMIC_RELAXED);
        }
        if (s_wpa2_live && ax210_decode_departure(packet->payload, link.target, link.mac, &link.link_departure_reason)) {
            const char *kind = packet->payload.data[64] == 0xc0 ? "deauthentication" : "disassociation";
            printd(DEBUG_BOOT, "ax210: %s reason=%u last_data_ack_us=%lu now_us=%lu runtime_eapol=%u\n",
                   kind, link.link_departure_reason, (unsigned long)link.last_data_ack,
                   (unsigned long)micros_now(), link.runtime_eapol);
            join_failed("AP disassociated the station");
        } else {
            // The AP may retry message 3 in cleartext if our original M4
            // failed to reach its supplicant. Forward it for MIC and replay
            // validation. A duplicate M4 never carries a key install action.
            bool first;
            ax210_fw_span_t eapol;
            if (s_wpa2_live && ax210_decode_eapol_key(packet->payload, link.target, link.mac, &first, &eapol) &&
                net_read16(eapol.data + 5) == 0x13ca) {
                ++link.runtime_eapol;
                station_queue_eapol(eapol);
                return;
            }
            if ((link.ba_active || link.ba_command_deadline) &&
                ax210_peer_ends_rx_ba(packet->payload, link.target, link.mac)) {
                link.ba_cancel = true;
                return;
            }
            ax210_addba_t request;
            if (link.phy.mode && ax210_decode_addba(packet->payload, link.target, link.mac, &request)) {
                handle_addba(&request);
                return;
            }
            ax210_beacon_t beacon;
            if (s_wpa2_live && ax210_decode_beacon(packet->payload, ax210_channel_bit(link.phy_channel), &beacon) &&
                memcmp(beacon.bssid, link.target->bssid, 6) == 0) {
                if (beacon.channel_switch) {
                    begin_stop("failed", "AP announced a channel change; rescan required");
                    return;
                }
                if (!beacon_supports_station(&beacon)) {
                    join_failed("AP changed its QoS or channel parameters");
                    return;
                }
                link.receiving_beacons = true;
                link.peer_seen = micros_now();
            } else if (!order_rx_data(packet->payload))
                observe_protected_rx(packet->payload);
        }
        return;
    }
    if (s_wpa2_probe && link.assoc_posted && link.eapol_m4_acked == 0 && !packet->failed &&
        packet->group == AX210_LEGACY_GROUP && packet->opcode == AX210_NOTIF_RX_MPDU &&
        (packet->queue & AX210_RX_UNSOLICITED) != 0) {
        ++link.eapol_rx_mpdus;
        bool message_one;
        ax210_fw_span_t frame;
        if (ax210_decode_eapol_key(packet->payload, link.target, link.mac, &message_one, &frame)) {
            if (s_wpa2_handshake && !station_queue_eapol(frame)) {
                begin_stop("failed", "station service EAPOL receive window exhausted");
                return;
            }
            ++link.eapol_keys;
            if (message_one && ++link.eapol_m1 == 1)
                printf("ax210: received WPA2 message 1 of 4 from the associated AP\n");
        }
    }
    if (s_assoc_auth && handle_auth_packet(packet))
        return;
    if ((packet->queue & AX210_RX_UNSOLICITED) == 0) {
        handle_command_reply(packet);
        return;
    }
    if (scan_running()) {
        if (packet->group == AX210_LEGACY_GROUP && packet->opcode == AX210_NOTIF_RX_MPDU) {
            record_beacon(packet);
        } else if ((packet->group == AX210_LEGACY_GROUP || packet->group == AX210_LONG_GROUP) &&
                   packet->opcode == AX210_NOTIF_SCAN_COMPLETE && !packet->failed &&
                   ax210_scan_complete(packet->payload, link.scan_uid, &link.scan_status)) {
            link.scan_complete = true;
            if (s_step == AX210_WAIT_SCAN_COMPLETE)
                finish_passive_scan();
        }
        return;
    }
    if (s_step == AX210_WAIT_PNVM && packet->group == AX210_REGULATORY_GROUP &&
        packet->opcode == AX210_NOTIF_PNVM_COMPLETE) {
        if (packet->failed || !ax210_decode_pnvm_status(packet, &link.pnvm_status)) {
            begin_stop("failed", "invalid PNVM_INIT_COMPLETE notification");
            return;
        }
        // iwx and iwlwifi advance on the completion itself. Keep its status
        // word for diagnostics and verify initialization with the NVM reply.
        printd(DEBUG_BOOT, "ax210: PNVM %08x completion status 0x%08x (%u bytes)\n",
               link.pnvm_version, link.pnvm_status, link.pnvm_bytes);
        send_command_word(AX210_WAIT_INIT_CONFIG, AX210_SYSTEM_GROUP, AX210_INIT_EXTENDED_CFG, AX210_INIT_NVM);
    } else if ((s_step == AX210_WAIT_NVM_ACK || s_step == AX210_WAIT_INIT_COMPLETE) &&
               packet->group == AX210_LEGACY_GROUP && packet->opcode == AX210_NOTIF_INIT_COMPLETE) {
        link.init_complete_seen = true;
        if (s_step == AX210_WAIT_INIT_COMPLETE)
            request_nvm_info();
    }
}

static void offer_rx(uint16_t count)
{
    // The RFH pointer advances in groups of eight. This probe offers
    // previously unused pages and stops before the ring can wrap.
    __atomic_thread_fence(__ATOMIC_RELEASE);
    csr_write(AX210_RX_DOORBELL, count);
    link.rx_offered = count;
}

static void stage_rx_buffer(uint16_t token)
{
    uint64_t address = s_rx_phys + token * PAGE_SIZE;
    void *buffer = (void *)PHYS_TO_VIRT(address);
    // Clear the notification header before allowing firmware to reuse the page.
    memset(buffer, 0, 8);
    s_dma->rx_free[link.rx_prepared++ % AX210_RX_COUNT] =
        (ax210_rx_transfer_t){ .token = token, .address = address };
}

static void publish_recycled_rx(void)
{
    uint64_t aligned = link.rx_prepared & ~(uint64_t)(AX210_FIRST_RX - 1);
    if (aligned == link.rx_published)
        return;

    // Tokens staged in the trailing partial group are still host-owned.
    for (uint64_t slot = link.rx_published; slot < aligned; ++slot) {
        uint16_t token = s_dma->rx_free[slot % AX210_RX_COUNT].token;
        link.rx_owned[token / 64] |= 1ull << (token % 64);
    }
    link.rx_published = aligned;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    csr_write(AX210_RX_DOORBELL, aligned % AX210_RX_COUNT);
}

static void start_rx_recycling(void)
{
    // Carry the one-shot window forward without moving in-flight descriptors.
    // The eight withheld pages keep the circular producer behind the reader.
    link.rx_prepared = link.rx_published = link.rx_offered;
    link.rx_completed = link.rx_cursor;
    for (uint16_t token = 0; token < link.rx_offered; ++token) {
        uint64_t bit = 1ull << (token % 64);
        if (link.rx_seen[token / 64] & bit)
            stage_rx_buffer(token);
        else
            link.rx_owned[token / 64] |= bit;
    }
    link.rx_recycling = true;
    publish_recycled_rx();
}

static bool rx_service_interrupted(void)
{
    return s_step == AX210_IDLE || s_step == AX210_WAIT_STOP ||
           s_step == AX210_WAIT_STOP_RESET || s_step == AX210_WAIT_FAULT_ACCESS ||
           s_step == AX210_WAIT_PNVM_ACCESS;
}

static void drain_recycled_rx(unsigned head)
{
    const unsigned mask = AX210_RX_COUNT - 1;
    unsigned remaining = AX210_RX_BUDGET;
    for (;;) {
        unsigned ready = (head - (unsigned)link.rx_completed) & mask;
        if (ready > link.rx_published - link.rx_completed) {
            begin_stop("failed", "RX completion head exceeded the published circular window");
            return;
        }
        if (!ready)
            break;
        if (!remaining) {
            // knet is running. Leave its bell set for the next pass without
            // asking the scheduler to interrupt this one.
            doorbell_raise(&kNetDoorbell);
            break;
        }
        unsigned count = ready < remaining ? ready : remaining;
        remaining -= count;
        for (unsigned i = 0; i < count; ++i) {
            const ax210_rx_completion_t *entry = &s_dma->rx_used[link.rx_completed & mask];
            uint16_t token = entry->token;
            if (token >= link.rx_offered) {
                begin_stop("failed", "invalid circular RX completion");
                return;
            }
            uint64_t bit = 1ull << (token % 64);
            if ((link.rx_owned[token / 64] & bit) == 0) {
                begin_stop("failed", "circular RX completion named a host-owned buffer");
                return;
            }
            link.rx_owned[token / 64] &= ~bit;
            ++link.rx_completed;
            bool more_fragments = (entry->flags & 1u) != 0;
            bool fragmented = link.rx_next_fragment || more_fragments;
            link.rx_next_fragment = more_fragments;
            if (fragmented) {
                // This path accepts one complete notification per DMA buffer.
                if (s_wpa2_live && (kDebugLevel & DEBUG_NET))
                    __atomic_add_fetch(&s_rx_fragment_buffers, 1, __ATOMIC_RELAXED);
                stage_rx_buffer(token);
                continue;
            }
            const uint8_t *buffer = (const uint8_t *)PHYS_TO_VIRT(s_rx_phys + token * PAGE_SIZE);
            ax210_notification_t packet;
            ax210_rx_result_t result = ax210_decode_rx(buffer, PAGE_SIZE, &packet);
            if (result == AX210_RX_MALFORMED) {
                begin_stop("failed", "malformed firmware notification in circular RX");
                return;
            }
            if (result == AX210_RX_PACKET)
                handle_packet(&packet);
            if (rx_service_interrupted())
                return;
            stage_rx_buffer(token);
        }
        // Return complete groups and include arrivals during delivery in
        // this turn while the remaining notification budget permits.
        publish_recycled_rx();
        head = __atomic_load_n(&s_dma->completion_head, __ATOMIC_ACQUIRE) & mask;
    }
}

static const char *timeout_reason(void)
{
    switch (s_step) {
    case AX210_WAIT_ALIVE:
        return link.rx_offered ? "timed out waiting for DMA ALIVE notification"
                            : "timed out waiting for RFH-ready cause";
    case AX210_WAIT_PNVM:
        return "timed out waiting for PNVM_INIT_COMPLETE";
    case AX210_WAIT_INIT_CONFIG:
        return "timed out waiting for INIT_EXTENDED_CFG reply";
    case AX210_WAIT_NVM_ACK:
        return "timed out waiting for NVM_ACCESS_COMPLETE reply";
    case AX210_WAIT_INIT_COMPLETE:
        return "timed out waiting for INIT_COMPLETE notification";
    case AX210_WAIT_NVM_INFO:
        return "timed out waiting for NVM_GET_INFO reply";
    case AX210_WAIT_BT_CONFIG:
        return "timed out waiting for BT_CONFIG reply";
    case AX210_WAIT_MCC:
        return "timed out waiting for MCC_UPDATE reply";
    case AX210_WAIT_SCAN_CONFIG:
        return "timed out waiting for SCAN_CFG reply";
    case AX210_WAIT_SCAN_ACK:
        return "timed out waiting for passive SCAN_REQ_UMAC reply";
    case AX210_WAIT_SCAN_COMPLETE:
        return "timed out waiting for passive scan completion";
    case AX210_WAIT_ASSOC_PHY:
    case AX210_WAIT_PHY_CONTEXT:
        return "timed out waiting for PHY_CONTEXT reply";
    case AX210_WAIT_ASSOC_RLC:
    case AX210_WAIT_RLC_CONFIG:
        return "timed out waiting for RLC_CONFIG reply";
    case AX210_WAIT_MAC_CONTEXT:
        return "timed out waiting for MAC_CONTEXT reply";
    case AX210_WAIT_BINDING:
        return "timed out waiting for BINDING_CONTEXT reply";
    case AX210_WAIT_AP_PEER:
        return "timed out waiting for ADD_STA reply";
    case AX210_WAIT_DATA_QUEUE:
    case AX210_WAIT_MGMT_QUEUE:
        return "timed out waiting for SCD_QUEUE_CONFIG reply";
    case AX210_WAIT_MCC_REFRESH:
        return "timed out waiting for the refreshed MCC_UPDATE profile";
    case AX210_WAIT_STATISTICS:
        return "timed out waiting for STATISTICS reply";
    case AX210_WAIT_SESSION_ACK:
        return "timed out waiting for SESSION_PROTECTION reply";
    case AX210_WAIT_SESSION_START:
        return "timed out waiting for the authentication session to start";
    case AX210_WAIT_AUTH:
        return link.tx_seen ? "timed out waiting for the AP authentication reply" :
                           "timed out waiting for authentication TX completion";
    case AX210_WAIT_ASSOC:
        return link.assoc_tx_seen ? "timed out waiting for the AP association reply" :
                                 "timed out waiting for association TX completion";
    case AX210_WAIT_ASSOC_PEER:
        return "timed out waiting for associated ADD_STA reply";
    case AX210_WAIT_ASSOC_BEACON:
        return "timed out waiting for an AP beacon with DTIM timing after association";
    case AX210_WAIT_TLC_CONFIG:
        return "timed out waiting for the firmware rate table";
    case AX210_WAIT_DEVICE_POWER:
        return "timed out waiting for the device power configuration";
    case AX210_WAIT_MAC_POWER:
        return "timed out waiting for the MAC keepalive configuration";
    case AX210_WAIT_ASSOC_MAC:
        return "timed out waiting for associated MAC_CONTEXT reply";
    case AX210_WAIT_PAIRWISE_KEY:
        return "timed out waiting for pairwise CCMP key acknowledgement";
    case AX210_WAIT_GROUP_KEY:
        return "timed out waiting for group CCMP key acknowledgement";
    case AX210_WAIT_EAPOL:
        if (link.eapol_tx_kind)
            return "timed out waiting for EAPOL TX completion";
        if (link.eapol_m2_acked)
            return "timed out waiting for a valid WPA2 message 3";
        return link.eapol_m1 ? "timed out waiting for WPA2 message 2" :
                            "timed out waiting for WPA2 message 1";
    default:
        return "firmware initialization timed out";
    }
}

static bool station_post_eapol(void);

static void service_traffic_probe(void)
{
    if (link.probe_offer && link.probe_acked != 0) {
        begin_stop("station-traffic-verified", "protected DHCP discover and matching offer. PCI bus mastering disabled");
    } else if (link.probe_tx_pending && micros_now() >= link.probe_due) {
        begin_stop("failed", "timed out waiting for protected DHCP discover TX completion");
    } else if (expired() || (link.probe_sent == AX210_PROBE_TX_LIMIT && micros_now() >= link.probe_due)) {
        begin_stop("failed", link.probe_acked ? "no matching protected DHCP offer" :
                                            "firmware did not transmit the protected DHCP discover");
    } else if (!link.probe_tx_pending && micros_now() >= link.probe_due &&
               !post_protected_discover()) {
        begin_stop("failed", "station owner departed before protected transmit");
    }
}

static void wait_for_auth_retry(void)
{
    // Keep draining management traffic while the old session expires.
    if (!link.rx_recycling)
        start_rx_recycling();
    char *report = s_work_report;
    write_report(report, sizeof(s_work_report), "station-auth-retry-wait",
                 "AP authentication reply timed out; waiting to start a new session");
    publish_report(report);
    printf("ax210: authentication round %u of %u timed out, retrying in %u seconds\n",
           link.auth_round, AX210_AUTH_ROUND_LIMIT, AX210_AUTH_RETRY_SECONDS);
    enter_step(AX210_WAIT_AUTH_RETRY, AX210_AUTH_RETRY_SECONDS * 1000000u);
}

static void retry_auth_session(void)
{
    // The firmware's previous 1600 TU session has elapsed during the backoff.
    protect_auth_session();
    if (s_step != AX210_WAIT_SESSION_ACK)
        return;
    char *report = s_work_report;
    write_report(report, sizeof(s_work_report), "station-auth-retrying",
                 "starting a new AP authentication session");
    publish_report(report);
    printf("ax210: starting authentication round %u of %u\n", link.auth_round, AX210_AUTH_ROUND_LIMIT);
}

// Returns false if RX stopped the device or just transitioned to circular RX.
static bool service_bootstrap_rx(void)
{
    uint16_t head = __atomic_load_n(&s_dma->completion_head, __ATOMIC_ACQUIRE) & 0xfffu;
    if (head > link.rx_offered || head < link.rx_cursor) {
        begin_stop("failed", "RX completion head is outside the bootstrap window");
        return false;
    }
    for (unsigned budget = AX210_RX_BUDGET; link.rx_cursor < head && budget > 0; --budget) {
        const ax210_rx_completion_t *entry = &s_dma->rx_used[link.rx_cursor++];
        uint16_t token = entry->token;
        if (token >= link.rx_offered || (entry->flags & 1u) != 0 ||
            (link.rx_seen[token / 64] & (1ull << (token % 64))) != 0) {
            begin_stop("failed", "invalid RX completion token during bootstrap");
            return false;
        }
        link.rx_seen[token / 64] |= 1ull << (token % 64);
        const uint8_t *buffer = (const uint8_t *)PHYS_TO_VIRT(s_rx_phys + token * PAGE_SIZE);
        ax210_notification_t packet;
        ax210_rx_result_t result = ax210_decode_rx(buffer, PAGE_SIZE, &packet);
        if (result == AX210_RX_MALFORMED) {
            begin_stop("failed", "malformed firmware notification");
            return false;
        }
        if (result == AX210_RX_PACKET)
            handle_packet(&packet);
        if (rx_service_interrupted())
            return false;
    }
    if ((s_wpa2_rx && s_step == AX210_AUTHORIZED) ||
        (s_wpa2_live && scan_running() &&
         link.rx_offered == AX210_RX_COUNT - AX210_FIRST_RX)) {
        start_rx_recycling();
        return false;
    }
    if (link.rx_offered != 0 && link.rx_cursor == link.rx_offered) {
        if (link.rx_offered >= AX210_RX_COUNT - AX210_FIRST_RX) {
            if (s_step == AX210_AUTHORIZED)
                begin_stop("station-keys-verified", "authorized RX observation window consumed. PCI bus mastering disabled");
            else
                begin_stop("failed", "firmware probe exhausted its RX window");
            return false;
        }
        offer_rx(link.rx_offered + AX210_FIRST_RX);
    }
    return true;
}

static void set_collecting_tx(bool collecting)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    s_station.collecting_tx = collecting;
    spinlock_release_irqrestore(&s_station.lock, flags);
}

static void service_firmware(void)
{
    if (scan_running() && !radio_enabled()) {
        begin_stop("failed", "radio switch disabled during passive scan");
        return;
    }
    if (s_step >= AX210_WAIT_PHY_CONTEXT && s_step <= AX210_AUTHORIZED &&
        !(s_wpa2_live && s_step == AX210_AUTHORIZED) && !radio_enabled()) {
        begin_stop("failed", "radio switch disabled during station setup");
        return;
    }
    uint32_t cause, fh;
    uint32_t fh_error = AX210_FH_ERROR;
    if (link.msix_configured) {
        cause = __atomic_exchange_n(&s_irq_hw, 0, __ATOMIC_ACQUIRE);
        fh = __atomic_exchange_n(&s_irq_fh, 0, __ATOMIC_ACQUIRE);
        fh_error = AX210_MSIX_FH_ERROR;
    } else {
        cause = csr_read(AX210_CSR_INT);
        fh = csr_read(AX210_CSR_FH_INT);
        if (cause != 0)
            csr_write(AX210_CSR_INT, cause);
        if (fh != 0)
            csr_write(AX210_CSR_FH_INT, fh);
    }
    link.last_int |= cause;
    link.last_fh |= fh;
    if ((cause & (AX210_INT_FW_ERROR | AX210_INT_HW_ERROR)) != 0 || (fh & fh_error) != 0) {
        const char *setup = qos_setup_step();
        memset(&s_fault, 0, sizeof(s_fault));
        uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
        s_fault.generation = s_station.generation;
        spinlock_release_irqrestore(&s_station.lock, flags);
        s_fault.association_step = setup ? setup : s_step == AX210_AUTHORIZED ? "authorized" : "initialization";
        s_fault.group = link.expected_group;
        s_fault.opcode = link.expected_opcode;
        s_fault.index = (uint8_t)(link.next_command - 1);
        s_fault.channel = link.phy_channel;
        s_fault.width = link.phy_channel ? 20u << link.phy.width : 0;
        s_fault.hw = cause;
        s_fault.fh = fh;
        s_fault.tx_next = live_cursor();
        s_fault.tx_length = link.live_tx_pending ?
            link.live_tx[(live_cursor() - link.live_tx_pending) % AX210_LIVE_TX_WINDOW].length : 0;
        s_fault.capture = (s_step == AX210_AUTHORIZED || (setup && (kDebugLevel & DEBUG_NET))) && s_wpa2_live &&
                          cause != UINT32_MAX && fh != UINT32_MAX &&
                          (cause & AX210_INT_FW_ERROR) != 0;
        const char *reason = setup ? "device fault during Wi-Fi association setup" :
                             s_step != AX210_AUTHORIZED ? "device fault during firmware initialization" :
                             cause == UINT32_MAX || fh == UINT32_MAX ? "AX210 register access lost on the Wi-Fi link" :
                             (cause & AX210_INT_FW_ERROR) != 0 ? "AX210 firmware fault on the authorized Wi-Fi link" :
                             "AX210 hardware or DMA fault on the authorized Wi-Fi link";
        begin_stop("failed", reason);
        return;
    }
    if (s_step == AX210_AUTHORIZED && s_wpa2_live) {
        // A radio-switch edge shares the RX vector. Check its level before
        // draining or posting data. The deadline also catches a missed edge.
        uint64_t now = micros_now();
        if ((link.msix_configured && (cause & AX210_MSIX_RF_KILL)) || now >= link.radio_check_due) {
            if (!radio_enabled()) {
                begin_stop("failed", "radio switch disabled on the connected station");
                return;
            }
            link.radio_check_due = now + 1000000;
        }
    }
    if (link.rx_offered == 0 && (cause & AX210_INT_ALIVE) != 0) {
        // The CSR cause signals that the firmware programmed RFH. Offer the
        // first buffers now, then wait for a separate valid DMA notification.
        offer_rx(AX210_FIRST_RX);
    }

    if (link.rx_recycling) {
        unsigned head = __atomic_load_n(&s_dma->completion_head, __ATOMIC_ACQUIRE) & (AX210_RX_COUNT - 1);
        bool collect_tx = s_step == AX210_AUTHORIZED && s_wpa2_live &&
                          head != (link.rx_completed & (AX210_RX_COUNT - 1));
        if (collect_tx)
            set_collecting_tx(true);
        drain_recycled_rx(head);
        // Re-arm the empty-mailbox wake before the final TX check, under
        // the producers' lock. An enqueue on either side has a consumer.
        if (collect_tx)
            set_collecting_tx(false);
        if (rx_service_interrupted())
            return;
        if (s_step == AX210_AUTHORIZED) {
            if (s_wpa2_live)
                service_live_link();
            else if (s_wpa2_traffic)
                service_traffic_probe();
            else if (expired())
                begin_stop("station-rx-observed", "protected RX observation complete. PCI bus mastering disabled");
            return;
        }
    } else if (!service_bootstrap_rx()) {
        return;
    }
    if (s_wpa2_handshake && s_step == AX210_WAIT_EAPOL && !expired() && !station_post_eapol()) {
        begin_stop("failed", "invalid or exhausted WPA2 transmit window");
        return;
    }
    if (expired()) {
        if (s_step == AX210_AUTHORIZED) {
            begin_stop("station-keys-verified", "controlled port observation complete. PCI bus mastering disabled");
        } else if (!s_wpa2_handshake && s_step == AX210_WAIT_EAPOL && link.eapol_m1 != 0) {
            begin_stop("station-eapol-ready", "WPA2 message 1 received. PCI bus mastering disabled");
        } else if (s_assoc_join && s_step == AX210_WAIT_AUTH && link.tx_seen && !link.auth_seen &&
                   micros_now() < link.session_deadline && link.auth_attempts % AX210_AUTH_ATTEMPT_LIMIT != 0) {
            printf("ax210: authentication reply timed out, sending attempt %u of %u\n",
                   link.auth_attempts % AX210_AUTH_ATTEMPT_LIMIT + 1, AX210_AUTH_ATTEMPT_LIMIT);
            post_station_frame(false);
        } else if (s_wpa2_live && s_step == AX210_WAIT_AUTH && link.tx_seen && !link.auth_seen &&
                   link.auth_attempts % AX210_AUTH_ATTEMPT_LIMIT == 0 && link.auth_round < AX210_AUTH_ROUND_LIMIT) {
            wait_for_auth_retry();
        } else if (s_step == AX210_WAIT_AUTH_RETRY) {
            retry_auth_session();
        } else {
            if (s_step == AX210_WAIT_AUTH || s_step == AX210_WAIT_ASSOC ||
                s_step == AX210_WAIT_ASSOC_BEACON || s_step == AX210_WAIT_EAPOL)
                join_failed(timeout_reason());
            else
                begin_stop("failed", timeout_reason());
        }
    }
}

static void enable_registers(void)
{
    uint64_t live_bar = bar_address(pci_read(0x10), pci_read(0x14));
    if (live_bar == 0 || kHHDMOffset + live_bar != (uintptr_t)s_mmio) {
        finish("failed", "BAR0 changed after PCI power transition");
        return;
    }
    uint32_t command = pci_read(4);
    if (command == UINT32_MAX) {
        finish("failed", "PCI configuration is unavailable");
        return;
    }
    // Command and Status share this dword. Write zero to the upper W1C bits.
    pci_write(4, ((command & 0xffffu) | PCI_COMMAND_MEM | PCI_COMMAND_INTX_DISABLE)
                 & ~PCI_COMMAND_MASTER);
    uint32_t required = PCI_COMMAND_MEM | PCI_COMMAND_INTX_DISABLE;
    if ((pci_read(4) & (required | PCI_COMMAND_MASTER)) != required ||
        !disable_message_irq(PCI_CAP_MSI, PCI_MSI_ENABLE) ||
        !disable_message_irq(PCI_CAP_MSIX, PCI_MSIX_ENABLE)) {
        finish("failed", "could not enable MMIO with DMA and interrupts disabled");
        return;
    }
    enter_step(AX210_WAIT_PCI_IDLE, 100000);
}

static void setup_pci(void)
{
    if ((pci_read(4) & PCI_COMMAND_MASTER) != 0) {
        finish("failed", "PCI bus mastering is enabled before reset");
        return;
    }

    s_pm_cap = pci_cap(AX210_PCI_CAP_PM);
    s_exp_cap = pci_cap(AX210_PCI_CAP_EXP);
    if (s_exp_cap == 0) {
        finish("failed", "PCI Express capability unavailable");
        return;
    }
    if (s_pm_cap != 0) {
        uint32_t pmcsr = pci_read(s_pm_cap + PCI_PMCSR_OFFSET);
        if (pmcsr == UINT32_MAX) {
            finish("failed", "PCI power management state is unavailable");
            return;
        }
        s_entry_pm = pmcsr & PCI_PMCSR_STATE;
    }
    if (s_pm_cap != 0 && s_entry_pm != 0) {
        // Zero requests D0 and leaves the W1C PME status untouched.
        pci_write(s_pm_cap + PCI_PMCSR_OFFSET, 0);
        enter_step(AX210_D0_WAIT, 10000);
        return;
    }
    enable_registers();
}

static void claim_ownership(void)
{
    s_hw = csr_read(AX210_CSR_HW_REV);
    s_rf = csr_read(AX210_CSR_HW_RF_ID);
    if (((s_hw >> 4) & 0xfffu) != AX210_MAC_TYPE_TY ||
        ((s_rf >> 12) & 0xfffu) != AX210_RF_TYPE_GF) {
        finish("failed", "BAR0 does not report the supported Typhoon Peak MAC and RF");
        return;
    }
    csr_write(AX210_CSR_INT_MASK, 0);
    if (!csr_set(AX210_CSR_HW_IF, AX210_HW_IF_READY)) {
        finish("failed", "could not request NIC ownership");
        return;
    }
    enter_step(AX210_WAIT_OWNERSHIP, 50);
}

static void reset_and_wait(void)
{
    if (!csr_set(AX210_CSR_MBOX_SET, AX210_OS_ALIVE) ||
        !csr_set(AX210_CSR_RESET, AX210_SW_RESET)) {
        finish("failed", "could not reset the controller");
        return;
    }
    enter_step(AX210_RESET_WAIT, 5000);
}

static void enable_clock(void)
{
    uint32_t command = pci_read(4);
    if ((command & (PCI_COMMAND_MEM | PCI_COMMAND_MASTER)) != PCI_COMMAND_MEM) {
        finish("failed", "reset did not leave MMIO enabled with DMA disabled");
        return;
    }
    // The reset interval elapsed. Keep interrupts masked while using the
    // pinned discrete-Typhoon-Peak APM sequence to request the MAC clock.
    csr_write(AX210_CSR_INT_MASK, 0);
    if (!csr_set(AX210_CSR_GIO_CHICKEN, AX210_L1A_NO_L0S_RX) ||
        !csr_set(AX210_CSR_HPET, AX210_HPET_THRESHOLD) ||
        !csr_set(AX210_CSR_HW_IF, AX210_HW_IF_WAKE_L1A) ||
        !csr_set(AX210_CSR_GIO, AX210_L0S_DISABLED) ||
        !csr_set(AX210_CSR_GP_CTRL, AX210_INIT_DONE)) {
        finish("failed", "controller registers unavailable after reset");
        return;
    }
    enter_step(AX210_WAIT_CLOCK, 25000);
}

// Non-QoS station data uses the management queue. The caller owns a DMA
// slot through teardown and holds the owner lock through the doorbell.
static void post_station_data(size_t offset, bool protected_frame, bool qos, const uint8_t destination[6],
                              uint16_t ethertype, const uint8_t *payload, size_t length)
{
    uint8_t *slot = (uint8_t *)s_dma + offset;
    ax210_mgmt_tx_t *cmd = (void *)slot;
    unsigned *cursor = qos ? &link.data_next : &link.mgmt_next;
    unsigned queue = qos ? link.data_queue : link.mgmt_queue;
    unsigned sequence = (*cursor)++;
    unsigned index = sequence % AX210_MGMT_TFD_COUNT;
    unsigned rate_index = __builtin_ctz((unsigned)link.target->basic_rates);
    unsigned antenna = link.nvm.tx_chains & -link.nvm.tx_chains;
    // Keep discovery, key traffic, group frames and ARP on a basic rate.
    bool unicast_ip = link.live_lease_reported && protected_frame &&
                      ethertype == ETH_TYPE_IPV4 && !(destination[0] & 1);
    ax210_rate_policy_t policy = __atomic_load_n(&s_rate_policy, __ATOMIC_RELAXED);
    bool automatic = unicast_ip && policy == AX210_RATE_AUTO && link.tlc_ready;
    if (unicast_ip && policy == AX210_RATE_54 && link.phy_channel > 14 &&
        (link.target->legacy_rates & (1u << 11))) {
        rate_index = 11;
        __atomic_add_fetch(&s_rate54_frames, 1, __ATOMIC_RELAXED);
    }
    if (automatic && (kDebugLevel & DEBUG_NET))
        __atomic_add_fetch(&s_auto_posts, 1, __ATOMIC_RELAXED);
    unsigned rate = rate_index >= 4 ? (1u << 8) | (rate_index - 4) : rate_index;
    unsigned body_bytes = 8 + length;
    *cmd = (ax210_mgmt_tx_t) {
        .opcode = AX210_TX_CMD, .index = index, .queue = queue,
        .frame_bytes = (qos ? 26 : 24) + body_bytes,
        .tx_flags = (automatic ? 0 : AX210_TX_CMD_RATE) | (protected_frame ? 0 : AX210_TX_ENCRYPT_DISABLE),
        .offload = qos ? (13u << 8) | (1u << 13) : protected_frame ? 12u << 8 : 0,
        .rate = automatic ? 0 : (antenna << 14 | rate), .header = { qos ? 0x88 : 0x08, protected_frame ? 0x41 : 0x01 },
    };
    memcpy(cmd->header + 4, link.target->bssid, 6);
    memcpy(cmd->header + 10, link.mac, 6);
    memcpy(cmd->header + 16, destination, 6);
    cmd->header[22] = sequence << 4;
    cmd->header[23] = sequence >> 4;
    uint8_t *body = slot + offsetof(ax210_mgmt_tx_t, body);
    if (qos)
        body += 4; // TID zero and two DMA alignment bytes, cleared with the command.
    const uint8_t snap[] = { 0xaa, 0xaa, 3, 0, 0, 0, ethertype >> 8, ethertype };
    memcpy(body, snap, sizeof(snap));
    memcpy(body + sizeof(snap), payload, length);

    submit_station_tx(cmd, offset, qos, *cursor, qos ? 26 : 24, body_bytes);
}

static bool post_protected_discover(void)
{
    static const uint8_t broadcast[] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    _Static_assert(AX210_PROBE_TX_STRIDE >= 56 + 8 + AX210_DISCOVER_BYTES, "probe DMA slot size");
    _Static_assert(AX210_EAPOL_TX_LIMIT * AX210_EAPOL_TX_STRIDE +
                   AX210_PROBE_TX_LIMIT * AX210_PROBE_TX_STRIDE <= PAGE_SIZE, "station data DMA page");
    uint8_t discover[AX210_DISCOVER_BYTES];
    ax210_make_discover(discover, link.mac, link.probe_xid);

    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    bool open = s_station.owner != NULL && s_station.port_open;
    if (open) {
        size_t offset = mgmt_bc_offset() + PAGE_SIZE + AX210_EAPOL_TX_LIMIT * AX210_EAPOL_TX_STRIDE +
                        link.probe_sent * AX210_PROBE_TX_STRIDE;
        ++link.probe_sent;
        link.probe_tx_pending = true;
        link.probe_due = micros_now() + 1000000;
        post_station_data(offset, true, false, broadcast, 0x0800, discover, sizeof(discover));
    }
    spinlock_release_irqrestore(&s_station.lock, flags);
    if (open)
        printf("ax210: protected DHCP discover queued\n");
    return open;
}

// EAPOL uses the non-QoS management queue, as authentication does. The
// frame is unencrypted and its DMA slot stays owned through teardown.
static bool station_post_eapol(void)
{
    if (link.eapol_tx_kind != 0)
        return true;
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    const os64_wifi_reply_t *reply = &s_station.tx;
    if (s_station.owner == NULL || s_station.ended || reply->length == 0) {
        spinlock_release_irqrestore(&s_station.lock, flags);
        return true;
    }
    uint16_t kind = station_reply_kind(reply);
    unsigned sent = link.eapol_m2_acked;
    if (reply->generation != s_station.generation || sent >= AX210_EAPOL_TX_LIMIT ||
        (kind != 0x010a && (kind != 0x030a || sent == 0))) {
        spinlock_release_irqrestore(&s_station.lock, flags);
        return false;
    }

    _Static_assert(AX210_EAPOL_TX_STRIDE >= 56 + 8 + OS64_WIFI_REPLY_MAX,
                   "EAPOL DMA slot");
    _Static_assert(AX210_EAPOL_TX_LIMIT * AX210_EAPOL_TX_STRIDE <= PAGE_SIZE,
                   "EAPOL DMA page");
    size_t offset = mgmt_bc_offset() + PAGE_SIZE + sent * AX210_EAPOL_TX_STRIDE;
    post_station_data(offset, false, false, link.target->bssid, 0x888e, reply->data, reply->length);
    s_station.tx.length = 0;
    link.eapol_tx_kind = kind;
    spinlock_release_irqrestore(&s_station.lock, flags);
    if (kind == 0x030a)
        printf("ax210: station service verified WPA2 message 3, message 4 queued\n");
    return true;
}

// Each posted descriptor pins a separate page until its completion cursor
// passes. Handshake DMA has drained before the live window takes ownership.
static void post_live_frame(bool mgmt, const uint8_t destination[6], uint16_t ethertype,
                            const uint8_t *payload, uint16_t length)
{
    link.live_mgmt = mgmt;
    unsigned slot = live_cursor() % AX210_LIVE_TX_WINDOW;
    link.live_tx[slot].length = ETH_HDR_LEN + length;
    if (kDebugLevel & DEBUG_NET)
        link.live_tx[slot].rx_at_post = link.rx_completed;
    link.live_tx[slot].deadline = micros_now() + 1000000;
    ++link.live_tx_pending;
    _Static_assert(60 + 8 + NET_FRAME_MAX <= PAGE_SIZE, "live TX command DMA page");
    post_station_data(mgmt_bc_offset() + (1 + slot) * PAGE_SIZE, true, link.data_queue && !mgmt,
                      destination, ethertype, payload, length);
}

static void service_live_link(void)
{
    if (kWifiPhyTest && link.offer_limit != __atomic_load_n(&s_requested_phy, __ATOMIC_ACQUIRE)) {
        begin_stop("reassociating", "changing the diagnostic association profile");
        return;
    }
    if (!link.live_dhcp_started) {
        uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
        bool open = s_station.port_open;
        if (open) {
            memcpy(s_wifi_dev.mac, link.mac, sizeof(link.mac));
            __atomic_store_n(&s_wifi_dev.link_up, true, __ATOMIC_RELEASE);
        }
        spinlock_release_irqrestore(&s_station.lock, flags);
        if (!open || !dhcp_start(&s_wifi_dev)) {
            begin_stop("failed", "could not start DHCP on the authorized station");
            return;
        }
        link.live_dhcp_started = true;
    }
    bool lease_failed = kDhcpStats.state == DHCP_GAVE_UP ||
                        (kDhcpStats.state != DHCP_BOUND && expired());
    if (lease_failed || dhcp_lease_expired(&s_wifi_dev)) {
        join_failed(lease_failed ? "Wi-Fi DHCP did not obtain a lease" :
                                           "Wi-Fi DHCP lease expired");
        return;
    }
    if (!link.live_lease_reported && kDhcpStats.state == DHCP_BOUND) {
        link.live_lease_reported = true;
        s_high_join_failures = 0;
        s_reconnect_delay = 2;
        write_report(s_work_report, sizeof(s_work_report), "station-dhcp-bound", "Wi-Fi lease acquired");
        append_scan_results(s_work_report, sizeof(s_work_report));
        publish_report(s_work_report);
    }
    // Some firmware filters suppress beacons. Arm the host silence timeout
    // after this association has actually delivered one. Firmware can also
    // report missed beacons directly when the receive stream goes quiet.
    if (link.receiving_beacons && micros_now() - link.peer_seen > 15000000) {
        join_failed("no beacons or protected frames from the associated AP");
        return;
    }
    if (link.ba_command_deadline && micros_now() >= link.ba_command_deadline) {
        fail_rx_ba("timed out waiting for receive Block Ack configuration");
        return;
    }
    if (link.ba_active) {
        ax210_reorder_expire(&s_order, micros_now());
        if (s_step != AX210_AUTHORIZED)
            return;
        if (link.ba_cancel && !link.ba_command_deadline) {
            configure_baid(true);
            if (s_step != AX210_AUTHORIZED)
                return;
        }
    }
    if (link.ba_deadline && micros_now() >= link.ba_deadline) {
        fail_rx_ba("timed out waiting for Block Ack response completion");
        return;
    }
    unsigned oldest = (live_cursor() - link.live_tx_pending) % AX210_LIVE_TX_WINDOW;
    if (link.live_tx_pending && micros_now() >= link.live_tx[oldest].deadline) {
        if (kDebugLevel & DEBUG_NET) {
            unsigned head = __atomic_load_n(&s_dma->completion_head, __ATOMIC_ACQUIRE);
            unsigned next = live_cursor();
            unsigned queue = link.data_queue && !link.live_mgmt ? link.data_queue : link.mgmt_queue;
            if (link.ba_notices)
                printd(DEBUG_NET, "ax210: last BA bytes=%u first_tfd_queue=%u tid=%u cursor=%u\n",
                       link.last_ba_bytes, link.last_ba_first_tfd.queue,
                       link.last_ba_first_tfd.tid, link.last_ba_first_tfd.cursor);
            printd(DEBUG_NET, "ax210: TX timeout queue=%u first=%u next=%u pending=%u frame_bytes=%u "
                   "ignored=%u last_ignored_queue=%u last_ignored_cursor=%u ba_notices=%u "
                   "rx_since_post=%lu rx_backlog=%u late_us=%lu\n",
                   queue, (uint16_t)(next - link.live_tx_pending), (uint16_t)next, link.live_tx_pending,
                   link.live_tx[oldest].length, link.ignored_tx, link.ignored_tx ? link.ignored_queue : 0,
                   link.ignored_tx ? link.ignored_cursor : 0, link.ba_notices,
                   (unsigned long)(link.rx_completed - link.live_tx[oldest].rx_at_post),
                   (head - (unsigned)link.rx_completed) & (AX210_RX_COUNT - 1),
                   (unsigned long)(micros_now() - link.live_tx[oldest].deadline));
        }
        begin_stop("failed", "timed out waiting for Wi-Fi TX completion");
        return;
    }

    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    if (s_station.port_open && s_station.tx.length) {
        // Drain before changing keys or replying to a rekey. Hold new
        // data in the mailbox while the station service owns this turn.
        if (link.live_tx_pending || link.ba_deadline || link.ba_command_deadline) {
            spinlock_release_irqrestore(&s_station.lock, flags);
            return;
        }
        if (s_station.install_group) {
            uint8_t id = s_station.keys.group_id;
            s_station.install_group = false;
            link.rekeying = true;
            spinlock_release_irqrestore(&s_station.lock, flags);
            if (link.installed_groups & (1u << id)) {
                ax210_sec_key_t remove = { .action = 3, .station_mask = 1, .key_id = id,
                    .flags = AX210_SEC_KEY_CCMP | AX210_SEC_KEY_MULTICAST };
                link.installed_groups &= ~(1u << id);
                send_command(AX210_WAIT_GROUP_REMOVE, AX210_DATA_PATH_GROUP, AX210_SEC_KEY_CMD,
                             0, &remove, sizeof(remove));
            } else {
                install_station_key(true);
            }
            return;
        }
        os64_wifi_reply_t *reply = &s_station.tx;
        post_live_frame(true, link.target->bssid, 0x888e, reply->data, reply->length);
        reply->length = 0;
        spinlock_release_irqrestore(&s_station.lock, flags);
        return;
    }
    while (!(link.live_mgmt && link.live_tx_pending) && s_station.port_open && s_live_tx_count && link.live_tx_pending < AX210_LIVE_TX_WINDOW) {
        const uint8_t *frame = s_live_tx[s_live_tx_front].bytes;
        uint16_t length = s_live_tx[s_live_tx_front].length;
        post_live_frame(false, frame, net_read16(frame + 12), frame + ETH_HDR_LEN, length - ETH_HDR_LEN);
        s_live_tx_front = (s_live_tx_front + 1) % AX210_LIVE_TX_DEPTH;
        --s_live_tx_count;
    }
    spinlock_release_irqrestore(&s_station.lock, flags);
}

static void restart_link(void)
{
    uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
    if (!s_station.owner || __atomic_load_n(&s_shutdown, __ATOMIC_ACQUIRE)) {
        s_station.outcome = OS64_WIFI_ENDED;
        s_step = AX210_IDLE;
        spinlock_release_irqrestore(&s_station.lock, flags);
        return;
    }
    // A pre-DMA failure leaves the gate open. A completed stop leaves it safe.
    ax210_dma_gate_t gate = __atomic_load_n(&s_dma_gate, __ATOMIC_ACQUIRE);
    if (gate == AX210_DMA_SAFE)
        __atomic_compare_exchange_n(&s_dma_gate, &gate, AX210_DMA_OPEN, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&s_shutdown, __ATOMIC_ACQUIRE)) {
        ax210_shutdown_begin();
        s_station.outcome = OS64_WIFI_ENDED;
        s_step = AX210_IDLE;
        spinlock_release_irqrestore(&s_station.lock, flags);
        return;
    }
    ++s_station.generation;
    s_station.associated = s_station.ended = s_station.keys_submitted = false;
    s_station.outcome = 0;
    s_station.head = s_station.count = 0;
    s_live_tx_front = s_live_tx_count = 0;
    spinlock_release_irqrestore(&s_station.lock, flags);
    memset(&link, 0, sizeof(link));
    link.scan_status = UINT8_MAX;
    link.pnvm_status = UINT32_MAX;
    __atomic_store_n(&s_irq_hw, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s_irq_fh, 0, __ATOMIC_RELEASE);
    if (s_reconnect_delay < 32)
        s_reconnect_delay *= 2;
    s_step = AX210_PCI_SETUP;
    printd(DEBUG_BOOT, "ax210: restarting station generation %lu\n", (unsigned long)s_station.generation);
}

void ax210_service(void)
{
    if (s_step != AX210_IDLE && s_step != AX210_WAIT_FAULT_ACCESS &&
        s_step != AX210_WAIT_STOP && s_step != AX210_WAIT_STOP_RESET &&
        __atomic_load_n(&s_dma_gate, __ATOMIC_ACQUIRE) == AX210_DMA_STOP_REQUESTED) {
        begin_stop("stopped", "shutdown interrupted firmware startup; PCI bus mastering disabled");
        return;
    }

    if (s_wpa2_handshake && s_step != AX210_RECONNECT_DELAY && s_step != AX210_IDLE && s_step != AX210_WAIT_FAULT_ACCESS &&
        s_step != AX210_WAIT_STOP &&
        s_step != AX210_WAIT_STOP_RESET) {
        uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
        bool ended = s_station.ended;
        spinlock_release_irqrestore(&s_station.lock, flags);
        if (ended) {
            if (__atomic_load_n(&s_dma_gate, __ATOMIC_ACQUIRE) == AX210_DMA_ACTIVE) {
                begin_stop("failed", "station service exited during the handshake");
            } else {
                if (s_step == AX210_WAIT_ACCESS) {
                    release_mac_access();
                    release_dma();
                }
                finish("failed", "station service ended before firmware startup");
            }
            return;
        }
    }

    uint32_t value;
    switch (s_step) {
    case AX210_IDLE:
        break;
    case AX210_RECONNECT_DELAY:
        if (expired())
            restart_link();
        break;
    case AX210_WAIT_STATION_START: {
        uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
        bool started = s_station.started;
        spinlock_release_irqrestore(&s_station.lock, flags);
        if (!started)
            break;
        s_step = AX210_PCI_SETUP;
        // The service has credentials and the nonce before we touch the radio.
        setup_pci();
        break;
    }
    case AX210_PCI_SETUP:
        setup_pci();
        break;
    case AX210_D0_WAIT:
        if (!expired())
            break;
        if ((pci_read(s_pm_cap + PCI_PMCSR_OFFSET) & PCI_PMCSR_STATE) == 0)
            enable_registers();
        else
            finish("failed", "PCI function did not reach D0");
        break;
    case AX210_WAIT_PCI_IDLE:
        value = pci_read(s_exp_cap + PCI_EXP_DEVCTL);
        if ((value & PCI_EXP_PENDING) == 0)
            claim_ownership();
        else if (expired())
            finish("failed", "PCI transactions did not drain");
        break;
    case AX210_WAIT_OWNERSHIP:
        value = csr_read(AX210_CSR_HW_IF);
        if (value != UINT32_MAX && (value & AX210_HW_IF_READY) != 0)
            reset_and_wait();
        else if (expired()) {
            if (csr_set(AX210_CSR_LINK_POWER, AX210_LINK_PWR_OFF))
                enter_step(AX210_WAKE_LINK_WAIT, 1000);
            else
                finish("failed", "controller stopped responding during ownership request");
        }
        break;
    case AX210_WAKE_LINK_WAIT:
        if (!expired())
            break;
        if (csr_set(AX210_CSR_HW_IF, AX210_HW_IF_PREPARE | AX210_HW_IF_READY))
            enter_step(AX210_RETRY_OWNERSHIP, 150000);
        else
            finish("failed", "could not prepare the PCIe link");
        break;
    case AX210_RETRY_OWNERSHIP:
        value = csr_read(AX210_CSR_HW_IF);
        if (value != UINT32_MAX && (value & AX210_HW_IF_READY) != 0)
            reset_and_wait();
        else if (expired() || !csr_set(AX210_CSR_HW_IF, AX210_HW_IF_READY))
            finish("failed", "NIC ownership timed out");
        break;
    case AX210_RESET_WAIT:
        if (expired())
            enable_clock();
        break;
    case AX210_WAIT_CLOCK:
        value = csr_read(AX210_CSR_GP_CTRL);
        if ((pci_read(4) & PCI_COMMAND_MASTER) != 0)
            finish("failed", "PCI bus mastering enabled while waiting for MAC clock");
        else if (value != UINT32_MAX && (value & AX210_MAC_CLOCK_READY) != 0)
            begin_firmware();
        else if (expired())
            finish("failed", "MAC clock did not become ready after reset");
        break;
    case AX210_WAIT_ACCESS:
        if (micros_now() < s_access_earliest)
            break;
        value = csr_read(AX210_CSR_GP_CTRL);
        if ((value & (AX210_MAC_CLOCK_READY | AX210_MAC_SLEEPING)) == AX210_MAC_CLOCK_READY) {
            start_firmware();
        } else if (expired()) {
            release_mac_access();
            release_dma();
            finish("failed", "MAC access timed out before firmware download");
        }
        break;
    case AX210_WAIT_ALIVE:
    case AX210_WAIT_PNVM:
    case AX210_WAIT_INIT_CONFIG:
    case AX210_WAIT_NVM_ACK:
    case AX210_WAIT_INIT_COMPLETE:
    case AX210_WAIT_NVM_INFO:
    case AX210_WAIT_BT_CONFIG:
    case AX210_WAIT_MCC:
    case AX210_WAIT_SCAN_CONFIG:
    case AX210_WAIT_SCAN_ACK:
    case AX210_WAIT_SCAN_COMPLETE:
    case AX210_WAIT_ASSOC_PHY:
    case AX210_WAIT_PHY_CONTEXT:
    case AX210_WAIT_ASSOC_RLC:
    case AX210_WAIT_RLC_CONFIG:
    case AX210_WAIT_MAC_CONTEXT:
    case AX210_WAIT_BINDING:
    case AX210_WAIT_AP_PEER:
    case AX210_WAIT_DATA_QUEUE:
    case AX210_WAIT_MGMT_QUEUE:
    case AX210_WAIT_MCC_REFRESH:
    case AX210_WAIT_STATISTICS:
    case AX210_WAIT_SESSION_ACK:
    case AX210_WAIT_SESSION_START:
    case AX210_WAIT_AUTH:
    case AX210_WAIT_AUTH_RETRY:
    case AX210_WAIT_ASSOC:
    case AX210_WAIT_ASSOC_BEACON:
    case AX210_WAIT_ASSOC_PEER:
    case AX210_WAIT_ASSOC_MAC:
    case AX210_WAIT_TLC_CONFIG:
    case AX210_WAIT_DEVICE_POWER:
    case AX210_WAIT_MAC_POWER:
    case AX210_WAIT_EAPOL:
    case AX210_WAIT_PAIRWISE_KEY:
    case AX210_WAIT_GROUP_REMOVE:
    case AX210_WAIT_GROUP_KEY:
    case AX210_AUTHORIZED:
        service_firmware();
        break;
    case AX210_WAIT_PNVM_ACCESS:
        if (micros_now() < s_access_earliest)
            break;
        value = csr_read(AX210_CSR_GP_CTRL);
        if ((value & (AX210_MAC_CLOCK_READY | AX210_MAC_SLEEPING)) == AX210_MAC_CLOCK_READY)
            publish_pnvm();
        else if (expired())
            begin_stop("failed", "MAC access timed out before PNVM");
        break;
    case AX210_WAIT_FAULT_ACCESS:
        if (micros_now() < s_access_earliest)
            break;
        value = csr_read(AX210_CSR_GP_CTRL);
        if (value != UINT32_MAX &&
            (value & (AX210_MAC_CLOCK_READY | AX210_MAC_SLEEPING)) == AX210_MAC_CLOCK_READY) {
            read_firmware_assert(link.alive.lmac_error_table, 28, s_fault.lmac);
            read_firmware_assert(link.alive.umac_error_table, 24, s_fault.umac);
            request_dma_stop();
        } else if (expired()) {
            request_dma_stop();
        }
        break;
    case AX210_WAIT_STOP:
        value = csr_read(AX210_CSR_RESET);
        if (value != UINT32_MAX && (value & AX210_MASTER_DISABLED) != 0 &&
            (pci_read(s_exp_cap + PCI_EXP_DEVCTL) & PCI_EXP_PENDING) == 0) {
            if (!clear_bus_master() || !csr_set(AX210_CSR_RESET, AX210_SW_RESET))
                stop_failed("could not clear PCI bus mastering and reset after DMA drain");
            else
                enter_step(AX210_WAIT_STOP_RESET, 5000);
        } else if (expired()) {
            stop_failed("device DMA drain timed out");
        }
        break;
    case AX210_WAIT_STOP_RESET:
        if (!expired())
            break;
        if ((pci_read(4) & PCI_COMMAND_MASTER) != 0 ||
            (pci_read(s_exp_cap + PCI_EXP_DEVCTL) & PCI_EXP_PENDING) != 0) {
            stop_failed("PCI transactions remained active after reset");
            break;
        }
        release_dma();
        finish(s_stop_phase, s_stop_reason);
        __atomic_store_n(&s_dma_gate, AX210_DMA_SAFE, __ATOMIC_RELEASE);
        break;
    }
}

void ax210_probe(void)
{
    if (kWifiMode[0] == '\0')
        return;
    s_wpa2_traffic = strcmp(kWifiMode, "wpa2-traffic") == 0;
    s_wpa2_live = ax210_wants_uplink();
    s_wpa2_rx = s_wpa2_traffic || s_wpa2_live || strcmp(kWifiMode, "wpa2-rx") == 0;
    s_wpa2_keys = s_wpa2_rx || strcmp(kWifiMode, "wpa2-keys") == 0;
    s_wpa2_handshake = s_wpa2_keys || strcmp(kWifiMode, "wpa2-handshake") == 0;
    s_wpa2_probe = s_wpa2_handshake || strcmp(kWifiMode, "wpa2-probe") == 0;
    s_assoc_join = s_wpa2_probe || strcmp(kWifiMode, "assoc-join") == 0;
    s_assoc_auth = s_assoc_join || strcmp(kWifiMode, "assoc-auth") == 0;
    s_assoc_queue = s_assoc_auth || strcmp(kWifiMode, "assoc-queue") == 0;
    s_assoc_bind = s_assoc_queue || strcmp(kWifiMode, "assoc-bind") == 0;
    if (s_assoc_bind && (kWifiSSID[0] == '\0' || strlen(kWifiSSID) > AX210_SSID_MAX)) {
        snprintf(s_boot_report, sizeof(s_boot_report), "phase: disabled\nreason: set WIFISSID to the target SSID\n");
        return;
    }
    s_assoc_prepare = s_assoc_bind || strcmp(kWifiMode, "assoc-prepare") == 0;
    s_scan_requested = s_assoc_prepare || strcmp(kWifiMode, "scan-passive") == 0;
    s_scan_prepare = s_scan_requested || strcmp(kWifiMode, "scan-prepare") == 0;
    s_msix_requested = s_scan_prepare || strcmp(kWifiMode, "probe-msix") == 0;
    if (!s_msix_requested && strcmp(kWifiMode, "probe") != 0) {
        snprintf(s_boot_report, sizeof(s_boot_report),
                 "phase: disabled\nreason: use WIFI=probe, WIFI=probe-msix, WIFI=scan-prepare, WIFI=scan-passive, WIFI=assoc-prepare, WIFI=assoc-bind, WIFI=assoc-queue, WIFI=assoc-auth, WIFI=assoc-join, WIFI=wpa2-probe, WIFI=wpa2-handshake, WIFI=wpa2-keys, WIFI=wpa2-rx, WIFI=wpa2-traffic or WIFI=dhcp\n");
        printd(DEBUG_BOOT, "ax210: unsupported WIFI mode\n");
        return;
    }

    const pci_device_t *dev = find_board(kPCIDeviceHeaders, kPCIDeviceCount);
    if (dev == NULL)
        dev = find_board(kPCIDeviceFunctions, kPCIFunctionCount);
    if (dev == NULL) {
        snprintf(s_boot_report, sizeof(s_boot_report), "phase: absent\nreason: PCI 8086:2725 subsystem 8086:0024 not found\n");
        printd(DEBUG_BOOT, "ax210: probe found no supported PCI function\n");
        return;
    }

    ax210_fw_result_t result = ax210_fw_parse(ax210_ucode_start,
        (uintptr_t)ax210_ucode_end - (uintptr_t)ax210_ucode_start, &s_firmware);
    if (result != AX210_FW_OK) {
        snprintf(s_boot_report, sizeof(s_boot_report), "phase: failed\nreason: firmware container (%u)\n",
                 (unsigned)result);
        printd(DEBUG_BOOT, "ax210: firmware container refused (%u)\n", (unsigned)result);
        printf("ax210: Intel AX210 firmware container refused (%u)\n", (unsigned)result);
        return;
    }

    if (s_wpa2_live && (!ax210_fw_command_version(&s_firmware, AX210_LONG_GROUP, AX210_DEVICE_POWER, 6, 0) ||
                        !ax210_fw_command_version(&s_firmware, AX210_LONG_GROUP, AX210_MAC_POWER, 1, 0))) {
        snprintf(s_boot_report, sizeof(s_boot_report), "phase: failed\nreason: unsupported power configuration API\n");
        return;
    }
    if (s_wpa2_keys && !ax210_fw_command_version(&s_firmware, AX210_DATA_PATH_GROUP, AX210_SEC_KEY_CMD, 1, 0)) {
        snprintf(s_boot_report, sizeof(s_boot_report), "phase: failed\nreason: unsupported SEC_KEY_CMD API\n");
        printf("ax210: unsupported SEC_KEY_CMD API\n");
        return;
    }

    uint64_t bar = bar_address(dev->baseAdd[0], dev->baseAdd[1]);
    s_board = dev;
    if (bar == 0) {
        finish("failed", "BAR0 is not an assigned page-aligned 64-bit memory BAR");
        return;
    }
    // Isolate old DMA as soon as we find the function, before the wait
    // for knet. The upper half of the dword is PCI Status (W1C).
    uint32_t command = pci_read(4);
    if (command == UINT32_MAX) {
        finish("failed", "PCI configuration is unavailable");
        return;
    }
    s_entry_command = (uint16_t)command;
    pci_write(4, ((command & 0xffffu) | PCI_COMMAND_INTX_DISABLE)
                 & ~(PCI_COMMAND_MEM | PCI_COMMAND_MASTER));
    if ((pci_read(4) & (PCI_COMMAND_MEM | PCI_COMMAND_MASTER)) != 0) {
        finish("failed", "PCI memory decoding or bus mastering did not clear");
        return;
    }
    if (!disable_message_irq(PCI_CAP_MSI, PCI_MSI_ENABLE) ||
        !disable_message_irq(PCI_CAP_MSIX, PCI_MSIX_ENABLE)) {
        finish("failed", "previous PCI interrupt mode could not be disabled");
        return;
    }
    uintptr_t mapped = kHHDMOffset + bar;
    unsigned pages = s_msix_requested ? AX210_BAR_MSIX_PAGES : AX210_BAR_PAGES;
    paging_map_pages((pt_entry_t *)kKernelPML4v, mapped, bar, pages,
                     PAGE_PRESENT | PAGE_WRITE | PAGE_PCD | PAGE_NO_EXECUTE);
    s_mmio = (volatile uint32_t *)mapped;
    if (s_wpa2_live) {
        snprintf(s_wifi_dev.location, sizeof(s_wifi_dev.location), "%02x:%02x.%u",
                 dev->busNo, dev->deviceNo, dev->funcNo);
        if (net_device_register(&s_wifi_dev) != 0) {
            s_mmio = NULL;
            finish("failed", "could not register the Wi-Fi network device");
            return;
        }
        net_select_uplink(&s_wifi_dev);
    }
    write_report(s_boot_report, sizeof(s_boot_report), "preparing", s_wpa2_handshake ?
                 "waiting for the station service to start the handshake" : "waiting for knet to reset the controller");
    s_step = s_wpa2_handshake ? AX210_WAIT_STATION_START : AX210_PCI_SETUP;
    printd(DEBUG_BOOT, "ax210: %02x:%02x.%u probe queued, firmware %u.%08x.%u\n",
           dev->busNo, dev->deviceNo, dev->funcNo,
           s_firmware.api, s_firmware.build, s_firmware.revision);
}

long ax210_control_command(const char *line, size_t length)
{
    if (!s_wpa2_live)
        return -1;
    if (kWifiPhyTest && (kDebugLevel & DEBUG_NET) && length > 4 && memcmp(line, "phy ", 4) == 0) {
        for (unsigned i = 0; i < sizeof(phy_names) / sizeof(phy_names[0]); ++i) {
            if (length == 4 + strlen(phy_names[i]) && memcmp(line + 4, phy_names[i], length - 4) == 0) {
                if (__atomic_exchange_n(&s_requested_phy, (ax210_phy_limit_t)i, __ATOMIC_ACQ_REL) != i)
                    doorbell_ring(&kNetDoorbell);
                return 0;
            }
        }
        return -1;
    }
    if (kWifiPhyTest && (kDebugLevel & DEBUG_NET) &&
        ((length == 9 && !memcmp(line, "ack merge", 9)) ||
         (length == 10 && !memcmp(line, "ack normal", 10)))) {
        uint64_t flags = spinlock_acquire_irqsave(&s_station.lock);
        bool allowed = s_station.port_open && ba_trial(__atomic_load_n(&s_requested_phy, __ATOMIC_ACQUIRE));
        if (allowed)
            s_station.merge_acks = length == 9;
        spinlock_release_irqrestore(&s_station.lock, flags);
        return allowed ? 0 : -1;
    }
    ax210_rate_policy_t policy;
    if (length == 9 && memcmp(line, "rate auto", 9) == 0)
        policy = AX210_RATE_AUTO;
    else if (length == 7 && memcmp(line, "rate 54", 7) == 0)
        policy = AX210_RATE_54;
    else if (length == 10 && memcmp(line, "rate basic", 10) == 0)
        policy = AX210_RATE_BASIC;
    else
        return -1;
    __atomic_store_n(&s_rate_policy, policy, __ATOMIC_RELAXED);
    printd(DEBUG_NET, "ax210: requested TX rate %s\n", rate_names[policy]);
    return 0;
}

static void format_read_timing(char *out, size_t capacity, const char *name,
                               const ax210_read_timing_t *t)
{
    snprintf(out, capacity, "%s: reads=%lu cycles=%lu max_cycles=%lu\n", name,
             (unsigned long)__atomic_load_n(&t->reads, __ATOMIC_RELAXED),
             (unsigned long)__atomic_load_n(&t->cycles, __ATOMIC_RELAXED),
             (unsigned long)__atomic_load_n(&t->max_cycles, __ATOMIC_RELAXED));
}

size_t ax210_copy_report(char *out, size_t capacity)
{
    if (!capacity)
        return 0;
    uint64_t flags = spinlock_acquire_irqsave(&s_report_lock);
    const char *source = s_published_report[0] ? s_published_report : s_boot_report;
    size_t size = strnlen(source, capacity - 1);
    memcpy(out, source, size);
    out[size] = 0;
    spinlock_release_irqrestore(&s_report_lock, flags);
    if (s_wpa2_live && size < capacity - 1) {
        flags = spinlock_acquire_irqsave(&s_station.lock);
        uint64_t wakes = s_station.tx_wake_requests, coalesced = s_station.tx_coalesced;
        bool merge = s_station.merge_acks;
        spinlock_release_irqrestore(&s_station.lock, flags);
        snprintf(out + size, capacity - size,
                 "rx_policy: ack_merge=%u ba_starts=%lu ordered=%lu\n"
                 "live_tx: mailbox_full=%lu radio_failed=%lu wake_requests=%lu coalesced=%lu\n",
                 merge, (unsigned long)__atomic_load_n(&s_ba_starts, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ba_ordered, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_live_tx_full, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_live_tx_radio_errors, __ATOMIC_RELAXED),
                 (unsigned long)wakes, (unsigned long)coalesced);
        size += strnlen(out + size, capacity - size - 1);
    }
    if (s_wpa2_live && size < capacity - 1) {
        snprintf(out + size, capacity - size, "tx_rate_test: requested=%s posted_54=%lu\n",
                 rate_names[__atomic_load_n(&s_rate_policy, __ATOMIC_RELAXED)],
                 (unsigned long)__atomic_load_n(&s_rate54_frames, __ATOMIC_RELAXED));
        size += strnlen(out + size, capacity - size - 1);
    }
    if (s_wpa2_live && (kDebugLevel & DEBUG_NET) && size < capacity - 1) {
        if (kWifiPhyTest) {
            snprintf(out + size, capacity - size, "phy_test: requested=%s\n",
                     phy_names[__atomic_load_n(&s_requested_phy, __ATOMIC_ACQUIRE)]);
            size += strnlen(out + size, capacity - size - 1);
        }
        snprintf(out + size, capacity - size,
                 "rx_unicast: decoded=%lu decrypt_drop=%lu fw_amsdu_drop=%lu air_amsdu_drop=%lu "
                 "header_drop=%lu llc_drop=%lu key_drop=%lu pn_equal=%lu pn_older=%lu retry_bit=%lu retry_decoded=%lu\n"
                 "rx_dma_fragment_buffers: %lu\nrx_mpdu_errors: bad_crc=%lu overrun=%lu\n"
                 "rx_amsdu: split_accepted=%lu split_invalid=%lu split_first=%lu split_last=%lu\n",
                 (unsigned long)__atomic_load_n(&s_ccmp_rx[AX210_CCMP_OK], __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ccmp_rx[AX210_CCMP_DECRYPT], __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ccmp_rx[AX210_CCMP_FW_AMSDU], __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ccmp_rx[AX210_CCMP_AIR_AMSDU], __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ccmp_rx[AX210_CCMP_HEADER], __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ccmp_rx[AX210_CCMP_LLC], __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_key_drop, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_equal_pn, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_older_pn, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_retry, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_retry_decoded, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_fragment_buffers, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_crc_errors, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_overrun_errors, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_split_accepted, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_split_invalid, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_split_first, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_split_last, __ATOMIC_RELAXED));
        size += strnlen(out + size, capacity - size - 1);
        snprintf(out + size, capacity - size,
                 "rx_ba: starts=%lu rejected=%lu stops=%lu ordered=%lu ignored=%lu releases=%lu\n",
                 (unsigned long)__atomic_load_n(&s_ba_starts, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ba_rejects, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ba_stops, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ba_ordered, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ba_ignored, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ba_releases, __ATOMIC_RELAXED));
        size += strnlen(out + size, capacity - size - 1);
        if (kWifiPhyTest) {
            flags = spinlock_acquire_irqsave(&s_station.lock);
            bool merge = s_station.merge_acks;
            uint64_t replaced = s_station.acks_replaced;
            spinlock_release_irqrestore(&s_station.lock, flags);
            snprintf(out + size, capacity - size,
                     "rx_trial: nss2=%lu ack_merge=%u acks_replaced=%lu ampdu_runs=%lu ampdu_desc=%lu\n",
                     (unsigned long)__atomic_load_n(&s_rx_nss2, __ATOMIC_RELAXED), merge, (unsigned long)replaced,
                     (unsigned long)__atomic_load_n(&s_ampdu_runs, __ATOMIC_RELAXED),
                     (unsigned long)__atomic_load_n(&s_ampdu_descriptors, __ATOMIC_RELAXED));
            size += strnlen(out + size, capacity - size - 1);
        }
        uint32_t sample = __atomic_load_n(&s_last_addba, __ATOMIC_RELAXED);
        snprintf(out + size, capacity - size,
                 "rx_addba: requests=%lu declines_posted=%lu busy=%lu tids=0x%04x "
                 "last_tid=%u immediate=%u amsdu=%u window=%u ssn=%u\n"
                 "rx_rates: tids=0x%05x ampdu=%lu legacy=%lu other=%lu "
                 "mhz20=%lu mhz40=%lu mhz80=%lu other_width=%lu\n",
                 (unsigned long)__atomic_load_n(&s_addba_seen, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_addba_posted, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_addba_busy, __ATOMIC_RELAXED),
                 __atomic_load_n(&s_addba_tid_mask, __ATOMIC_RELAXED),
                 (sample >> 2) & 15u, (sample >> 1) & 1u, sample & 1u, (sample >> 6) & 1023u, sample >> 16,
                 __atomic_load_n(&s_rx_tid_mask, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_ampdu, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_legacy, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_other, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_width[0], __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_width[1], __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_width[2], __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_rx_width[3], __ATOMIC_RELAXED));
        size += strnlen(out + size, capacity - size - 1);
        for (unsigned mode = 0; mode < 2; ++mode) {
            snprintf(out + size, capacity - size, "rx_%s_mcs:", mode ? "vht" : "ht");
            size += strnlen(out + size, capacity - size - 1);
            for (unsigned mcs = 0; mcs < 8; ++mcs) {
                snprintf(out + size, capacity - size, " %u=%lu%s", mcs,
                         (unsigned long)__atomic_load_n(&s_rx_mcs[mode][mcs], __ATOMIC_RELAXED),
                         mcs == 7 ? "\n" : "");
                size += strnlen(out + size, capacity - size - 1);
            }
        }
        snprintf(out + size, capacity - size, "tx_feedback: reports=%lu no_ack_attempts=%lu last_rate_flags=0x%08x\ntsc_hz=%lu\n",
                 (unsigned long)__atomic_load_n(&s_feedback_reports, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_no_ack_attempts, __ATOMIC_RELAXED),
                 __atomic_load_n(&s_last_rate_flags, __ATOMIC_RELAXED),
                 (unsigned long)kCPUCyclesPerSecond);
        size += strnlen(out + size, capacity - size - 1);
        snprintf(out + size, capacity - size, "ht_tx_success: %lu vht_tx_success: %lu last_unicast_rx_rate_flags=0x%08x\n"
                 "firmware_rate_posts: %lu\nba_reclaimed: %lu\ntx_success_by_mbps:",
                 (unsigned long)__atomic_load_n(&s_ht_success, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_vht_success, __ATOMIC_RELAXED),
                 __atomic_load_n(&s_last_rx_rate_flags, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_auto_posts, __ATOMIC_RELAXED),
                 (unsigned long)__atomic_load_n(&s_ba_reclaimed, __ATOMIC_RELAXED));
        size += strnlen(out + size, capacity - size - 1);
        static const char *const mbps[] = { "1", "2", "5.5", "11", "6", "9", "12", "18", "24", "36", "48", "54" };
        for (unsigned i = 0; i < sizeof(mbps) / sizeof(mbps[0]); ++i) {
            snprintf(out + size, capacity - size, " %s=%lu", mbps[i],
                     (unsigned long)__atomic_load_n(&s_success_by_rate[i], __ATOMIC_RELAXED));
            size += strnlen(out + size, capacity - size - 1);
        }
        if (size < capacity - 1) {
            out[size++] = '\n';
            out[size] = 0;
        }
        format_read_timing(out + size, capacity - size, "radio_switch", &s_radio_time);
        size += strnlen(out + size, capacity - size - 1);
        format_read_timing(out + size, capacity - size, "irq_fh", &s_irq_fh_time);
        size += strnlen(out + size, capacity - size - 1);
        format_read_timing(out + size, capacity - size, "irq_hw", &s_irq_hw_time);
        size += strnlen(out + size, capacity - size - 1);
    }
    return size;
}

void ax210_shutdown_begin(void)
{
    __atomic_store_n(&s_shutdown, true, __ATOMIC_RELEASE);
    ax210_dma_gate_t seen = __atomic_load_n(&s_dma_gate, __ATOMIC_ACQUIRE);
    while (seen == AX210_DMA_OPEN || seen == AX210_DMA_ACTIVE) {
        ax210_dma_gate_t next = seen == AX210_DMA_OPEN ? AX210_DMA_SAFE : AX210_DMA_STOP_REQUESTED;
        if (__atomic_compare_exchange_n(&s_dma_gate, &seen, next, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            break;
    }
}

bool ax210_shutdown_waiting(void)
{
    return __atomic_load_n(&s_dma_gate, __ATOMIC_ACQUIRE) == AX210_DMA_STOP_REQUESTED;
}

bool ax210_shutdown_safe(void)
{
    return __atomic_load_n(&s_dma_gate, __ATOMIC_ACQUIRE) == AX210_DMA_SAFE;
}
