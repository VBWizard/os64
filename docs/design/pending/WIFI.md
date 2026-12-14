# Intel AX210 Wi-Fi on the P5

*Revised draft, 2026-11-28. [Slice tracker](WIFI_TRACKER.csv) · [W.1 bring-up and evidence](WIFI_W1.md)*

The first usable target is a P5 that boots cold, joins one WPA2-Personal
network at 2.4 GHz, gets a DHCP lease and loads a page in Yonder with the
Ethernet cable disconnected. Keep the P5's existing static Ethernet boot
available. Os64 still has one default IPv4 uplink and can keep a static Ethernet address for management.

The performance goal is sustained application throughput in the hundreds of
Mbps. Use verified payload bytes and elapsed time on a local path with
enough headroom. Measure the wired control first and record the endpoint,
association, link counters and loaded latency. Use a longer transfer once
the 4 MiB diagnostic runs become too short for stable timing. Report
Internet measurements separately because the WAN path can limit them.

### Measuring receive throughput

On an isolated test network run `/tests/netrecv 7201 4` on Os64. Within
30 seconds start `python3 tools/tcpsource.py HOST 7201 4` on the sender.
Use the numeric address of the interface being measured for `HOST`.
The receiver accepts one TCP connection on any local interface, closes
the listener and checks numbered 64 KiB blocks in memory. Each invocation
measures one transfer. Match the sizes at both ends, from 1 to 128 MiB.
The transfer has a 10 second idle limit and a 120 second total limit.

The sender reports payload Mbps through the receiver's final confirmation.
The receiver also prints verified bytes and elapsed microseconds starting
just before it sends its greeting. Keep both readings, and check interface
byte deltas to confirm routing. Repeat with 32 MiB or more on a fast link.
A wired baseline that cannot exceed the target leaves the Wi-Fi ceiling
unresolved. Record the sender's own upstream connection too.

## 1. Hardware and code we can build on

The running P5 enumerates an Intel AX210 at PCI `03:00.0`, vendor/device
`8086:2725`, revision `1a`, subsystem `8086:0024`. BAR0 is 64-bit MMIO.
The function advertises one MSI vector and sixteen MSI-X vectors. Linux
maps this PCI ID and subsystem to the Typhoon Peak `ty-a0-gf-a0` firmware
family. The driver will match device identity rather than the slot number.
The module's Bluetooth function is USB `8087:0032`, with its own HCI
transport and firmware. [Linux PCI table](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/drv.c#L631) · [Bluetooth firmware provenance](../../../firmware/intel/SOURCE.txt)

The RTL8125 and xHCI work gives us PCI enumeration, MMIO mapping, DMA
allocation, interrupt registration and the doorbell pattern for deferred
work. The AX210 needs its own register sequence, descriptor formats, queue
ownership and firmware commands. Above those, a station layer can translate
802.11 data to and from the existing Ethernet-shaped `net_device` interface.
DHCP, ARP, IPv4, DNS, TCP and Yonder then use the normal network path.
[RTL8125](../completed/RTL8125.md) · [Doorbells](../completed/DOORBELL.md) · [NIC interface](../../../kernel/include/driver/net/net_device.h)

Use OpenBSD's native `iwx` as the main reference for the minimum station
path, and Intel's Linux `iwlwifi` for hardware and firmware details. Both
rely on a host 802.11 layer. The device can scan under firmware control
and offload unicast CCMP, while the host still coordinates association,
key negotiation and frame delivery. Review the license of each source file
used for adaptation and retain its notices. Pin the reference revisions,
firmware API and command layouts together in W.1.
[OpenBSD iwx driver](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_iwx.c) · [OpenBSD iwx manual](https://man.openbsd.org/iwx.4) · [Intel AX210 firmware configuration](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/intel/iwlwifi/cfg/ax210.c)

## 2. Boot selection and IP configuration

The P5 currently boots with `IP=`, `GW=` and `MASK=` for the wired
RTL8125. Os64 builds one global IPv4 configuration from those tokens and
starts DHCP at boot on the first registered NIC when `IP=` is absent.
The DHCP client also holds one transaction and one lease.
[Boot configuration](../../../kernel/src/kernel_commandline.c) · [Network startup](../../../kernel/src/kernel.c) · [DHCP client](../../../kernel/src/driver/net/dhcp.c)

The proposal gives the boot menu three choices.

| Boot choice | Active IPv4 uplink | Address configuration |
| --- | --- | --- |
| Existing command line, with no `WIFI=` | Legacy wired NIC selection | Existing `IP=`, `GW=`, `MASK=` behavior, including boot-time DHCP when `IP=` is absent |
| `WIFI=probe` or `WIFI=probe-msix` plus the existing command line | Legacy wired NIC selection | Existing address configuration. Initialize the AX210 for diagnostics while wired connectivity remains available. |
| `WIFI=dhcp` plus the existing command line | AX210 | Start DHCP after the protected Wi-Fi link is ready. Legacy static values belong to the wired profile. |

`NONET` disables networking in every mode. The probe modes perform no
automatic scan, association or Wi-Fi IP traffic. `WIFI=probe-msix` selects
the single-vector interrupt path for W.1 hardware verification. Later slices may run
explicit test operations through the boot-started station service in that
mode. With `WIFI=dhcp`, a missing adapter, missing profile, rejected join
or failed lease leaves the default route offline. An explicit Ethernet
address remains reachable before Wi-Fi starts and across lease changes. This keeps the established Ethernet entry
usable on the P5 and makes Wi-Fi acceptance independent of the cable.
Edit the P5 boot entries by hand with the case-sensitive tokens above.
The normal update leaves the machine's boot menu in place.
[Boot-menu convention](../../../CLAUDE.md)

A stored profile under `/home` is a future provisioning option. The boot-started supplicant currently prompts for one selected SSID’s passphrase on VT7.
Programs with local filesystem access can read the credential under
Os64's present file model. Local credential confidentiality therefore
depends on running trusted software. Keep secrets out of the boot command
line, process arguments, diagnostics, `/sys` and test logs. Automatic failover and runtime uplink switching can get their own design when there is a use for them.
[Bluetooth bond storage precedent](BLUETOOTH_BONDING.md)

## 3. Implementation slices

### W.1 Cold boot and firmware command round trip

The [W.1 brief](WIFI_W1.md) pins the firmware and defines the transport
and hardware checkpoints.

Choose a known matching firmware image, API and PNVM format from the
pinned reference driver. A Linux boot on the P5 can supply a useful
comparison of hardware identity, firmware and PNVM, when convenient for
the operator. W.1 can proceed from the pinned reference. W.1.1 chooses
kernel embedding or a root-filesystem input and documents how the image and
parameters stay paired on install and rollback. Favor embedding for a
kernel-only bring-up if the terms allow it. Record the source revision,
hashes and distribution terms beside the selected files, following the
Bluetooth precedent. Add the shipped component and upstream to
`THIRD_PARTY.md` when introducing it.
[Intel firmware files](https://gitlab.com/kernel-firmware/linux-firmware/-/tree/main/intel/iwlwifi) · [Linux ALIVE and PNVM sequence](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/fw.c#L391)
[Bluetooth provenance](../../../firmware/intel/SOURCE.txt) · [Third-party inventory](../../../THIRD_PARTY.md)

Discover and map the function during boot. Have `knet` advance a bounded
firmware state machine from reset through initialization, with deadlines
and bounded work per wake so existing NICs and timers get their turn.
Each boot resets the function before handing it new DMA addresses. Give
`knet` a way to service firmware events before ordinary NIC publication.
The current registration contract expects a real MAC and a transmit
operation, and boot picks a wired uplink by registration order. Keep
discovery and command service independent of that selection. Where
firmware bytes need filesystem I/O, stage them outside the network
drain path. The boot thread proceeds while the firmware responds.
[Network drainer](../../../kernel/src/knet.c) · [NIC registration](../../../kernel/src/driver/net/net_device.c)

Use one verified interrupt vector with `pci_msi_enable` or
`pci_msix_enable_one` and the matching device cause mapping. The RTL8125
uses `0x46` and xHCI uses `0x47`. The IRQ acknowledges or masks causes
and wakes deferred work. The transport brief must show buffer ownership,
descriptor reuse and how failed initialization, timeout and reset quiesce
DMA before releasing storage. On orderly reboot and shutdown, stop new
work, mask interrupts and confirm DMA has stopped before handoff. Make
this a bounded step in shutdown, while the network worker and logs are
available. Define the containment path for a wedged device in the brief.
A timeout alone cannot authorize freeing DMA storage or a warm handoff.
[PCI interrupts](../../../kernel/src/driver/system/pci.c) · [Shutdown sequence](../../../kernel/src/shutdown.c) · [Bluetooth warm-reboot evidence](../../../DEBTS.md)

Send the pinned firmware's Bluetooth coexistence command (`BT_CONFIG`)
during initialization, before scan or association. Record the mode, command
result and any later channel update the reference requires. OpenBSD and
Linux send different coexistence settings. For shared radio operation use
network arbitration (mode 1) and high-band retention. Mode 3 forces Wi-Fi.
[OpenBSD coexistence configuration](https://github.com/openbsd/src/blob/master/sys/dev/pci/if_iwx.c#L9344) · [Linux coexistence configuration](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/coex.c#L129)

Accept a power-removed P5 boot into Os64 with `ALIVE`, PNVM and required
initialization complete, plus a successful ordinary command reply, such
as an NVM query. Record the card's MAC and channel capabilities, firmware
version and interrupt mode. Repeat the cold boot, then accept ten
consecutive normal warm reboots and one orderly shutdown with the active
AX210. Record quiesce and startup in the logs. Exercise a bounded failure
and show that wired networking and Bluetooth still work in the diagnostic
boot.

### W.2 Scan and associate on 2.4 GHz

The first firmware checkpoint uses `WIFI=scan-prepare` on the wired
boot entry. After the MSI-X probe's initialization, query the
firmware's current regulatory profile through `MCC_UPDATE` and intersect
its valid 2.4 GHz channels with the NVM channel map. Bit zero represents
channel 1. Verify reduced `SCAN_CFG` with the NVM antenna masks, then
stop DMA through the probe's normal shutdown path. The P5 proof is
`phase: scan-configured`, `replies=6`, `scan_config: ack=1`, and a
nonzero `eligible_2g` mask in `/sys/net/wifi`. The following checkpoint
adds the bounded passive scan and beacon receive path.
[Channel profile query](https://github.com/openbsd/src/blob/f133b38f0e87720f82ec740eb05264298ecab82a/sys/dev/pci/if_iwx.c#L9300) · [Reduced scan configuration](https://github.com/openbsd/src/blob/f133b38f0e87720f82ec740eb05264298ecab82a/sys/dev/pci/if_iwx.c#L7269)

The P5 reached `scan-configured` with all six replies and nine RX
interrupts. The firmware replied with the world profile `00` and the
same-profile status. Both 2.4 GHz channel maps were `0x1fff`, covering
channels 1 through 13. DMA stopped and all 38 post-boot tests passed.

`WIFI=scan-passive` adds a single forced-passive UMAC scan with an empty
probe template. The firmware watches the eligible 2.4 GHz channels
once with a 220 TU dwell per channel. Os64 checks the hardware radio
switch and the scan deadline.
The worker checks the reported MPDU length, CRC and overrun status,
and beacon information element bounds. It holds up to 24 distinct
BSSIDs and escapes SSIDs when rendering the report. The one-shot RX
window owns at most 504 pages until the stop is verified. The P5 proof
is `phase: scan-complete`, a matching scan completion notification,
and a `bss:` entry for the test AP in `/sys/net/wifi`. The report counts
RX MPDU notifications and decoded beacons before deduplication.
[Scan request and completion formats](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/scan.h#L1033-L1106)

The P5 received the test AP's beacon on channel 1 at `-50 dBm`
with RSN advertised. The scan finished successfully with one BSS
reported, zero result drops, seven firmware replies and thirteen
RX interrupts. The probe disabled PCI bus mastering after the
scan, and all 38 post-boot tests passed.

The passive report decodes the AP's legacy and mandatory rates, CCMP
and PSK selectors in the RSN element, and its protected management frame
policy. `assoc_check=compatible` means the beacon matches the planned
20 MHz WPA2-PSK/CCMP station profile. The separate `firmware_active_2g`
mask intersects valid channels marked active by both NVM and the current
firmware channel profile. The scan remains passive on every channel.

With the 220 TU dwell, the P5 decoded all four reported scan MPDUs as
beacons and retained two BSSIDs on channel 1. The test AP matched the
planned station profile. The other BSSID advertised an empty SSID. The
firmware active mask included channel 1.

`WIFI=assoc-prepare` runs the passive scan and requires one
firmware-active channel with a compatible AP. It checks the pinned
firmware's extended channel format, then adds an unbound 20 MHz
`PHY_CONTEXT` and sets its receive antenna chains with `RLC_CONFIG`.
The probe stops DMA after both replies. The P5 proof is
`phase: station-phy-ready` with `phy=1 rlc=1` on the expected channel.
[PHY command format and programming](https://github.com/openbsd/src/blob/f133b38f0e87720f82ec740eb05264298ecab82a/sys/dev/pci/if_iwx.c#L5673-L5729) · [Receive chain configuration](https://github.com/openbsd/src/blob/f133b38f0e87720f82ec740eb05264298ecab82a/sys/dev/pci/if_iwx.c#L8358-L8378)

The P5 reached `station-phy-ready` on channel 1 with both acknowledgments,
nine firmware command replies, and PCI bus mastering disabled on exit.

`WIFI=assoc-bind WIFISSID=<ssid>` selects the strongest compatible beacon
that matches the configured SSID on a firmware-active channel. After PHY
setup it adds an unassociated `MAC_CONTEXT` containing the station address,
AP BSSID, response rates, and beacon timing, then binds the MAC to the
PHY with `BINDING_CONTEXT`. The diagnostic stops DMA after the binding
status reply. The P5 proof is `phase: station-bound` with `mac=1 binding=1`.
This mode creates no transmit queue or Wi-Fi netdev.
[Station MAC configuration](https://github.com/openbsd/src/blob/f133b38f0e87720f82ec740eb05264298ecab82a/sys/dev/pci/if_iwx.c#L7606-L7761) · [Binding status](https://github.com/openbsd/src/blob/f133b38f0e87720f82ec740eb05264298ecab82a/sys/dev/pci/if_iwx.c#L5594-L5637)

The P5 reached `station-bound` on channel 1 with `mac=1 binding=1`,
eleven firmware command replies, and PCI bus mastering disabled on exit.

`WIFI=assoc-queue WIFISSID=<ssid>` adds the selected AP as peer zero in
the bound station context, then asks firmware to create a management TID
queue with an empty Gen3 descriptor ring and byte-count table. It checks
the ADD_STA status, scheduler queue ID, and initial write pointer. The
`station_queue_reply` line records the raw reply fields even when validation
fails. The diagnostic publishes no TX descriptors and stops DMA before
releasing the allocation that holds the ring and table. The P5 proof is
`phase: station-queue-ready` with `peer=1` and a nonzero queue ID.
[AP peer setup](https://github.com/openbsd/src/blob/f133b38f0e87720f82ec740eb05264298ecab82a/sys/dev/pci/if_iwx.c#L6709-L6827) · [Firmware queue allocation](https://github.com/openbsd/src/blob/f133b38f0e87720f82ec740eb05264298ecab82a/sys/dev/pci/if_iwx.c#L2816-L2899)

The P5 accepted the AP peer and returned queue 1, write pointer 0, and
reply flags `0x0001`. Os64 follows iwlwifi and iwx by recording the reply
flags and basing acceptance on the command error bit, size, queue ID, and
write pointer.
[Linux queue response handling](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/tx-gen2.c#L903-L948)

The P5 reached `station-queue-ready` on channel 1 with peer zero present,
queue 1 allocated, thirteen firmware replies, and bus mastering disabled
on exit. The successful reply retained flags `0x0001` and write pointer 0.

`WIFI=assoc-auth WIFISSID=<ssid> WIFICOUNTRY=<country>` adds one
open-system authentication exchange. The first transmit profile supports
channels 1 through 11 for a P5 configured for its actual country, `US`
or `CA`. The driver queries the firmware's current profile and requires
the configured country or the firmware's world profile. It intersects
that profile's active 20 MHz channel map with NVM and the host channel
limit before selecting the AP. The radio switch and firmware
country-change notifications can stop the attempt.
[Current firmware profile query](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/mac80211.c#L185-L192)

If firmware reports a matching country during station setup, Os64
refreshes the profile using the firmware's country and source before
starting the authentication session. A world-profile notice requests the
current profile again. The selected channel must still be eligible. A
conflicting notice or a new notice after session preparation begins
stops the diagnostic. Equal notices are coalesced within the attempt.
[Firmware country notifications](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/nvm.c#L564-L613)

The P5 accepted the current profile and showed an eligible transmit mask
of `0x07ff`. The scan heard a beacon with an empty SSID and missed the
configured AP. Station modes with an explicit SSID make up to three
passive passes when that SSID is absent. They retain the bounded result
set and the original RX window across passes. Each retry uses a fresh
scan UID and waits for the matching command reply and completion.

After the firmware acknowledges and starts the association session,
the driver posts one authentication request at the AP's lowest basic
rate. It checks completion for that descriptor and an open-system
response from the selected BSSID to the station MAC on the selected
channel. Both must succeed for `station-authenticated`. The diagnostic
stops DMA and the Wi-Fi data port remains closed.
[Firmware session start](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/time-event.c#L1316-L1405) · [Gen3 transmit completion](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/tx.c#L1550-L1618)

The P5 reached `station-authenticated` on channel 1. Firmware applied
the notified country profile and retained the `0x07ff` transmit mask.
The authentication request completed with TX status `0x01`, the AP
replied with status `0`, and PCI bus mastering was disabled on exit.

`WIFI=assoc-join` uses the same SSID and country arguments and runs
authentication and association in one firmware session. If a request
transmits successfully and the reply times out, the join probe can send
up to two more authentication requests to the same BSSID. Each uses a
fresh descriptor and sequence number. The `station_auth_rx` line counts
attempts, authentication MPDUs, and frames that failed reply validation.
The association
request advertises the selected AP's supported legacy rates and the
station's WPA2-PSK/CCMP profile. The driver checks the TX completion and
the selected AP's response, including its status and association ID.
After the peer update it takes timing from a fresh beacon and applies the
associated MAC context with the assigned AID. The console shows the
authentication result, association request, AP result, and firmware
updates. `/sys/net/wifi` retains TX and peer status codes, AID, and the
beacon, peer, and MAC checkpoints in `station_assoc`. The final
`station-associated` phase records acceptance by the AP and firmware
before DMA shutdown. The diagnostic keeps the data port closed.
[Association request and response fields](https://github.com/torvalds/linux/blob/v6.12/include/linux/ieee80211.h#L1236-L1266) · [Station context updates](https://github.com/openbsd/src/blob/f133b38f0e87720f82ec740eb05264298ecab82a/sys/dev/pci/if_iwx.c#L8628-L8644)

The P5 reached `station-associated` on channel 1 with AID 24. It found
the AP on the first scan and authenticated on the first attempt. Both
transmissions completed with status `0x01`, both AP replies returned
status `0`, and the beacon, peer update, and MAC update were confirmed.
PCI bus mastering was disabled on exit. The Bluetooth controller reported
ready, with no active input or audio links in the captured status.

Provide firmware scan requests, bounded scan results and the station
management needed to authenticate and associate with a selected BSSID.
Record the channel, signal and advertised security. Keep the first station
path to one BSSID at 20 MHz with legacy 802.11g-class rates. Advertise
the matching Supported Rates and Extended Supported Rates, honoring the
AP's required basic rates. Leave HT, VHT and HE capabilities unadvertised,
disable TX aggregation and decline block-ack setup in either direction.
Legacy OFDM tops out at a 54 Mb/s PHY rate. Measure actual throughput
after connectivity works. Before transmitting, intersect
device/firmware channel permissions with applicable regulatory restrictions.
Honor radio disable, and proceed with passive discovery or stop when the
available channel information does not authorize transmission.
[Linux wireless regulatory rules](https://wireless.docs.kernel.org/en/latest/en/developers/regulatory/processing_rules.html) · [Channel flags](https://docs.kernel.org/driver-api/80211/cfg80211.html#enum-ieee80211-channel-flags)

Accept a P5 scan that finds the controlled AP and an association confirmed
by both ends. Report association separately from authorization. Keep the
Wi-Fi data port closed and Wi-Fi DHCP idle through this slice. Exercise a
failed join and a retry, with deadlines and stale events tied to the
association attempt that produced them. Run the Bluetooth coexistence
check in § 4.

### W.3 Authorize a WPA2-Personal link

`WIFI=wpa2-probe` takes the same SSID and country settings as `assoc-join`.
It runs that association and keeps the receive window open for six seconds
after the MAC update. It can recognize EAPOL-Key frames arriving between
the association request and the end of the window. CRC and length checks,
the selected BSSID and channel, the station address, and the EAPOL and key
data lengths gate that receive path. The report counts valid EAPOL-Key
frames and frames matching the message 1 shape. `station-eapol-ready`
records receipt of message 1 and DMA shutdown. This diagnostic takes no
credentials, sends no EAPOL response, and keeps the data port closed.
[EAPOL-Key format](https://w1.fi/wpa_supplicant/devel/wpa__common_8h_source.html)

The P5 reached `station-eapol-ready` on channel 1 with AID 19. It decoded
four message 1 frames and shut down DMA. The Bluetooth keyboard and mouse
connected on the same boot after the Wi-Fi receive window closed. The
audio device was disconnected, so concurrent Bluetooth use remains open.

Support one WPA2-PSK network using CCMP. Run the four-way handshake in a
userland supplicant started by the kernel when the enabled Wi-Fi mode
needs station operations. The kernel gives that task exclusive station
control. Bind access to the task created at boot rather than whichever
program opens a public file first. Keep diagnostics read-only with respect
to station and key state. The W.3 brief must define the ownership checks,
handoff and revocation on task exit. Use a station service with the same
ownership for W.2 test operations.
[Kernel-launched services](../../../kernel/src/kernel.c)

Build the narrow WPA2-PSK supplicant on the BearSSL HMAC and AES
primitives already shipped by Os64. Use hostap as the protocol reference
and cross-check packet bytes and known-answer fixtures against it. Os64
already tests PBKDF2-HMAC-SHA1 and AES key wrap through WebCrypto. The
supplicant can reuse the crypto primitives without linking the browser.
Porting the broader hostap event loop, driver interface and network
configuration is outside the initial single-station scope.

The reusable engine in `userland/common/wpa2.c` takes the selected
association's addresses, AP RSNE, SSID, credentials and fresh nonce. It
returns an EAPOL reply and, after a valid message 3, a one-time pairwise
and group key action. The matching message 2 and association RSNE bytes
come from `abi/include/os64/wifi_rsn.h`. The engine checks the MIC,
replay counter, AP nonce, wrapped key data and the AP's RSNE. A repeated
message 3 can produce message 4 again without exporting keys. The
service sends message 4 with the data port closed and authorizes after
the reply and both key installs succeed.
[Hostap pairwise key derivation](https://github.com/freebsd/freebsd-src/blob/main/contrib/wpa/src/common/wpa_common.c#L454-L548) · [AES key wrap](https://www.rfc-editor.org/rfc/rfc3394)

The bounded `WIFI=wpa2-handshake` mode seats `/bin/wifid` on VT7
and isolates the controller while the task collects a passphrase and
reads a fresh nonce from `/dev/random`. Submitting an empty or
out-of-range passphrase repeats the hidden prompt. Once the task starts the
exchange, the AX210 runs the existing scan and association sequence.
The station mailbox publishes the selected beacon's RSNE and buffers
peer-validated EAPOL that arrived before the MAC update. The service
sends messages 2 and 4 through the non-QoS TX queue and verifies
message 3 through the shared engine. The diagnostic reports
`station-wpa2-exchanged` after message 4 TX completes and DMA stops.
The task wipes the returned key action in this mode.

The P5 observed one message 1 and transmitted one message 2 and one
message 4 after joining the selected WPA2 BSS on channel 1 with AID 10.
It reported `station-wpa2-exchanged` and stopped DMA.

The `WIFI=wpa2-keys` diagnostic submits message 4 and the authenticated
pairwise and group key action together. Knet sends message 4 first, then
installs CCMP for AP station zero through the firmware's
`DATA_PATH_GROUP/SEC_KEY_CMD` v1. It sends the pairwise key at index zero
and the multicast key at its negotiated index with the message 3 group
receive sequence counter. The driver checks both replies before opening
the software controlled port. The diagnostic keeps the port authorized
for up to three seconds or until the bounded receive window fills. It
then closes the port and stops DMA. The terminal phase
`station-keys-verified` records both acknowledgments and the completed
port transition. This checkpoint exercises key installation and
authorization. Protected frame delivery and replay handling require
the sustained link data path.
[Linux iwlwifi SEC_KEY_CMD and station binding](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/mld-key.c)

The P5 associated on channel 1 with AID 15 and completed the
authorization diagnostic with 20 firmware command replies. The terminal
report recorded `pairwise_ack=1 group_ack=1 port_opened=1 data_port=closed`
and confirmed PCI bus mastering had stopped.

The `WIFI=wpa2-rx` diagnostic continues after key installation and
replenishes the 512-entry receive ring for a 25-second observation.
The worker recycles a DMA page after handling its notification and
publishes buffers in aligned groups of eight. It rejects completion
IDs that name host-owned pages and drops multi-buffer fragments. The
AX210 verifies the CCMP MIC and reports decryption status. The driver
validates the transmitter and receiver, checks the key ID, and tracks
the receive packet number separately by traffic identifier and by
pairwise or group key. The group counters start at the RSC in EAPOL
message 3. `station-rx-observed` reports ring wraps and accepted unicast,
group and replay-drop counts. The observation consumes frames inside the
driver. Protected transmit and delivery to the Ethernet seam follow.
[Linux iwlwifi receive-ring ownership and restocking](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/wireless/intel/iwlwifi/pcie/rx.c)

On the P5 the receive worker processed 819 completions, republished
816 buffers and crossed one ring wrap. The controlled port closed
and DMA stopped at the end of the observation. The accepted protected
unicast and group counts both stayed at zero, so traffic delivery
remains open.

The `WIFI=wpa2-traffic` diagnostic uses the same authorized circular
receive path and sends a protected DHCPDISCOVER through the selected
AP. The NIC supplies CCMP encryption and the transmit packet number.
The receive path checks the CCMP packet number, validates the DHCP
reply and correlates it with the station MAC and transaction ID. The
diagnostic asks for unicast delivery and also accepts a matching
broadcast Offer. It stops after a transmit completion and a matching
Offer. Both outcomes appear in `station_probe`, and a complete exchange
ends in `station-traffic-verified`. Address configuration and general
IPv4 delivery remain part of W.4.
[DHCP reply delivery and transaction IDs](https://www.rfc-editor.org/rfc/rfc2131) ·
[OpenBSD iwx transmit offload](https://raw.githubusercontent.com/openbsd/src/master/sys/dev/pci/if_iwx.c)

On the P5, the test AP on channel 1 carried one protected Discover and a
matching protected unicast Offer. The AX210 completed TX with status
`0x01`. The receive path accepted the Offer as one pairwise CCMP frame.
The terminal report recorded `station-traffic-verified` and DMA shutdown.

The station service is the connection owner. Its connection requests
select a profile and enter the same scan, authentication, association,
and WPA2 sequence. Boot options select diagnostic entry points. A
future local client can submit connect and disconnect requests to the
service and observe its status through that boundary. Each request gets
a new association generation and a new supplicant session. The service
retains the PMK for the selected SSID in memory across associations. It
wipes the passphrase after derivation and obtains a fresh nonce for each
new association. A future widget can read status and request hotspot
selection, disconnect and reconnect through the station service. A
profile change must retire the previous profile’s PMK.

The service needs a bounded private interface for connection events, EAPOL traffic,
and key install and removal. Use the established Os64 entropy interface.
Give the kernel-launched task access before it becomes runnable. Bind access
to its task identity and the active association generation, including
when the network worker consumes a queued operation. A local, no-echo
credential prompt is the first provisioning path. Keep credentials out of
boot arguments, environment, logs, diagnostic files, and delivery bundles.
On owner exit, close the controlled port, invalidate queued work and
retire the association before another service takes ownership. Ordinary
traffic stays gated until the four-way exchange completes and both keys are
ready. Assign CCMP TX/RX, packet-number
and replay ownership explicitly for both unicast and group traffic. Use
hardware offload where confirmed for the pinned firmware and a vetted
implementation for any required host-side crypto.
[wpa_supplicant porting interface](https://w1.fi/wpa_supplicant/devel/porting.html) · [Os64 randomness](../completed/RANDOM.md)

Accept authorization against the controlled AP, with protected unicast and
group delivery exercised before general IPv4 enablement. A wrong password
leaves the port closed. Retries and duplicate handshake messages must
preserve installed-key state and replay protection. Disconnect, firmware
reset or loss of the supplicant closes the port and discards that
association's keys. Rejoin has fresh state. Exercise the Bluetooth
coexistence check in § 4 with the protected link.

### W.4 Run the existing IPv4 stack over Wi-Fi

Add the station data path in both directions at the `net_device` seam
under the controlled port. Boot explicitly selects the active external
device independently of enumeration order. Use that selection consistently
for dial, ingress and address ownership in `/sys/net`. Loopback remains
independent. With an explicit IP=, the first Ethernet NIC owns the static IP=/MASK=/GW=
profile. Local dials use the longest matching connected network; Wi-Fi wins
ties and owns the default route. Replies use the receiving interface and
its gateway. ARP entries and pending frames belong to their link. With no
IP=, Ethernet has no address on a Wi-Fi boot.

After association the live station configures the AX210 firmware rate table
with the selected legacy rates and single-stream transmit MCS mask. After
DHCP, protected unicast IPv4 uses firmware rate selection. A rejected
table leaves the basic rate available. Writing `rate basic`, `rate 54`
or `rate auto` to `/sys/net/wifi` switches policy on the same association.
The 54 Mbit/s override requires a 5 GHz peer advertising that rate.
`DEBUG_NET` adds cumulative counts of firmware-selected descriptors,
no-ACK attempts, successful TX reports by legacy rate or HT/VHT mode,
and the last accepted unicast RX rate flags. Each single-frame TX status
contributes one rate sample even when its cursor releases multiple frames.
Descriptors released through a Block Ack are counted separately.
[AX210 rate table v4](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/rs.h#L159-L188) · [Gen3 transmit flags](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/tx.h#L69-L87)

With `WIFI=dhcp`, the driver selects receive capabilities on each association.
A VHT80 offer includes two receive streams and a 65,535-byte A-MPDU limit
when the AP advertises two transmit streams, the NVM permits MIMO with
two receive antennas and firmware supports the receive Block Ack command
and reply below. The driver keeps the advertised receive chains if the AP
narrows the reply to HT, but requires confirmed VHT80 for a Block Ack
agreement. The transmit table stays single-stream. This requires no
diagnostic flags or writes to `/sys/net/wifi`.

To troubleshoot, add `WIFICOMPAT` to the kernel command line for a boot.
Automatic selection then keeps the negotiated channel width with one
receive stream, declines Block Ack and leaves ACK merging off. Explicit
diagnostic profiles still work. A failed or timed-out automatic Block Ack
command or response completion also selects this fallback on reconnect
for the rest of the boot. A clean disconnect triggers fresh negotiation.

On a bound link, `rx_profile` in `/sys/net/wifi` shows whether the receive
profile allows two streams and the larger aggregate. These capabilities
do not measure actual rates. `rx_policy` shows the current ACK merge switch
and boot-wide counts of agreements started and descriptors queued for
ordering. The router can request an agreement after traffic starts.

For hardware comparisons, boot with `WIFIPHYTEST DEBUG_NET` and write
`phy legacy`, `phy wmm`, `phy ht20`, `phy ht20-rx2`, `phy ht20-phy`,
`phy ht40`, `phy rx-ba`, `phy rx-ba2`, `phy rx-64k` or `phy auto` to `/sys/net/wifi`.
A changed profile starts a fresh association on a live station and closes
its Wi-Fi sockets. Use wired management for the test. Legacy omits QoS and
HT, WMM adds QoS, HT20 adds single-stream HT, and auto uses the negotiated
profile. On a confirmed HT20 association the HT20 profiles send the
same association request and firmware rate table. Each issues an RLC v2
update before the peer update. The rx2 arm requests two idle and active
receive chains when the NVM permits MIMO and lists at least two receive
antennas. The ht20-phy arm keeps one chain and issues a same-width
PHY_CONTEXT modify before RLC. The ht40 ceiling permits HT40 while
withholding the 80 MHz offer for a same-boot comparison. `rx_chain_count`
under `DEBUG_NET` shows the count from the last acknowledged RLC command
in this generation.
Record the generation, selected BSSID and `station_data` after
each lease. Compare the boot-wide counters by subtraction across each
transfer. `rx_unicast` covers protected data from the peer that passed the
initial descriptor checks. Its decoded count precedes the key and packet
number checks. `retry_bit` includes marked frames rejected during decode.
Use the change in `retry_decoded` divided by the change in `decoded` within
one association to measure the share of decoded frames marked Retry.
A marked frame may be the first copy delivered to the host.
With `DEBUG_NET`, `rx_addba` counts requests handled on the authorized
path, declines posted to the management queue and requests skipped while
busy. The TID mask covers the boot. The remaining sample fields describe
the latest request, including the starting sequence and requested window.
A posted decline does not prove the AP received it. `rx_rates` counts
accepted protected unicast descriptors. Its TID mask uses bit 16 for
non-QoS traffic. `ampdu` reports the firmware PHY flag independently of
Block Ack negotiation. `rx_ht_mcs` and `rx_vht_mcs` group MCS 0–7 by
modulation across stream counts. `rx_trial` counts two-stream HT/VHT
descriptors separately as `nss2` under `WIFIPHYTEST`. Subtract samples from the same association for a
transfer. [Intel rate fields](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/rs.h#L473-L525)
and [RX PHY flags](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/rx.h#L246-L253)
define the reported fields.

The CRC and overrun counters cover all reported receive frames during the
authorized session, including traffic whose addresses cannot be trusted.

On the P5, the same kernel and channel 44 BSSID carried two local 4 MiB
downloads per association. Each completed transfer verified the byte count.
Ethernet carried the management session. The historical table uses raw
`retry_bit` deltas for protected unicast frames during both trials, including the partial
transfer in the last row.

| Negotiated profile | Generation | Downloads (Mbps) | Frames marked Retry / decoded |
| --- | ---: | --- | ---: |
| HT40, opening control | 1 | 4.04 / 4.25 | 5,871 / 5,871 |
| Legacy, 20 MHz | 3 | 11.35 / 14.58 | 1,369 / 5,860 |
| WMM, 20 MHz | 5 | 16.00 / 16.25 | 565 / 5,867 |
| HT20 with WMM | 7 | 5.29 / 5.39 | 5,851 / 5,870 |
| HT40, restored control | 9 | 2.40 / timed out at 45 s | 5,658 / 5,658 |

Enabling HT at the same 20 MHz width and on the same QoS queue reproduced
the regression. The two HT20 transfers held zero and one TCP segment out of
order. Firmware-reported CRC and overrun counters on received descriptors
stayed flat throughout. First attempts that never produced a descriptor
are outside this measurement. Generations 6 and 8 timed out waiting for
WPA2 message 1 during the requested profile transitions. Both recovered.
The final HT40 association retained its lease and answered five of five pings.

On December 13 the P5 compared receive chains at HT20 on the same
channel 44 BSSID. Each generation used QoS queue 2 and automatic rate
selection. Each transfer delivered 4 MiB to the byte counter over SSH.

| Acknowledged chains | Generation | Downloads (Mbps) | Frames marked Retry / decoded |
| --- | ---: | --- | ---: |
| One | 3 | 7.06 / 7.01 | 3,777 / 6,032 |
| Two | 5 | 5.52 / 5.62 | 5,357 / 6,019 |
| One | 7 | 6.34 / 7.02 | 4,099 / 6,026 |

Decode rejects stayed flat, so the raw Retry deltas cover the decoded
population. TCP held zero segments out of order. Generation 5 reported
two equal packet numbers. A second receive chain did not improve these
transfers. Each transition timed out once waiting for WPA2 message 1.
Generation 9 restored automatic HT40 and obtained a lease.

A second comparison used checked 4 MiB TCP streams to the same AP
with SSH confined to the wired management connection. Two 32 MiB wired
controls reached 875 and 943 Mbps. The HT20 profiles used one chain.

| Negotiated profile | Generation | Downloads (Mbps) | Decoded frames marked Retry |
| --- | ---: | --- | ---: |
| Automatic HT40 | 1 | 5.37 / 5.40 | 5,754 / 5,756 |
| HT20 | 3 | 8.78 / 7.86 | 3,133 / 5,757 |
| HT20 with PHY_CONTEXT modify | 5 | 5.20 / 5.60 | 5,440 / 5,758 |
| HT20 | 7 | 5.41 / 5.38 | 5,497 / 5,824 |
| WMM | 9 | 17.68 / 17.90 | 456 / 5,756 |

Reissuing PHY_CONTEXT showed no gain. The restored control also slowed,
so these measurements cannot attribute the difference to the command.

The channel masks allowed 80 MHz. The P5 saw a VHT Operation basic
MCS map of `0x0000`. Taken literally this requires MCS 0–7 on up to
eight spatial streams, inconsistent with the AP’s four-stream capability
maps. [Linux mac80211 documents this interoperability problem](https://github.com/torvalds/linux/blob/v6.15/net/mac80211/mlme.c#L379-L390).
Os64 treats zero as an unspecified basic set. Nonzero requirements still
have to fit the single-stream transmit MCS 0–7 offer. The separate AP RX and TX
capability maps, association response, channel geometry and regulatory
limits still apply. Under `DEBUG_NET`, `ap_vht_basic` reports the raw map
and compatibility decision. Interpret the map only when `present=1`.

With the zero-map exception the P5 negotiated VHT80 on channel 44.
Two checked 4 MiB downloads per profile on one boot exposed a receive
problem specific to the VHT80 runs in this comparison.

| Profile | Generation | Downloads (Mbps) | Firmware-split subframes discarded | TCP segments held out of order |
| --- | ---: | --- | ---: | ---: |
| Auto VHT80 | 1 | 1.14 / 1.24 | 920 | 1,559 |
| HT40 ceiling | 3 | 6.21 / 6.22 | 0 | 0 |
| Auto VHT80 | 5 | 1.28 / 1.36 | 938 | 1,557 |

The Retry share of decoded unicast data was 100% in these six transfers.
Generations 2 and 4 timed out waiting for WPA2 message 1. The next
generation acquired a lease in each case.

The selected AP’s scan snapshot in `/sys/net/wifi` lists WMM parameter availability,
HT and VHT capability presence and the channel width reported by its
beacon operation elements. With `DEBUG_NET`, the snapshot also gives center
channels, MCS maps, and the separate NVM and country-profile 40 and 80 MHz
bits on valid non-DFS 5 GHz channels. [Intel channel flags](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-nvm-parse.c#L130-L163)

The live station offers WMM best effort and transmits on one spatial stream
at MCS 0–7 when the AP capabilities permit it. Authentication starts on
the primary channel at 20 MHz. The offer and association response bound
the operating profile. A 40 MHz pair or 80 MHz block requires permission
on every constituent channel, a resolved country, and the corresponding
MCC width capability. After a width change the driver programs the receive
chains through RLC v2 and waits for acknowledgement before updating the
AP peer. 2.4 GHz stays at 20 MHz. The associated MAC uses
the AP's EDCA parameters. TID zero has its own firmware queue, descriptor
ring and completion cursor. Authentication, EAPOL and Block Ack responses
use the management queue. Each outgoing protected QoS frame carries one MSDU.

For HT and VHT unicast IPv4 and ARP, the AX210 can return a separate
RX_MPDU descriptor for each MSDU inside one A-MSDU. Each descriptor
must pass the data header, address, CCMP, SNAP and key checks. The split flag
distinguishes index zero from ordinary data. The first subframe advances
the pairwise PN for its TID. Subsequent subframes must match that PN,
TID, sequence number and next index. The worker
delivers them individually and retains no pointers into recycled pages.
A final descriptor closes the sequence. An unsplit on-air aggregate
remains unsupported. Under `DEBUG_NET`, `split_accepted` counts accepted
subframes and `split_invalid` counts unexpected continuations.
`split_first` counts accepted index-zero descriptors and `split_last`
counts accepted final descriptors. Retry accounting treats split
subframes individually. [Intel RX descriptor flags](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/rx.h#L176-L185)
and [OpenBSD iwx receive handling](https://github.com/openbsd/src/blob/f133b38f0e87720f82ec740eb05264298ecab82a/sys/dev/pci/if_iwx.c#L5317-L5324)
show the split indicator and the distinction between index zero and later
subframes.

On the P5 with split delivery and zero-based indices, checked VHT80
downloads reached 6.37 and 7.28 Mbps at 4 MiB, then 6.29 and 5.62 Mbps
at 16 MiB. The same first-generation lease survived all 40 MiB. The
driver accepted 29,300 split subframes with 14,650 starts and ends.
There were six equal packet numbers and six unexpected continuations.
The two shorter runs held zero TCP segments out of order. The longer
pair held 2,406 and dropped 393 out of order. Ten gateway echoes under
load averaged 270 ms with a 347 ms peak, versus 4.2 ms idle. Decoded
unicast data still showed 100% Retry.

The driver disables TX A-MPDU for all TIDs when it creates the AP peer.
Association updates the peer's width without changing those TIDs. The
station declines requests outside the supported receive agreement. [Intel station setup](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/sta.c)

The P5 sent a decline for each of two 64-slot requests on TIDs 7 and 0
before a VHT80 control run and another for TID 0 during the run. Across
40 MiB of checked downloads, 28,559 of 28,751 accepted unicast descriptors
reported 80 MHz. None carried the PHY A-MPDU flag. All 28,759 decoded
descriptors carried Retry. These are counts at the receiver. The controls
cannot establish why the initial transmissions are absent.

The diagnostic `phy rx-ba` uses the single-stream offer. On VHT it
permits the same agreement as the automatic two-stream profile.
The AP must request immediate Block Ack on TID 0 with at least 64 slots.
The station accepts a 64-slot window. TX aggregation remains disabled. The driver requires
capability 63 and the RX_BAID_ALLOCATION_CONFIG v2 command with a v1
reply. Queue zero serializes the allocation with group key updates.
Only a successful allocation permits a positive response. The response
leaves the A-MSDU-in-BA bit clear. A refusal returns to unaggregated
traffic. Ending the authorized trial restores the automatic profile
unless the operator has selected a different profile.
[Intel allocation command](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/datapath.h#L447-L527)
and [capability selection](https://github.com/openbsd/src/blob/f133b38f0e87720f82ec740eb05264298ecab82a/sys/dev/pci/if_iwx.c#L3496-L3508).

Knet copies matching receive descriptors into a 64-slot window indexed
by the low six bits of the 12-bit sequence number. Each slot can hold
up to eight pieces totaling 5,120 bytes. The worker checks the header
and decryption result before inserting a frame. It checks packet numbers
in delivery order. A complete prefix can drain immediately. A firmware
release, a window slide or a 100 ms hole timeout can skip missing or
incomplete frames. DELBA from the originator requests firmware removal.
On successful removal the worker delivers buffered complete frames in
sequence, skipping holes and incomplete split frames before returning to
direct receive. The next agreement resets the window before use. The boot-wide
`rx_ba` counters report allocations, rejections, removals, queued and
ignored descriptors, and explicit release notifications. Reconnect
discards the agreement as part of firmware teardown.
[Intel reorder fields](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/rx.h#L236-L253)
and [release layouts](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/rx.h#L793-L827).

The P5 control and receive agreement used the same VHT80 association
offer and automatic transmit policy on channel 44. Generation 1 had
no receive agreement. Generation 2 timed out waiting for WPA2 message 1.
Generation 3 acquired a lease and firmware allocated one session.

| Profile | MiB per transfer | Verified Mbps | TCP held out of order | TX mailbox full |
| --- | ---: | --- | ---: | ---: |
| Single-stream control | 4 | 8.10 / 7.37 | 0 | 0 |
| rx-ba | 4 | 49.11 / 51.77 | 0 | 119 |
| rx-ba | 16 | 49.03 / 55.81 | 0 | 6,887 |
| rx-ba | 64 | 56.09 / 55.35 | 0 | 46,467 |

Across 168 MiB the receiver ordered 120,762 descriptors. Retry fell
from 100% of decoded unicast data on the control to 2.29%. Ten gateway
echoes during the large transfers averaged 52 ms and peaked at 99 ms.

`phy rx-ba2` adds a second receive stream to the receive agreement trial
when VHT80 is eligible, the AP supports two-stream transmit, MIMO is
permitted and the NVM lists two receive antennas. HT advertises unequal
TX and RX capabilities and disables spatial multiplexing power save.
VHT advertises receive MCS 0–7 on both streams. RLC requests two active
and idle chains. The transmit offer and rate table stay single-stream.
[HT and VHT capability fields](https://github.com/torvalds/linux/blob/v6.12/include/linux/ieee80211.h#L1661-L1707)
and [VHT MCS map values](https://github.com/torvalds/linux/blob/v6.12/include/linux/ieee80211.h#L1871-L1888).

Automatic selection enables cumulative TCP ACK replacement when firmware
allocates the receive agreement. Removal or teardown clears it. On explicit
receive trials the switch starts off and `ack merge` and `ack normal`
toggle it without reassociation.
With at least four entries queued, the driver can replace the tail up to
three times when consecutive bare IPv4 TCP ACKs advance for the same flow
and sequence. The previous entry must show that the tail also advanced.
Duplicate ACKs, options, zero windows, payloads and control flags bypass
replacement. The replacement copies the newer frame before DMA submission.
`rx_trial` shows the switch and the cumulative number of replacements.
Link teardown clears the switch.

On the same kernel the P5 received 16 MiB at 42.68–54.70 Mbps on
one stream and 62.47–86.06 Mbps on two. The two-stream profile used
two actual streams for the 64 MiB comparison below. Each row combines
mailbox events over two verified transfers on generation 5.

| ACK handling | Verified Mbps | Mailbox full | ACKs replaced |
| --- | --- | ---: | ---: |
| Normal | 80.86 / 80.83 | 35,225 | 0 |
| Merge | 82.78 / 83.54 | 244 | 21,569 |
| Normal | 88.07 / 81.90 | 30,775 | 0 |

Merging reduced queue pressure without a consistent speed increase.
`phy rx-64k` uses the `rx-ba2` stream selection and raises the advertised
HT and VHT maximum A-MPDU length exponents from zero to three on a
VHT offer. This permits 65,535 bytes instead of 8,191. The receive
agreement still uses a 64-slot reorder window. Compare `ampdu_desc`
and `ampdu_runs` deltas for an estimate of the descriptors per burst.
The former counts decoded TID-zero A-MPDU descriptors matching the
agreement before ordering. The latter counts the first such descriptor
and changes of the firmware PHY toggle. Missing bursts or retransmissions
can affect the estimate.
[HT and VHT exponents](https://github.com/torvalds/linux/blob/v6.12/include/linux/ieee80211.h#L1728-L1755)
and [iwlwifi PHY toggle handling](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/rxmq.c#L2022-L2036).

On the P5 the two-stream comparison used channel 44, automatic transmit
rates and one lease per aggregate limit. Each row combines two checked
downloads, dividing total payload bits by total receiver time. Descriptor
counts per run use the combined counter deltas. The mailbox count records
busy returns to the network stack.

| Profile | ACK | MiB each | Mbps | Descriptors per run | Mailbox full |
| --- | --- | ---: | ---: | ---: | ---: |
| rx-ba2 | Normal | 64 | 84.10 | 4.82 | 28,317 |
| rx-ba2 | Merge | 64 | 84.97 | 4.70 | 248 |
| rx-64k | Normal | 64 | 105.06 | 26.23 | 58,514 |
| rx-64k | Merge | 64 | 117.50 | 29.90 | 3,592 |
| rx-64k | Merge | 128 | 116.51 | 27.77 | 6,507 |

The two 128 MiB downloads reached 117.06 and 115.97 Mbps individually.
Across these ten transfers, the TCP counters recorded zero segments
held or dropped out of order. Ten gateway echoes under the 128 MiB
load averaged 24.73 ms and peaked at 46.50 ms. The tests used a local
sender with separate wired management.

On the same rx-64k lease with ACK merging, the sender measured a single
64 MiB download, two simultaneous pairs and a final single download.
Total rates from first send through last verification were 109.64,
125.60, 107.41 and 123.47 Mbps. The second pair had 42 sender
retransmissions and 55 segments held out of order. Two connections gave
no repeatable speed advantage.

With a 256 KiB send buffer request on the Linux sender, single downloads
reached 105.11 and 108.00 Mbps with zero full mailbox events. Median
sender TCP round-trip estimates were 27.37 and 26.64 ms, sampled every
512 KiB. With default buffer sizing before and after, rates reached
122.75 and 116.40 Mbps with median estimates of 59 and 60 ms. A sender
buffer limit reduced queue pressure at a cost in throughput.

The Internet comparison used Fast.com in Yonder on the P5. The page
reported 83 and 150 Mbps on successive runs. During the second run a
wired observer sampled `/sys/net/ax2100` once per second. The first 20
consecutive samples above 100 Mbps covered 456,143,184 received bytes
in 19.996 seconds, averaging 182.50 Mbps with a 237.17 Mbps peak.
Including the next three samples as traffic fell gave 162.20 Mbps.
Interface bytes include Ethernet headers and background traffic. The
page's measurement interval was unknown. During the complete observation
including upload traffic the driver counted 80,544 full mailbox events
and 71,358 ACK replacements. The same receive agreement stayed active.

On a subsequent P5 boot with automatic selection and diagnostic flags off,
the first association used VHT80 on channel 44, two receive streams and
the larger aggregate limit. Firmware allocated one receive agreement.
ACK replacement was active. Two verified 64 MiB downloads on this lease
reached 124.01 and 98.47 Mbps. The driver queued 46,012 and 46,005
descriptors for ordering and recorded 599 and 2,519 full transmit mailbox
events. Neither transfer recorded a receive error, radio TX failure or
TCP segment held or dropped out of order. A separate playback test using
the same receive settings ran fullscreen 1080p video with Bluetooth audio
for 18 minutes without reported stalls.

The `station_data` line reports the selected mode, width and queue IDs.
A hotspot without usable WMM keeps the legacy path. A failed QoS setup
gets a clean legacy attempt on the same BSSID if it remains eligible,
even if another AP has become stronger. If that BSSID is absent or
ineligible, the best eligible replacement gets the legacy attempt.
A failed legacy join uses the normal band retry budget. With
`DEBUG_NET`, the report retains the last
device fault’s generation, setup stage, command and available firmware
assertion words across that retry. Hardware acceptance covers the negotiated profile,
protected transfer and Bluetooth playback during sustained load.
[Intel MAC EDCA configuration](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/mac-ctxt.c#L481-L510)
· [Intel MCC width capabilities](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-nvm-parse.c#L1698-L1721)

Start and reset the Wi-Fi DHCP transaction in the same serialized network
context that handles replies and timers. Bind it to the selected device
and current connection, reject stale or mismatched replies and invalidate
the lease, DNS and neighbor state on link loss or lease expiry. Retire
connections using the old link so they cannot resume under a new lease.
Reacquire on reconnect or expiry. Renewal and rebinding are follow-on
work for uninterrupted leases. The Wi-Fi path starts without a wired
address, mask or gateway. The slice brief should spell out what happens
when DHCP options are missing and how a configured `net.conf` resolver
override interacts with the DHCP-provided name server.
The legacy wired DHCP fallback stays on the legacy path.
[Os64 resolver](../../../userland/libos64/resolve.c) · [DHCP lease rules](https://www.rfc-editor.org/rfc/rfc2131.html#section-4.4.5)

The first leased implementation uses `WIFI=dhcp` to select
`ax2100` as the external uplink. The station service keeps the
association owned after the key exchange. The driver copies plaintext
Ethernet frames into a bounded transmit queue and gives the AX210
protected 802.11 frames. The live path buffers 64 frames and can post 16
to firmware, each in its own DMA page until the completion cursor passes it.
On a QoS data queue firmware can also release a prefix through a compressed
Block Ack notification. The driver checks the station, TID, queue and
outstanding interval. With `DEBUG_NET`, `ba_reclaimed` counts descriptors
released this way. [Intel Gen3 TX reclaim](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/mvm/tx.c#L2030-L2101)

A pending key update drains the posted frames first. The live TX counters in
`/sys/net/wifi` distinguish a full software queue from a failed radio status.
The first frame in an empty TX mailbox requests a wake unless knet is
draining live RX and will check TX before parking. Further enqueues share
that wake or the completion that makes a DMA slot available. The
`wake_requests` and `coalesced` counters count those two enqueue decisions.
A receive pass can collect arrivals during delivery up to its 16-notification
budget. If more work is ready it leaves the worker doorbell set, then gives
outgoing frames and the protocol timers their turn.
UDP and echo writers can sleep and retry when that queue fills.
The driver delivers replay-checked ARP and IPv4 from
the authorized station to the Ethernet seam. DHCP starts in knet
after the keys are ready and initially asks for broadcast replies.
Retries allow a unicast Offer or ACK. The Wi-Fi client validates the
reply device, transaction, station address and selected server. It
uses a /24 mask when the server omits a mask and leaves the gateway
or DNS unset when those options are absent. A matching ACK must
supply a lease lifetime. `/sys/net/ip`, `/sys/net/ax2100` and
`/sys/net/dhcp` expose address ownership and the lease.
If three transmitted authentication requests in the initial join go
unanswered, the driver can start two more firmware authentication
sessions for the selected BSSID. It waits 16 seconds before each new
session and services the RX ring during that wait. The station service
keeps the credentials in memory until association or terminal failure.
VT1 reports the round and `/sys/net/wifi` exposes `station-auth-retry-wait`,
`station-auth-retrying`, `station-dhcp-bound` and `failed` phases.
The first leased mode retires the association on DHCP failure, lease
expiry, an AP departure, device failure or owner exit. Once a live
association has opened its controlled port, recoverable failures start a
fresh scan and key exchange on the same NIC after DMA drain and reset.
The retry delay doubles from two seconds to a maximum of 32 seconds and
resets on a lease. Shutdown, owner exit and an unsafe DMA stop terminate
recovery. The sysfs snapshot includes the generation and selected BSS.

The driver programs the device and MAC power tables after association,
with firmware idle keepalives at a minimum of 25 seconds and three DTIM
intervals. During a lease, protected group-key requests reach the
supplicant. It checks the replay counter, MIC and wrapped key before
committing a new GTK. Knet acknowledges the exchange over the pairwise
key after the firmware accepts the GTK. Repeated requests can resend a
reply while preserving the packet-number floor. A protected pairwise
restart request initiates a fresh association. A departing AP, missed
beacons, silence after receiving beacons, or sustained failed transmissions
can initiate recovery.

The first P5 leased boot carried a ping after Ethernet was unplugged,
then dropped the Wi-Fi interface before Yonder could complete a dial.
The cumulative MSI-X report contained the firmware error bit
(`csr=0x02000003 fh=0x00000001`). For a live firmware fault the
driver now closes the port, records the interrupt and outstanding
transmit state, and gives MAC access a bounded window to read the
LMAC and UMAC assertion records before the DMA stop and reset.
[AX210 MSI-X causes](https://raw.githubusercontent.com/openbsd/src/master/sys/dev/pci/if_iwxreg.h) ·
[OpenBSD iwx firmware error capture](https://raw.githubusercontent.com/openbsd/src/master/sys/dev/pci/if_iwx.c)

After about two minutes of steady ping replies, opening Yonder reproduced
the fault at `tx_next=256`, with LMAC `0x00004216` and UMAC `0x20000070`.
Gen3 uses a 16-bit hardware transmit cursor. The host indexes the 256
DMA slots with its low eight bits and uses the full cursor for the
doorbell and TX completion matching. The host fixture checks both
through the first descriptor wrap.

Two warm attempts and a cold attempt on the P5 received transmit
status `0x01` without an authentication MPDU. The Wi-Fi DHCP path
asks firmware to forward management and control frames while
unassociated, then restores the normal filter in the associated MAC
update. The host still validates authentication replies against the
station and selected BSSID. `auth_radio` counts RX notifications,
selected-AP beacons and departure frames during authentication.
`link_departure_reason` preserves the reason code if the active link
subsequently disassociates. The P5 still timed out with management
forwarding enabled. It received 16 RX notifications, including eight
beacons from the selected AP, and counted no departure frames.
[Intel firmware MAC receive filter definitions](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/net/wireless/intel/iwlwifi/fw/api/mac.h)

Accept the existing P5 static Ethernet boot, a QEMU legacy DHCP boot and a
P5 Wi-Fi boot with the old static tokens still present. With Ethernet
physically disconnected, prove lease acquisition, gateway reachability,
DNS and a Yonder page load. Exercise DHCP timeout, a wrong Wi-Fi credential,
and reconnect with delayed traffic from the old association or lease.
Repeat with the Ethernet cable attached and verify the selected uplink
and source address. Record the active device and who supplied the lease
in the evidence. Run the Bluetooth coexistence check in § 4 while
loading a page on the Wi-Fi link.

Exercise parsing and frame conversion with host fixtures and use
`WIFI=probe` for hardware scan, association, key and link-frame checks
that can run while wired IP remains active. For the Wi-Fi-only boots,
set `LOGD=/home/wifi-boot.log` and collect the log after a wired reboot
if the Wi-Fi lease never comes up. Check the leased address locally
before attempting SSH. If the Wi-Fi segment reaches the PC update server,
use its address from that segment for `os64get`, with a local
`/home/hosts` entry if helpful. Stage the test build over Ethernet
before the Wi-Fi boot so evidence collection works without that route.
[Log daemon](../../../userland/apps/logd/logd.c)

### W.5 Prove 5 GHz on a non-DFS channel

Reuse the association, WPA2 and IP path at 20 MHz with legacy 802.11a
rates. Resolve the channel permissions for the applicable regulatory
domain before transmitting. Add and verify the band-specific channel
entries, scan mode and rates on an allowed non-DFS channel. Leave DFS
channels unavailable in v1. An AP channel move outside the supported
set should drop the link without
sending on the unsupported channel. 5 GHz adds a bounded RF and
interoperability test once 2.4 GHz works. HT, VHT and HE rates, aggregation,
block-ack and reorder buffers belong to the throughput follow-on. DFS,
wide channels, 6 GHz, WPA3 and roaming can be planned separately.
[Linux wireless channel flags](https://docs.kernel.org/driver-api/80211/cfg80211.html#enum-ieee80211-channel-flags) · [DFS background](https://wireless.docs.kernel.org/en/latest/en/developers/dfs.html)

For a saved network name advertised on both bands, prefer an eligible
5 GHz BSS. Keep candidates distinct by BSSID and band. On initial join
and after a lost 5 GHz link, give the preferred band a bounded chance to
recover. A single missed beacon, scan pass or authentication reply should
not spend that budget. If repeated complete scans find only an eligible
2.4 GHz BSS, join it without waiting on authentication timers for an
absent radio. If a 5 GHz BSS was found, allow retries for transient join
failures before falling back. Keep retry counts bounded across fresh scans
and association generations. Report the selected band, channel, BSSID and
fallback reason. Keep a working fallback connection through the session;
on the next reconnect, prefer 5 GHz again.

The DHCP station scans channels 36–48 and 149–165 in four-channel-number
steps when both firmware profiles permit them. With a firmware country that
matches the installation, the station may address a compatible infrastructure
AP heard during the passive scan on a valid, non-radar channel with 20 MHz
permission in the country profile. The firmware ACTIVE bit governs active
scanning. While the firmware reports the world profile, the station retains
the active 20 MHz intersection and can wait up to three scan passes for a
country notification. A bare `WIFIINDOOR` boot option declares an indoor
installation for channels marked indoor-only by either profile. The 5 GHz MAC
uses short slots and legacy OFDM rates. The `profile_5g` line in
`/sys/net/wifi` records the indoor setting and the input channel masks.
[Intel channel flag definitions](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-nvm-parse.c#L130-L146) · [Intel location-aware regulatory channel initialization](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-nvm-parse.c#L439-L452)
[Linux UHB channel map](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/intel/iwlwifi/iwl-nvm-parse.c#L87-L99) · [Linux station slot timing](https://github.com/torvalds/linux/blob/v6.12/net/mac80211/mlme.c#L3119-L3122)

Live DHCP joins recycle the receive ring across passive scan passes,
including scans restricted to 2.4 GHz. With eligible channels on both bands, up to three complete passive scans give
5 GHz time to appear. An unanswered authentication gets up to three rounds of
three requests with 16 seconds between rounds. Other AP join failures get up
to two 5 GHz station generations. A successful lease resets the preference
for the next reconnect. `/sys/net/wifi` exposes `band`, `band_selection`,
and the BSSID marked `selected=1`.

Host station fixtures exercise same-name APs with a stronger 2.4 GHz signal,
a successful second authentication round on channel 149, three scans for a
2.4 GHz-only AP, fallback after nine unanswered requests, and a return to
5 GHz after the fallback lease ends. They also cover indoor restrictions,
country-profile refresh and an associated AP announcing a move to DFS.

Accept scan, protected join, DHCP and a Yonder fetch on a controlled 5 GHz
AP, with the actual channel recorded and 2.4 GHz rechecked. Include a
channel-filter test proving the driver refuses transmissions on a
restricted channel.

## 4. Evidence and tracker upkeep

Keep parsing cores independently host-testable and fuzz firmware
notification and RX descriptor decoding, beacon and probe-response
headers and information elements, and EAPOL parsing. Validate device
lengths against the actual DMA buffer and frame boundaries before
dispatch. Model station, key and DHCP transitions in host tests with a
fake AP or DHCP peer, and use mutants to prove the tests reject broken
transitions. Use QEMU for wired and loopback regressions and the P5 for
AX210 firmware and RF evidence.

Expose a read-only `/sys/net/wifi` report with the firmware version,
interrupt mode, current phase, channel and latest failure. Show
firmware boot, scan, association, authorization and IP readiness as
distinct milestones. Keep secrets outside the report and logs.

Show the AX210 initialization result on the system console. Use the
system boot log for detailed initialization milestones and failures.
For `WIFI=dhcp`, show when Wi-Fi obtains a lease or when DHCP fails. Keep
the assigned address, gateway and netmask in the live DHCP status under
`/sys/net/dhcp` without printing those values in the routine Wi-Fi boot log
or on the console. The wired boot entry retains its current logging.

For the Bluetooth coexistence check in W.2 through W.4, compare against a
Bluetooth-only baseline on the same P5. Use the Bluetooth keyboard and
mouse while playing a track on the headphones through a scan and while
associated. Listen for stutter and record changes in
`/sys/audio`'s `underruns_since_read` and the Classic slot's `a2dp:`
slip counter. W.4 also checks with active Wi-Fi data traffic.

Use the normal P5 update path through the Windows server and
`os64get -a`. Serve the small frozen set of tested files with a SHA-256
manifest so the same builds are installed across hardware runs. Record
the boot token with the tested set and apply it by hand on the P5.

Start each slice with a concrete task list and acceptance proof. Keep
known work under its `W.n` parent as `W.n.m` rows. Append newly discovered
work with `ADDED YYYY-MM-DD` and the reason. Preserve task statuses and
implementing PRs. Close the parent after the slice's acceptance, including
hardware checks where specified. The [shared tracker format](../../../tools/TRACKERS.md)
defines the CSV columns.

Once the Wi-Fi arc passes acceptance and its implementation slices are
merged, move this design to `docs/design/completed/WIFI.md` and update
the links that point to or from it.

```sh
python3 -I tools/tracker.py --csv docs/design/pending/WIFI_TRACKER.csv --prefix W --quiet
~/tracker.sh wifi
```

## 5. Decisions for review

- Use explicit boot selection with `WIFI=probe` and `WIFI=dhcp`, keeping
  the P5's existing static Ethernet entry as the wired boot.
- Use the native OpenBSD driver as the main implementation reference.
  Choose the exact firmware/API and the interrupt mode in W.1.
- Put WPA2 negotiation in the kernel-launched userland service. Settle
  code reuse, ownership mechanics and the security tests in the W.3 brief.
- Make 2.4 GHz the first end-to-end gate and track non-DFS 5 GHz as the
  next hardware proof.
- An isolated open AP could provide an early frame and DHCP diagnostic
  if the operator wants it. The default plan uses host fixtures for that
  separation and keeps the first P5 IP acceptance on WPA2-Personal.
