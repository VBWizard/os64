// sysfs.c — /sys: the machine as files.
//
// The second synthetic filesystem (procfs was the first; the shared guts —
// text buffer, snapshot handles, mount dance — live in synthfs, extracted
// the day this file was born). Where /proc renders the scheduler's view of
// the world and stays processes-ONLY, Plan 9 style, /sys renders MACHINE
// STATE THAT IS NOT A PROCESS — starting with what PCI discovery found at
// boot. The split is deliberate lineage: Linux built sysfs for its 2.6
// driver model precisely because /proc had silted up with kernel state that
// was never a process; os64 gets to draw the line on day one instead of
// spending a decade dredging.
//
// That sentence used to say "renders the HARDWARE's view", and it was true
// until 2026-08-21, when /sys/clipboard arrived and it stopped being true.
// Amended rather than stretched: a clipboard is system state and belongs
// under /sys, but it is not hardware, and the alternative homes were worse.
// /proc is processes only (ruling #7 of SUCCESSION.md). /dev — where Plan 9
// actually kept snarf — is os64's NARROWER Unix-shaped /dev, whose own
// devfs.c says "there is no position, no snapshot, and no buffer: a device
// answers from its nature, not from stored bytes"; the clipboard is stored
// bytes with a length and a position, so filing it there would have made
// that comment a lie on arrival. The day /dev grows into a Plan 9-style
// SERVICE namespace (mouse, draw), snarf's cousins live there and this gets
// revisited. See CLIPBOARD.md.
//
// The namespace (grown consumer-first, like everything else):
//
//   /sys/                        the root: "bluetooth", "bus", "console", "cpu", "memory", "net",
//                                "acpi", "block", "cache", "conf", "gui", "log", "mounts",
//                                "openfiles", "random", "shlib", "clipboard", "appearance", "decorations", "mouse", "usb", "audio",
//                                "mediakeys"
//   /sys/boot-kernel             the exact ELF handed to this boot by Limine
//   /sys/acpi                    everything the firmware's ACPI tables
//                                said, used or not: every table, the
//                                FADT's power-management facts, the MADT's
//                                CPUs and interrupt controllers, PCI's
//                                configuration windows, the HPET, \_S5, and
//                                the walk's problems. Read it FIRST on a
//                                machine meeting os64 for the first time
//   /sys/bluetooth/scan          discovery status; write "scan" to request.
//   /sys/bluetooth/connection    LE HID peer status, slot commands and persistent bonds.
//   /sys/bluetooth/devices       snapshot of the latest Classic/LE results.
//   /sys/audio                   the sound stream: its sink, state and ring,
//                                the position, underruns since boot and since
//                                this file was last read, the null sink's
//                                pump. Read it FIRST when sound stutters
//   /sys/mediakeys               the media-key sessions, the focus word, the
//                                last press and the rule that routed it.
//                                Read it FIRST when a press goes nowhere.
//                                WRITE `press play|pause|next|previous|stop`
//                                to route a press as the headphones would
//   /sys/usb                     the xHCI controllers and what is on each, how
//                                often the poll that serves them came round,
//                                and what Bluetooth did when. Read it FIRST
//                                when a USB or Bluetooth device answers late
//   /sys/console/font            the face the virtual terminals draw with.
//                                READ: which face, its cell, the grid it
//                                gives this screen, and the verdict on the
//                                last one offered. WRITE: a PSF2 image, in
//                                as many pieces as the writer likes, judged
//                                at CLOSE — or the word "boot". The write
//                                side is console_font.h; CONSOLE_FONTS.md
//                                is the design.
//   /sys/memory/frames           the frame table (FRAMES.md): the books,
//                                frames by owner, runs by length, and its
//                                lock's waits and holds. Read it FIRST when
//                                memory or a stall is the question
//   /sys/memory/ledger           the small-object ledger: rows against its
//                                wall, entries, borrowed chunks, policy
//                                counters, common free holes, its lock
//   /sys/memory/reap             ended threads' stacks waiting for kworker,
//                                what it gave back, how long thread makers
//                                waited for it (thread_reap.h)
//   /sys/memory/shootdown        the waited invalidation's rounds, the late
//                                ones and the longest wait (smp_core.h)
//   /sys/memory/usercopy         user copies that faulted after their check, and the check's refusals
//                                and answered not copied (user_copy.h)
//   /sys/random                  the entropy pool: which instructions the
//                                CPU advertises and which passed the boot
//                                variation check, what seeded the pool,
//                                and every counter it keeps (RANDOM.md).
//                                Read it FIRST when a TLS handshake stalls
//   /sys/bus/                    one entry: "pci"
//   /sys/bus/pci/                one file per discovered function, named
//                                bus:dev.fn in hex — "00:1f.3", lspci's
//                                spelling (no 0000: domain prefix; os64
//                                enumerates a single PCI segment, and the
//                                filename grows the day the scan does)
//   /sys/bus/pci/00:1f.3         the function, one "key: value" fact per line
//   /sys/cpu/                    the processors: "count", then one directory
//                                per CPU, named by CPU number
//   /sys/cpu/count               how many CPUs the scheduler runs, bare
//   /sys/cpu/waits               what a wait giving back the caller's
//                                interrupt state costs, and the tripwire
//                                for a kernel thread it would leave off
//                                (wait_if.h); its since-read maximum starts
//                                again at each read, as /sys/usb's does
//   /sys/cpu/<n>/time            the CPU's time ledger (was /proc/cores
//                                until 2026-08-12 — a machine fact wearing a
//                                process-tree address; top(1) followed it here)
//   /sys/cpu/<n>/state           its APIC ID, and the bits that can strike a
//                                CPU off the schedule — READ, side-effect
//                                free, no NMI
//   /sys/cpu/<n>/probe           WRITE "probe": fire a diagnostic NMI at the
//                                core.  READ: the last snapshot, rendered.
//   /sys/net/                    the networking view: "ip", "dhcp", "tcp",
//                                then one file per REGISTERED NIC, named as
//                                the driver registered it ("r81250") — never
//                                by index, which would renumber if probe
//                                order changed
//   /sys/net/ip                  the machine's address. MACHINE-wide and it
//                                says so: os64 is single-homed (one
//                                kNetIPv4Address, up to NET_MAX_DEVICES cards)
//   /sys/net/dhcp                how that address was come by — state, lease,
//                                and the conversation's counters
//   /sys/net/tcp                 the transport: the machine-wide counters,
//                                then one row per connection, the recently
//                                dead lingering briefly (the morgue) —
//                                netstat's data, and the shakedown
//                                instruments for the day this stack meets
//                                the real internet
//   /sys/net/<card>              one NIC: model/location (both optional),
//                                mac, mtu, link, whether it carries the
//                                address, and the traffic counters
//   /sys/conf                    the config search path (`path:`, and the
//                                `source:` that set it), then one line per
//                                config file that has been looked up saying
//                                which directory actually answered. The
//                                second half is the point: a ladder tells you
//                                where a file COULD come from, these lines
//                                say where it DID (conf.h, 2026-08-23)
//   /sys/clipboard               THE system clipboard, read AND write:
//                                `... > /sys/clipboard` copies, `cat` pastes.
//                                Copies accumulate and seal at close.
//                                Store and rulings: clipboard.c, CLIPBOARD.md
//
//   /sys/appearance              session appearance: generation header plus
//                                opaque payload. Readers own a snapshot;
//                                each write compares and publishes atomically.
//                                Store and rulings: appearance.c, APPEARANCE.md
//
//   /sys/decorations             prepared window decoration: generation plus
//                                content fingerprint and length on read;
//                                staged compare-and-publish commands on write.
//                                Store and contract: decorations.c, FRAME_STUDIO.md
//
// /sys/mouse carries fixed-size versioned binary device snapshots and atomic
// preference commands (os64/mouse.h). Other generated reports are text; stored
// appearance and decoration payloads have their own versioned contracts.
// The PCI values are the enumeration's saved headers —
// kPCIDeviceHeaders / kPCIDeviceFunctions / kPCIBridgeHeaders, written once
// by init_PCI before the scheduler exists and never touched again, which is
// why every PCI read here is lock-free and safe: the snapshot machinery
// copies from arrays that cannot change. The cpu values are the scheduler's
// per-core globals — shared-upper-half, readable from any core under any
// CR3, each written only by its own core (worst case one slice stale).
//
// READS ARE SIDE-EFFECT FREE; THE GUN IS BEHIND A WRITE (ruled 2026-08-11,
// with Linux's own precedent — /sys/power/state suspends on write, cpu*/online
// offlines on write). `cat` must always be safe to aim at anything under
// /sys, because the person most likely to be cat-ing around in here is
// diagnosing a machine that is already half-broken. The single exception a
// purist might count: reading cpu/<n>/time settles the accounting first
// (a rate-limited IPI round /proc/cores always did) — bookkeeping, not
// state anyone can observe changing.
//
// The deliberately-deferred structure (ruled 2026-08-08): no devices/ or
// drivers/ subdirectories, no symlinks, no per-attribute files. One readable
// file per function is the v1; the Linux-shaped tree can grow LATER if a
// customer ever demands it, and the mount router makes that growth cheap.
//
// The raw file is intentionally humble — the pretty-printer is lspci(1),
// which is Chris's to write. That division IS the original one: Martin
// Mareš's lspci started life parsing Linux's raw /proc/bus/pci files and
// making them readable. Kernel emits ugly truth; userland makes it sing.

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "driver/filesystem/sys/sysfs.h"
#include "driver/filesystem/vfs/vfs.h"
#include "driver/filesystem/vfs/synthfs.h"
#include "driver/system/pci.h"
#include "driver/system/pci_lookup.h"
#include "driver/system/x86_64.h"   // rdtsc — cpu/<n>/state stamps its own read
#include "kmalloc.h"
#include "memset.h"
#include "strings/strings.h"
#include "sprintf.h"
#include "serial_logging.h"
#include "ata.h"      // eATADeviceType — /sys/block names devices by bus
#include "memcmp.h"   // the /sys/block mounted-at GUID match
#include "scheduler.h"              // mp_inScheduler, mp_lastIretqRIP
#include "smp.h"                    // core_local_storage_t, kCPUCount
#include "smp_core.h"               // get_core_local_storage_for_core, mpAcctSettleAll
#include "memory/frame_batch.h"      // the release batches /sys/memory/shootdown counts
#include "user_copy.h"              // user_copy_counts_read — /sys/memory/usercopy
#include "user_refusal.h"           // the refusals /sys/memory/usercopy lists
#include "nmi_probe.h"              // the probe trigger behind cpu/<n>/probe
#include "driver/block/block_cache.h"   // /sys/cache — the block cache's own numbers
#include "conf.h"                       // /sys/conf — the config search path and its takers
#include "driver/net/net_device.h"      // /sys/net — kNetDevices, the registered NICs
#include "knet.h"                       // /sys/net/knet — the drainer's counters
#include "driver/net/ax210.h"
#include "driver/system/usb/xhci.h"
#include "audio/audio.h"
#include "audio/media_session.h"   // /sys/mediakeys
#include "spinlock.h"              // cmd_lock: one writer at a time in a handle's command
#include "driver/system/usb/bt_scan.h"
#include "memcpy.h"
#include "doorbell.h"                   // /sys/net/knet — every bell in the registry
#include "driver/net/ipv4.h"            // kNetIPv4Address/Gateway/Netmask
#include "gui/glass.h"                 // glass_view_count — /sys/gui's viewer count
#include "gui/plane.h"                 // gui_planes_status — /sys/gui's planes
#include "gui/window.h"                // gui_full_screen_status — /sys/gui's full screen
#include "driver/net/loopback.h"        // kNetLoopback — lo's queue in /sys/net/knet
#include "driver/net/net_wire.h"        // NET_IPV4_OCTETS — the a.b.c.d splitter
#include "driver/net/dhcp.h"            // kDhcpStats — the lease, and how it was got
#include "driver/net/tcp.h"             // /sys/net/tcp — kTcpStats + the conn list
#include "random.h"                     // /sys/random — the entropy pool's counters
#include "driver/system/acpi.h"         // /sys/acpi — the firmware's tables, as walked at boot
#include "gui/compositor.h"             // /sys/gui — kEnableGUI, seat, census
#include "gui/gui_internal.h"           // /sys/gui — kGuiLock's counts by site (gui_lock)
#include "driver/display/beam.h"        // /sys/gui — the frame clock's beam
#include "video.h"                      // kFrameBuffer — the resolution it reports
#include "CONFIG.h"
#include "logging/log.h"   // /sys/log — ring stats and sink state
#include "io.h"             // kSerialPresent
#include "appearance.h"
#include "gui/input.h"
#include "os64/mouse.h"
#include "decorations.h"
#include "os64/decoration.h"
#include "clipboard.h"      // /sys/clipboard — the snarf store behind the file
#include "console_font.h"   // /sys/console/font — the VTs' face, and its door
#include "shared_object.h"  // /sys/shlib — the loaded-shared-object registry
#include "allocator.h"      // /sys/memory — the frame table and the ledger
#include "thread_reap.h"    // /sys/memory/reap
#include "accounting.h"
#include "syscall.h"        // syscall_table — /sys/cpu/waits names a stretch's syscall
#include "wait_if.h"        // /sys/cpu/waits

extern volatile uint64_t kTicksSinceStart;   // /sys/log stamps the sink heartbeat against it
extern uint64_t  kCPUCyclesPerSecond;  // boot-calibrated: the cycles→µs exchange rate
extern volatile bool mp_acctSettleAck[MAX_CPUS];
extern bool mp_schedulerEnabled[MAX_CPUS];
extern bool      kNetPoll;              // kernel.c — the NETPOLL flashlight, for /sys/net/knet

// ── The unified PCI view ────────────────────────────────────────────────────
// init_PCI files what it finds into three arrays: kPCIDeviceHeaders
// (function 0 of each non-bridge device), kPCIDeviceFunctions (the extra
// functions of multifunction devices), and kPCIBridgeHeaders (class 0x06,
// any function — a different struct with bus-routing fields). /sys/bus/pci
// is the UNION of all three; this view is the one place that knows the
// three-array split exists, so nothing else in this file has to.

typedef struct
{
	uint8_t  bus, dev, fn;
	bool     bridge;
	uint16_t vendor, device;
	uint8_t  class, subclass, prog, revision;
	uint16_t subvendor, subdevice;             // devices only (type-0 header)
	uint8_t  irq_line, irq_pin;
	uint8_t  primary, secondary, subordinate;  // bridges only (type-1 header)
	uint32_t bar[6];                           // as enumeration read them
	uint8_t  bars;                             // six for a device, two for a bridge
} sys_pci_view_t;

extern uint64_t kKernelFileAddress;
extern uint64_t kKernelFileSize;

static int sys_pci_total(void)
{
	return (int)kPCIDeviceCount + (int)kPCIFunctionCount + (int)kPCIBridgeCount;
}

// Fill the view from flat index 0..total-1 (devices, then functions, then
// bridges — the order is an implementation detail; listing sorts by address).
static bool sys_pci_at(int idx, sys_pci_view_t *v)
{
	memset(v, 0, sizeof(*v));

	if (idx < 0)
		return false;

	if (idx < (int)kPCIDeviceCount || idx < (int)kPCIDeviceCount + (int)kPCIFunctionCount)
	{
		bool is_fn = (idx >= (int)kPCIDeviceCount);
		pci_device_t *d = is_fn ? &kPCIDeviceFunctions[idx - kPCIDeviceCount]
		                        : &kPCIDeviceHeaders[idx];
		v->bus = d->busNo;  v->dev = d->deviceNo;  v->fn = d->funcNo;
		v->bridge = false;
		v->vendor = d->vendor;      v->device = d->device;
		v->class = (uint8_t)d->class;
		v->subclass = (uint8_t)d->subClass;
		// `prog` is the field init_PCI fills; progIF is a dead twin that has
		// already eaten one probe (SUCCESSION.md failure fingerprints).
		v->prog = d->prog;
		v->revision = d->revisionID;
		v->subvendor = d->subvendor;  v->subdevice = d->subdevice;
		v->irq_line = d->interrupt_line;  v->irq_pin = d->interrupt_pin;
		v->bars = 6;
		for (int i = 0; i < 6; i++)
			v->bar[i] = d->baseAdd[i];
		return true;
	}

	idx -= (int)kPCIDeviceCount + (int)kPCIFunctionCount;
	if (idx < (int)kPCIBridgeCount)
	{
		pci_bridge_t *b = &kPCIBridgeHeaders[idx];
		v->bus = b->busNo;  v->dev = b->deviceNo;  v->fn = b->funcNo;
		v->bridge = true;
		v->vendor = b->vendor;      v->device = b->device;
		v->class = (uint8_t)b->class;
		v->subclass = (uint8_t)b->subClass;
		v->prog = b->prog;
		v->revision = b->revisionID;
		v->irq_line = b->interrupt_line;  v->irq_pin = b->interrupt_pin;
		v->primary = b->primaryBusNum;
		v->secondary = b->secondaryBusNum;
		v->subordinate = b->subordinateBusNum;
		v->bars = 2;
		for (int i = 0; i < 2; i++)
			v->bar[i] = b->baseAdd[i];
		return true;
	}
	return false;
}

// bus:dev.fn packed into one sortable integer — the directory cursor's
// currency (same stability trick as /proc's task-ID cursor: strictly
// ascending keys survive any listing order, and dedupe for free).
static uint32_t sys_pci_key(const sys_pci_view_t *v)
{
	return ((uint32_t)v->bus << 8) | ((uint32_t)v->dev << 3) | v->fn;
}

static void sys_pci_name(const sys_pci_view_t *v, char *out, size_t outlen)
{
	snprintf(out, outlen, "%02x:%02x.%x", v->bus, v->dev, v->fn);
}

// Parse "bus:dev.fn" back — strict: exactly the shape sys_pci_name prints
// (lowercase hex, ':' then '.'), because these names are OURS; anything else
// is a file that does not exist.
static bool sys_pci_parse_name(const char *s, uint32_t *key)
{
	uint32_t bus = 0, dev = 0, fn = 0;
	size_t i = 0;

	int hexdigits = 0;
	while (s[i] != '\0' && s[i] != ':')
	{
		int h;
		if (s[i] >= '0' && s[i] <= '9')      h = s[i] - '0';
		else if (s[i] >= 'a' && s[i] <= 'f') h = s[i] - 'a' + 10;
		else return false;
		bus = bus * 16 + (uint32_t)h;
		i++; hexdigits++;
	}
	if (s[i] != ':' || hexdigits == 0 || hexdigits > 2)
		return false;
	i++;

	hexdigits = 0;
	while (s[i] != '\0' && s[i] != '.')
	{
		int h;
		if (s[i] >= '0' && s[i] <= '9')      h = s[i] - '0';
		else if (s[i] >= 'a' && s[i] <= 'f') h = s[i] - 'a' + 10;
		else return false;
		dev = dev * 16 + (uint32_t)h;
		i++; hexdigits++;
	}
	if (s[i] != '.' || hexdigits == 0 || hexdigits > 2)
		return false;
	i++;

	if (s[i] < '0' || s[i] > '7' || s[i + 1] != '\0')
		return false;   // a function is one octal-range digit, then the end
	fn = (uint32_t)(s[i] - '0');

	if (bus > 0xFF || dev > 0x1F)
		return false;
	*key = (bus << 8) | (dev << 3) | fn;
	return true;
}

static bool sys_pci_find(uint32_t key, sys_pci_view_t *v)
{
	for (int i = 0; i < sys_pci_total(); i++)
		if (sys_pci_at(i, v) && sys_pci_key(v) == key)
			return true;
	return false;
}

// ── Path parsing ────────────────────────────────────────────────────────────
// Paths arrive fs-local (mount prefix stripped): "/", "/bus", "/bus/pci",
// "/bus/pci/00:1f.3", "/cpu", "/cpu/count", "/cpu/2", "/cpu/2/probe".

typedef enum
{
	SYS_NODE_INVALID = 0,
	SYS_NODE_ROOT,       // /
	SYS_NODE_BUSDIR,     // /bus
	SYS_NODE_PCIDIR,     // /bus/pci
	SYS_NODE_PCIFILE,    // /bus/pci/<bus:dev.fn>
	SYS_NODE_CPUDIR,     // /cpu
	SYS_NODE_CPUCOUNT,   // /cpu/count
	SYS_NODE_CPUWAITS,   // /cpu/waits
	SYS_NODE_CPUCORE,    // /cpu/<n>
	SYS_NODE_CPUFILE,    // /cpu/<n>/{time,state,probe}
	SYS_NODE_CACHEFILE,  // /cache — the block cache's own numbers (2026-08-16)
	SYS_NODE_LOGFILE,    // /log — the kernel log rings' own numbers (2026-08-18)
	SYS_NODE_GUIFILE,    // /gui — is there a desktop, and what does it cost
	SYS_NODE_NETDIR,     // /net — the networking view (2026-08-20)
	SYS_NODE_NETIP,      // /net/ip — the machine's address, and it is ONE
	SYS_NODE_NETDHCP,    // /net/dhcp — how that address was come by
	SYS_NODE_NETTCP,     // /net/tcp — the transport, connection by connection
	SYS_NODE_NETKNET,    // /net/knet — the drainer thread and its doorbell (DOORBELL.md)
	SYS_NODE_NETWIFI,    // /net/wifi — AX210 bring-up diagnostics
	SYS_NODE_NETCARD,    // /net/<name> — one registered NIC
	SYS_NODE_BTDIR,      // /bluetooth — on-demand discovery
	SYS_NODE_BTSCAN,     // /bluetooth/scan — status, write "scan" to request
	SYS_NODE_BTCONNECTION, // /bluetooth/connection — LE HID peer sessions
	SYS_NODE_BTDEVICES,  // /bluetooth/devices — most recent scan results
	SYS_NODE_BOOTKERNEL, // /boot-kernel — retained ELF of the running kernel
	SYS_NODE_MOUNTSFILE, // /mounts — the mount table, one line per live mount (df's data)
	SYS_NODE_BLOCKFILE,  // /block — devices and partitions, named and located (lsblk's data)
	SYS_NODE_OPENFILESFILE, // /openfiles — the open-file registry (lsof's deep half)
	SYS_NODE_MOUSE, // /mouse — per-device pointer preferences and live devices
	SYS_NODE_DECORATIONS,
	SYS_NODE_APPEARANCE, // /appearance — session appearance generation and payload
	SYS_NODE_CLIPFILE,   // /clipboard — the system clipboard (2026-08-21)
	SYS_NODE_SHLIBFILE,  // /shlib — every loaded shared object (2026-08-22)
	SYS_NODE_USBFILE,    // /usb — the xHCI controllers, the poll's gaps, the Bluetooth timeline
	SYS_NODE_AUDIOFILE,  // /audio — the sound stream, its sink and its counters
	SYS_NODE_MEDIAKEYS,  // /mediakeys — the media-key sessions; write `press <key>`
	SYS_NODE_CONFFILE,   // /conf — the config search path, and who took what (2026-08-23)
	SYS_NODE_RANDOMFILE, // /random — the entropy pool: sources, seeding, counters (RANDOM.md)
	SYS_NODE_ACPIFILE,   // /acpi — what the firmware's ACPI tables said (acpi_tables.h)
	SYS_NODE_CONSOLEDIR, // /console
	SYS_NODE_CONSOLEFONT,// /console/font — the VTs' face, readable and writable (CONSOLE_FONTS.md)
	SYS_NODE_MEMDIR,     // /memory — the physical allocator (FRAMES.md)
	SYS_NODE_MEMFRAMES,  // /memory/frames — the frame table and its lock
	SYS_NODE_MEMLEDGER,  // /memory/ledger — the small-object ledger and its lock
	SYS_NODE_MEMREAP,    // /memory/reap — ended threads' stacks (thread_reap.h)
	SYS_NODE_MEMSHOOTDOWN, // /memory/shootdown — the waited invalidation (smp_core.h)
	SYS_NODE_MEMUSERCOPY,  // /memory/usercopy — user copies recovered (user_copy.h)
} sys_node_type_t;

#define SYS_NAME_MAX 32

// The files a core directory offers, in listing order (most-read first, the
// same doctrine as /proc's file table).
static const char *kSysCpuFiles[] = { "time", "state", "probe" };
#define SYS_CPU_FILE_COUNT (sizeof(kSysCpuFiles) / sizeof(kSysCpuFiles[0]))

typedef struct
{
	sys_node_type_t type;
	uint32_t pci_key;               // PCIFILE: which function
	uint32_t cpu;                   // CPUCORE/CPUFILE: which core
	uint32_t net;                   // NETCARD: index into kNetDevices
	char     name[SYS_NAME_MAX];    // *FILE: the leaf name as given
} sys_path_t;

static void sys_parse_path(const char *path, sys_path_t *out)
{
	char comp[SYS_NAME_MAX];
	size_t pos = 0;

	memset(out, 0, sizeof(*out));
	out->type = SYS_NODE_INVALID;

	if (path == NULL)
		return;

	if (!synth_next_component(path, &pos, comp, sizeof(comp)))
	{
		out->type = SYS_NODE_ROOT;
		return;
	}

	if (strcmp(comp, "cpu") == 0)
	{
		if (!synth_next_component(path, &pos, comp, sizeof(comp)))
		{
			out->type = SYS_NODE_CPUDIR;
			return;
		}
		if (strcmp(comp, "count") == 0)
		{
			// Nothing lives inside a file.
			if (synth_next_component(path, &pos, comp, sizeof(comp)))
				return;
			out->type = SYS_NODE_CPUCOUNT;
			return;
		}
		if (strcmp(comp, "waits") == 0)
		{
			if (synth_next_component(path, &pos, comp, sizeof(comp)))
				return;
			out->type = SYS_NODE_CPUWAITS;
			return;
		}
		// A core directory is a strict decimal core number, and only for a
		// core that exists — "/cpu/9" on an 8-core machine is a name that
		// does not exist, same as a task ID /proc never issued.
		uint64_t n;
		if (!synth_parse_u64(comp, &n) || n >= kCPUCount)
			return;
		out->cpu = (uint32_t)n;
		if (!synth_next_component(path, &pos, comp, sizeof(comp)))
		{
			out->type = SYS_NODE_CPUCORE;
			return;
		}
		if (!synth_name_in(comp, kSysCpuFiles, SYS_CPU_FILE_COUNT))
			return;
		strncpy(out->name, comp, SYS_NAME_MAX - 1);
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_CPUFILE;
		return;
	}

	if (strcmp(comp, "bluetooth") == 0)
	{
		if (!synth_next_component(path, &pos, comp, sizeof(comp))) {
			out->type = SYS_NODE_BTDIR;
			return;
		}
		sys_node_type_t type = strcmp(comp, "scan") == 0 ? SYS_NODE_BTSCAN :
		    strcmp(comp, "devices") == 0 ? SYS_NODE_BTDEVICES :
		    strcmp(comp, "connection") == 0 ? SYS_NODE_BTCONNECTION : SYS_NODE_INVALID;
		if (synth_next_component(path, &pos, comp, sizeof(comp))) return;
		out->type = type;
		return;
	}

	if (strcmp(comp, "cache") == 0)
	{
		// Nothing lives inside a file.
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_CACHEFILE;
		return;
	}

	if (strcmp(comp, "log") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_LOGFILE;
		return;
	}

	if (strcmp(comp, "gui") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_GUIFILE;
		return;
	}

	if (strcmp(comp, "conf") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_CONFFILE;
		return;
	}

	if (strcmp(comp, "shlib") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_SHLIBFILE;
		return;
	}

	if (strcmp(comp, "usb") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_USBFILE;
		return;
	}

	if (strcmp(comp, "audio") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_AUDIOFILE;
		return;
	}

	if (strcmp(comp, "mediakeys") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_MEDIAKEYS;
		return;
	}

	if (strcmp(comp, "acpi") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_ACPIFILE;
		return;
	}

	if (strcmp(comp, "random") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_RANDOMFILE;
		return;
	}

	if (strcmp(comp, "boot-kernel") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_BOOTKERNEL;
		return;
	}

	if (strcmp(comp, "mounts") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_MOUNTSFILE;
		return;
	}

	if (strcmp(comp, "openfiles") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_OPENFILESFILE;
		return;
	}

	if (strcmp(comp, "block") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_BLOCKFILE;
		return;
	}

	if (strcmp(comp, "mouse") == 0) {
		if (synth_next_component(path, &pos, comp, sizeof(comp))) return;
		out->type = SYS_NODE_MOUSE; return;
	}

	if (strcmp(comp, "decorations") == 0) {
		if (synth_next_component(path, &pos, comp, sizeof(comp))) return;
		out->type = SYS_NODE_DECORATIONS;
		return;
	}

	if (strcmp(comp, "appearance") == 0)
	{
		if (synth_next_component(path, &pos, comp, sizeof(comp))) return;
		out->type = SYS_NODE_APPEARANCE;
		return;
	}

	if (strcmp(comp, "clipboard") == 0)
	{
		// A file, and a file it stays: history, when it comes, arrives BESIDE
		// this name and never inside it (CLIPBOARD.md). Consumers must never
		// find a directory where a file used to be.
		if (synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_CLIPFILE;
		return;
	}

	if (strcmp(comp, "memory") == 0)
	{
		if (!synth_next_component(path, &pos, comp, sizeof(comp)))
		{
			out->type = SYS_NODE_MEMDIR;
			return;
		}
		sys_node_type_t type = strcmp(comp, "frames") == 0    ? SYS_NODE_MEMFRAMES
		                     : strcmp(comp, "ledger") == 0    ? SYS_NODE_MEMLEDGER
		                     : strcmp(comp, "reap") == 0      ? SYS_NODE_MEMREAP
		                     : strcmp(comp, "shootdown") == 0 ? SYS_NODE_MEMSHOOTDOWN
		                     : strcmp(comp, "usercopy") == 0  ? SYS_NODE_MEMUSERCOPY
		                                                      : SYS_NODE_MEMDIR;
		if (type == SYS_NODE_MEMDIR || synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = type;
		return;
	}

	if (strcmp(comp, "console") == 0)
	{
		if (!synth_next_component(path, &pos, comp, sizeof(comp)))
		{
			out->type = SYS_NODE_CONSOLEDIR;
			return;
		}
		if (strcmp(comp, "font") != 0 || synth_next_component(path, &pos, comp, sizeof(comp)))
			return;
		out->type = SYS_NODE_CONSOLEFONT;
		return;
	}

	if (strcmp(comp, "net") == 0)
	{
		if (!synth_next_component(path, &pos, comp, sizeof(comp)))
		{
			out->type = SYS_NODE_NETDIR;
			return;
		}
		bool is_ip   = (strcmp(comp, "ip") == 0);
		bool is_dhcp = (strcmp(comp, "dhcp") == 0);
		bool is_tcp  = (strcmp(comp, "tcp") == 0);
		bool is_knet = (strcmp(comp, "knet") == 0);
		bool is_wifi = (strcmp(comp, "wifi") == 0);
		if (is_ip || is_dhcp || is_tcp || is_knet || is_wifi)
		{
			// Decide BEFORE the lookahead: synth_next_component writes into
			// `comp`, so testing it afterwards would be reading the wrong
			// component (or a leftover one).
			if (synth_next_component(path, &pos, comp, sizeof(comp)))
				return;   // nothing lives inside a file
			out->type = is_ip ? SYS_NODE_NETIP
			          : is_dhcp ? SYS_NODE_NETDHCP
			          : is_knet ? SYS_NODE_NETKNET
			          : is_wifi ? SYS_NODE_NETWIFI : SYS_NODE_NETTCP;
			return;
		}
		// A card is addressed by the name the DRIVER registered ("r81250"),
		// not by an index — the index is an implementation detail of
		// kNetDevices and would renumber if probe order ever changed. Only a
		// name that is actually registered exists, same rule as /cpu/<n>.
		for (uint32_t i = 0; i < NET_MAX_DEVICES; i++)
		{
			if (kNetDevices[i] == NULL || strcmp(kNetDevices[i]->name, comp) != 0)
				continue;
			if (synth_next_component(path, &pos, comp, sizeof(comp)))
				return;
			out->net  = i;
			out->type = SYS_NODE_NETCARD;
			return;
		}
		return;
	}

	if (strcmp(comp, "bus") != 0)
		return;

	if (!synth_next_component(path, &pos, comp, sizeof(comp)))
	{
		out->type = SYS_NODE_BUSDIR;
		return;
	}
	if (strcmp(comp, "pci") != 0)
		return;

	if (!synth_next_component(path, &pos, comp, sizeof(comp)))
	{
		out->type = SYS_NODE_PCIDIR;
		return;
	}
	if (!sys_pci_parse_name(comp, &out->pci_key))
		return;
	strncpy(out->name, comp, SYS_NAME_MAX - 1);
	// Nothing lives inside a file.
	if (synth_next_component(path, &pos, comp, sizeof(comp)))
		return;
	out->type = SYS_NODE_PCIFILE;
}

// ── The file generator ──────────────────────────────────────────────────────
// "key: value", one fact per line — the seam lspci(1) will parse. The hex
// IDs are the ground truth (they answer "what IS this NIC" even when the
// pci.ids module doesn't know it by name); the names are the courtesy.

static void sys_gen_pci_device(synth_text_t *t, const sys_pci_view_t *v)
{
	char name[SYS_NAME_MAX];
	sys_pci_name(v, name, sizeof(name));

	synth_text_addf(t, "address: %s\n", name);
	synth_text_addf(t, "type: %s\n", v->bridge ? "bridge" : "device");
	synth_text_addf(t, "vendor: 0x%04x\n", v->vendor);
	synth_text_addf(t, "device: 0x%04x\n", v->device);
	synth_text_addf(t, "class: 0x%02x\n", v->class);
	synth_text_addf(t, "subclass: 0x%02x\n", v->subclass);
	synth_text_addf(t, "progif: 0x%02x\n", v->prog);
	// The silicon stepping — unfilled (and therefore unreported) until the
	// enumeration learned to save it, the day the inherited bugs got paid.
	synth_text_addf(t, "revision: 0x%02x\n", v->revision);
	if (!v->bridge)
	{
		synth_text_addf(t, "subsystem_vendor: 0x%04x\n", v->subvendor);
		synth_text_addf(t, "subsystem_device: 0x%04x\n", v->subdevice);
	}
	else
	{
		// The routing triplet is what makes a bridge a bridge: it forwards
		// config cycles for buses secondary..subordinate.
		synth_text_addf(t, "primary_bus: 0x%02x\n", v->primary);
		synth_text_addf(t, "secondary_bus: 0x%02x\n", v->secondary);
		synth_text_addf(t, "subordinate_bus: 0x%02x\n", v->subordinate);
	}
	// The legacy interrupt pair straight from the header: pin 0 means "no
	// INTx", line is whatever firmware routed (255 = none/unknown).
	synth_text_addf(t, "irq_line: %u\n", v->irq_line);
	synth_text_addf(t, "irq_pin: %u\n", v->irq_pin);
	// The base address registers as enumeration read them: where each window
	// is, never how big. Its size is learned by writing ones to the register
	// and reading back, and nothing here writes to a device. A register that
	// reads zero is not listed (absent and unassigned look the same without
	// that write). A 64-bit window takes two registers and is listed under
	// the first.
	for (int i = 0; i < v->bars; i++)
	{
		uint32_t raw = v->bar[i];
		if (raw == 0)
			continue;
		if (raw & 1)
		{
			synth_text_addf(t, "bar%d: io 0x%x\n", i, raw & ~3u);
			continue;
		}
		bool wide = ((raw >> 1) & 3) == 2 && i + 1 < v->bars;
		uint64_t base = raw & ~0xFull;
		if (wide)
			base |= (uint64_t)v->bar[i + 1] << 32;
		synth_text_addf(t, "bar%d: memory %s%s 0x%lx\n", i,
		                wide ? "64-bit" : ((raw >> 1) & 3) == 1 ? "below-1M" : "32-bit",
		                (raw & 8) ? " prefetchable" : "", base);
		if (wide)
			i++;
	}
	// The capability list as enumeration read it: `name@offset` for each
	// entry in list order, the id in hex where it has no name, "none" for a
	// function without a list. It is what says whether a device can be
	// given MSI or MSI-X before a driver is written for it.
	const pci_caps_t *caps = pci_caps_of(v->bus, v->dev, v->fn);
	if (caps)
	{
		synth_text_addf(t, "capabilities:");
		for (uint8_t i = 0; i < caps->count; i++)
		{
			const char *cap = pci_cap_name(caps->entry[i].id);
			if (cap)
				synth_text_addf(t, " %s@%02x", cap, caps->entry[i].offset);
			else
				synth_text_addf(t, " 0x%02x@%02x", caps->entry[i].id, caps->entry[i].offset);
		}
		if (caps->count == 0 && !caps->damaged)
			synth_text_addf(t, " none");
		// The list pointed into the header or back on itself; what is
		// printed before this word is what was read before it did.
		if (caps->damaged)
			synth_text_addf(t, " damaged");
		synth_text_addf(t, "\n");
		// What the device CAN ask for, not what a driver has enabled.
		if (caps->has_msi)
			synth_text_addf(t, "msi: vectors=%u address=%s masking=%s\n", caps->msi_vectors,
			                caps->msi_64bit ? "64" : "32", caps->msi_masking ? "yes" : "no");
		if (caps->has_msix)
			synth_text_addf(t, "msix: vectors=%u\n", caps->msix_vectors);
	}
	// Names last: the parseable facts above never move when a name is long,
	// absent, or grows a comma.
	synth_text_addf(t, "vendor_name: %s\n", pci_get_vendor_by_id(v->vendor));
	synth_text_addf(t, "device_name: %s\n",
	                pci_get_device_by_vendor_device_id(v->vendor, v->device));
}

// ── The cpu generators ──────────────────────────────────────────────────────
// <n> is a CPU number (cpu_roster.h), dense 0..kCPUCount-1 — what every
// per-CPU table in the kernel is indexed by. The APIC ID is a fact ABOUT a
// CPU, and the state file says it.

// TSC cycles → microseconds, at the read boundary. Raw cycles never leave
// the kernel (the ABI speaks TIME — same doctrine as sleep's milliseconds):
// userland gets µs, and the TSC rate stays a kernel implementation detail.
static uint64_t sys_cycles_to_us(uint64_t cycles)
{
	uint64_t per_us = kCPUCyclesPerSecond / 1000000;
	return per_us ? cycles / per_us : 0;
}

static void sys_gen_cpu_count(synth_text_t *t)
{
	// Bare number, newline — the filename already says what it counts, and
	// a script wants the value, not a parse (Linux's cpu*/online files set
	// the precedent).
	synth_text_addf(t, "%u\n", (unsigned)kCPUCount);
}

// /sys/cpu/waits — a syscall's stretches between its waits and its end, and
// kernel threads that entered a wait with interrupts off (wait_if.h). Under
// B a stretch runs with interrupts off; under WAITSTI the same stretch is
// timed with them on, and the first line says which.
static const char *sys_syscall_name(int64_t n)
{
	if (n < 0 || n >= MAX_SYSCALLS || syscall_table[n].name == NULL)
		return "none";
	return syscall_table[n].name;
}

static void sys_gen_cpu_waits(synth_text_t *t)
{
	wait_if_counts_t c;
	wait_if_read(&c);
	synth_text_addf(t, "waits return with interrupts %s\n",
	                c.waitsti ? "ON (WAITSTI): stretches below ran with them on"
	                          : "as entered: a syscall's stretches below ran with them off");
	synth_text_addf(t, "stretches after a wait: %lu, %lu of 1 ms or more; longest since boot %lu us "
	                "(syscall %s); since last read %lu us (syscall %s)\n",
	                c.stretches, c.long_stretches, c.boot.us, sys_syscall_name(c.boot.syscall),
	                c.since.us, sys_syscall_name(c.since.syscall));
	synth_text_addf(t, "kernel threads entering a wait with interrupts off: %lu\n", c.kernel_off);
}

// /sys/cache — the block cache confesses its size and its effectiveness
// (2026-08-16, born of a morning where 36MB of post-soak "missing" memory had
// to be INFERRED to be cache warm-up; a file beats an inference). Same
// doctrine as os64/memory.h: the interesting ratios are pre-computed, so
// nobody does column arithmetic on a report.
// /sys/log — what the kernel log rings are doing right now.
//
// The customer arrived before the file did (2026-08-18): the rings learned to
// overwrite their oldest entries instead of panicking, and a loss you cannot
// COUNT is a loss you cannot argue about. Then a debugging session spent an
// hour on "is something stuck in the buffers?" that this file answers in one
// `cat` — head, tail, and lost per core, plus whether anyone is draining them.
//
// READS ARE SIDE-EFFECT FREE (the /sys ruling): every value below is a plain
// load of a word another core owns. Worst case a head/tail pair is one entry
// stale, which is the honest amount of stale for a number describing a moving
// ring — and far better than taking the drain lock to read statistics, which
// would let `cat` stall a producer.
static void sys_gen_log(synth_text_t *t)
{
	// WHO IS DRAINING — the question every other number depends on.
	if (kLogSinkClaimed)
		synth_text_addf(t, "sink: userland (last read at tick %lu, now %lu)\n",
		                (uint64_t)kLogSinkLastRead, (uint64_t)kTicksSinceStart);
	else if (!kSerialPresent)
		synth_text_addf(t, "sink: NONE — no serial port, log RETAINED in memory\n");
	else
		synth_text_addf(t, "sink: kernel drainer -> serial\n");

	synth_text_addf(t, "serial: %s\n", kSerialPresent ? "present" : "absent");
	synth_text_addf(t, "format: %s\n", kLogFormat);
	synth_text_addf(t, "ticks_per_second: %d\n", TICKS_PER_SECOND);

	uint64_t used_total = 0, cap_total = 0, lost_total = 0;
	for (uint32_t c = 0; c < kCPUCount; c++)
	{
		log_buffer_t *b = &core_log_buffers[c];
		if (b->capacity == 0)
			continue;
		size_t head = b->head, tail = b->tail;   // one load each, in this order
		uint64_t used = (head >= tail) ? (head - tail)
		                               : (b->capacity - tail + head);
		used_total += used;
		cap_total  += b->capacity;
		lost_total += b->lost;
		synth_text_addf(t, "core.%d: used %lu of %lu (%lu%%), lost %lu\n",
		                c, used, (uint64_t)b->capacity,
		                b->capacity ? (used * 100) / b->capacity : 0,
		                b->lost);
	}
	synth_text_addf(t, "total: used %lu of %lu entries, lost %lu\n",
	                used_total, cap_total, lost_total);
	// The line that turns "hours and hours?" into a number: entries times the
	// per-entry size is the real memory this subsystem is holding.
	synth_text_addf(t, "bytes: %lu of %lu\n",
	                used_total * (uint64_t)sizeof(log_entry_t),
	                cap_total * (uint64_t)sizeof(log_entry_t));
	if (lost_total > 0)
		synth_text_addf(t, "NOTE: %lu entries were overwritten before anything "
		                   "could drain them\n", lost_total);
}

static void sys_gen_cache(synth_text_t *t)
{
	block_cache_stats_t s;
	block_cache_get_stats(&s);

	synth_text_addf(t, "state: %s\n",
	                kBlockCacheDisabled ? "disabled" : "enabled");

	// WHAT the cache fronts, named — NVMe/SATA only, RAMDisk deliberately
	// skipped (the 8/6 ruling: caching RAM in RAM is rent paid on a thing
	// you own). This line exists because of the day frozen stats sent a
	// perfectly healthy RAMDisk boot on a bug hunt (2026-08-16): a watch
	// loop loading executables off an uncached root leaves no tracks in the
	// numbers below, and the file itself should say why.
	if (block_cache_device_count() == 0)
		synth_text_addf(t, "devices: none (nothing cacheable found)\n");
	for (int i = 0; i < block_cache_device_count(); i++)
		synth_text_addf(t, "device.%d: %s\n", i, block_cache_device_model(i));

	synth_text_addf(t, "bytes: %lu\n", s.bytes_cached);
	synth_text_addf(t, "capacity: %lu\n",
	                (uint64_t)kBlockCacheCapMB * 1024u * 1024u);
	synth_text_addf(t, "hits: %lu\n", s.hits);
	synth_text_addf(t, "misses: %lu\n", s.misses);
	if (s.hits + s.misses > 0)
		synth_text_addf(t, "hit_pct: %lu\n",
		                (s.hits * 100) / (s.hits + s.misses));
	else
		synth_text_addf(t, "hit_pct: 0\n");
	synth_text_addf(t, "fills: %lu\n", s.fills);
	synth_text_addf(t, "evictions: %lu\n", s.evictions);
	synth_text_addf(t, "updates: %lu\n", s.updates);
	synth_text_addf(t, "bypass_edge: %lu\n", s.bypass_edge);
	synth_text_addf(t, "discarded_races: %lu\n", s.discarded_races);
}

// ── /sys/random (RANDOM.md) ─────────────────────────────────────────────
// The pool's own account of itself: what the CPU offers, what seeded the
// pool and by which door, and the counters behind every claim. Rendered
// from kRandomStats without the pool's lock — the timing counters are
// bumped from interrupt context and a torn read of a counter is a
// counter off by one, which is what a snapshot is.
static void sys_gen_random(synth_text_t *t)
{
	const random_stats_t *r = &kRandomStats;
	synth_text_addf(t, "seeded: %s\n", r->seeded ? "yes" : "no");
	synth_text_addf(t, "seeded_by: %s\n", r->seeded ? r->seeded_by : "-");
	synth_text_addf(t, "rdrand: %s\n", !r->cpuid_rdrand ? "absent" : r->rdrand_trusted ? "ok" : "failed");
	synth_text_addf(t, "rdseed: %s\n", !r->cpuid_rdseed ? "absent" : r->rdseed_trusted ? "ok" : "failed");
	synth_text_addf(t, "hw_words: %lu\n", r->hw_words);
	synth_text_addf(t, "hw_retries: %lu\n", r->hw_retries);
	synth_text_addf(t, "hw_exhausted: %lu\n", r->hw_exhausted);
	synth_text_addf(t, "jitter_samples: %lu\n", r->jitter_samples);
	synth_text_addf(t, "timing_tick: %lu\n", r->timing_events[RANDOM_SOURCE_TICK]);
	synth_text_addf(t, "timing_nic: %lu\n", r->timing_events[RANDOM_SOURCE_NIC]);
	synth_text_addf(t, "timing_drain: %lu\n", r->timing_events[RANDOM_SOURCE_DRAIN]);
	synth_text_addf(t, "timing_rejected: %lu\n", r->timing_rejected);
	synth_text_addf(t, "folds: %lu\n", r->folds);
	synth_text_addf(t, "reseeds: %lu\n", r->reseeds);
	synth_text_addf(t, "bytes_served: %lu\n", r->bytes_served);
	synth_text_addf(t, "mixes: %lu\n", r->mixes);
	synth_text_addf(t, "reads_refused: %lu\n", r->reads_refused);
}

// ── /sys/acpi (acpi_tables.h) ───────────────────────────────────────────
// What the firmware's ACPI tables said, used or not — rendered from the
// record acpi_init wrote once at boot, so no lock and no firmware memory:
// the tables themselves were unmapped when the walk ended. One fact per
// line; a list repeats its key. The OEM fields and signatures are DATA,
// escaped like every other column that came off somebody's hardware.

static void sys_acpi_flags(synth_text_t *t, const char *key, uint32_t value,
                           const char *(*name)(unsigned bit))
{
	synth_text_addf(t, "%s: 0x%08x", key, value);
	for (unsigned bit = 0; bit < 32; bit++)
	{
		if (!(value & (1u << bit)))
			continue;
		const char *n = name(bit);
		if (n != NULL)
			synth_text_addf(t, " %s", n);
		else
			synth_text_addf(t, " bit%u", bit);
	}
	synth_text_addf(t, "\n");
}

static void sys_acpi_gas(synth_text_t *t, const char *key, const acpi_gas_t *g, const char *tail)
{
	if (g->address == 0)
	{
		synth_text_addf(t, "%s: none\n", key);
		return;
	}
	const char *space = g->space == ACPI_SPACE_IO ? "io" :
	                    g->space == ACPI_SPACE_MEMORY ? "memory" :
	                    g->space == ACPI_SPACE_PCI ? "pci" : "other";
	synth_text_addf(t, "%s: %s 0x%lx%s\n", key, space, g->address, tail);
}

// MPS INTI flags: polarity in bits 0-1, trigger in bits 2-3; 0 = "conforms
// to the bus", which for ISA is active-high, edge.
static const char *sys_acpi_polarity(uint16_t flags)
{
	static const char *const names[] = { "bus", "high", "reserved", "low" };
	return names[flags & 3];
}

static const char *sys_acpi_trigger(uint16_t flags)
{
	static const char *const names[] = { "bus", "edge", "reserved", "level" };
	return names[(flags >> 2) & 3];
}

static void sys_gen_acpi(synth_text_t *t)
{
	const acpi_info_t *a = acpi_info();
	const acpi_used_t *used = acpi_used();
	char e1[4 * 8 + 1], e2[4 * 8 + 1], e3[4 * 8 + 1];

	synth_text_escape(a->rsdp_oem_id, e1, sizeof(e1));
	synth_text_addf(t, "rsdp: 0x%016lx revision %u oem %s\n", a->rsdp_phys, a->rsdp_revision,
	                e1[0] ? e1 : "-");
	if (a->root_signature[0])
		synth_text_addf(t, "root: %s 0x%016lx entries %u\n", a->root_signature, a->root_phys, a->root_entries);
	else
		synth_text_addf(t, "root: none\n");

	for (uint32_t i = 0; i < a->table_count; i++)
	{
		const acpi_table_t *x = &a->tables[i];
		synth_text_escape(x->signature, e1, sizeof(e1));
		synth_text_escape(x->oem_id, e2, sizeof(e2));
		synth_text_escape(x->oem_table_id, e3, sizeof(e3));
		synth_text_addf(t, "table: %s 0x%016lx length %u revision %u oem %s %s checksum %s%s\n",
		                e1, x->phys, x->length, x->revision, e2[0] ? e2 : "-", e3[0] ? e3 : "-",
		                x->checksum_ok ? "ok" : "BAD", x->via_fadt ? " via-fadt" : "");
	}

	const acpi_fadt_info_t *f = &a->fadt;
	if (!f->present)
		synth_text_addf(t, "fadt: none\n");
	else
	{
		synth_text_addf(t, "fadt: revision %u.%u profile %s sci_irq %u\n",
		                f->revision, f->minor_version, acpi_profile_name(f->pm_profile), f->sci_interrupt);
		synth_text_addf(t, "acpi_mode: smi_command 0x%x enable 0x%02x\n", f->smi_command, f->acpi_enable);
		synth_text_addf(t, "pm1: event 0x%x/0x%x control 0x%x/0x%x\n",
		                f->pm1a_event, f->pm1b_event, f->pm1a_control, f->pm1b_control);
		synth_text_addf(t, "gpe: 0x%x/%u 0x%x/%u\n", f->gpe0, f->gpe0_length, f->gpe1, f->gpe1_length);
		if (f->pm_timer)
			synth_text_addf(t, "pm_timer: 0x%x %s\n", f->pm_timer, f->pm_timer_32bit ? "32-bit" : "24-bit");
		else
			synth_text_addf(t, "pm_timer: none\n");
		if (f->century)
			synth_text_addf(t, "rtc_century: cmos 0x%02x\n", f->century);
		else
			synth_text_addf(t, "rtc_century: none\n");
		sys_acpi_flags(t, "boot_arch", f->boot_arch, acpi_boot_arch_flag_name);
		sys_acpi_flags(t, "fadt_flags", f->flags, acpi_fadt_flag_name);
		char tail[40];
		sprintf(tail, " value 0x%02x%s", f->reset_value,
		        (f->flags & ACPI_FADT_RESET_REG_SUP) ? "" : " (not supported)");
		sys_acpi_gas(t, "reset", &f->reset_register, tail);
		sys_acpi_gas(t, "sleep_control", &f->sleep_control, "");
		if (f->hypervisor_vendor)
			synth_text_addf(t, "hypervisor: 0x%016lx\n", f->hypervisor_vendor);
	}

	const acpi_madt_info_t *m = &a->madt;
	if (!m->present)
		synth_text_addf(t, "madt: none\n");
	else
	{
		synth_text_addf(t, "madt: lapic 0x%lx flags 0x%x%s\n", m->lapic_address, m->flags,
		                (m->flags & 1) ? " pcat-compat" : "");
		synth_text_addf(t, "cpus: listed %u enabled %u online_capable %u x2apic %u\n",
		                m->cpus, m->cpus_enabled, m->cpus_online_capable, m->x2apic_cpus);
		for (uint32_t i = 0; i < m->ioapic_count; i++)
			synth_text_addf(t, "ioapic: id %u 0x%08x gsi_base %u%s\n", m->ioapics[i].id,
			                m->ioapics[i].address, m->ioapics[i].gsi_base,
			                used->ioapic == (int)i ? " used" : "");
		for (uint32_t i = 0; i < m->override_count; i++)
		{
			const acpi_override_t *o = &m->overrides[i];
			synth_text_addf(t, "override: bus %u irq %u gsi %u polarity %s trigger %s\n",
			                o->bus, o->source, o->gsi, sys_acpi_polarity(o->flags), sys_acpi_trigger(o->flags));
		}
		for (uint32_t i = 0; i < m->lapic_nmi_count; i++)
		{
			const acpi_lapic_nmi_t *n = &m->lapic_nmis[i];
			if (n->uid == 0xFFFFFFFFu)
				synth_text_addf(t, "lapic_nmi: cpu all lint %u polarity %s trigger %s\n",
				                n->lint, sys_acpi_polarity(n->flags), sys_acpi_trigger(n->flags));
			else
				synth_text_addf(t, "lapic_nmi: cpu %u lint %u polarity %s trigger %s\n",
				                n->uid, n->lint, sys_acpi_polarity(n->flags), sys_acpi_trigger(n->flags));
		}
		synth_text_addf(t, "madt_other: nmi_sources %u unknown_entries %u\n", m->nmi_sources, m->unknown_entries);
	}

	if (a->mcfg_count == 0)
		synth_text_addf(t, "mcfg: none\n");
	for (uint32_t i = 0; i < a->mcfg_count; i++)
		synth_text_addf(t, "mcfg: segment %u buses %u-%u 0x%016lx%s\n", a->mcfg[i].segment,
		                a->mcfg[i].start_bus, a->mcfg[i].end_bus, a->mcfg[i].base,
		                used->mcfg == (int)i ? " used" : "");

	const acpi_hpet_info_t *h = &a->hpet;
	if (h->present)
		synth_text_addf(t, "hpet: %s 0x%lx number %u comparators %u counter %s%s vendor 0x%04x min_tick %u\n",
		                h->space == ACPI_SPACE_MEMORY ? "memory" : "other", h->address, h->number,
		                h->comparators, h->counter_64bit ? "64-bit" : "32-bit",
		                h->legacy_replacement ? " legacy-replacement" : "", h->vendor, h->min_tick);
	else
		synth_text_addf(t, "hpet: none\n");

	const acpi_bgrt_info_t *b = &a->bgrt;
	if (b->present)
		synth_text_addf(t, "boot_logo: 0x%016lx type %s at %u,%u%s\n", b->image_address,
		                b->image_type == 0 ? "bmp" : "other", b->offset_x, b->offset_y,
		                (b->status & 1) ? " displayed" : "");
	else
		synth_text_addf(t, "boot_logo: none\n");

	if (a->s5.present)
		synth_text_addf(t, "s5: slp_typ_a %u slp_typ_b %u\n", a->s5.slp_typ_a, a->s5.slp_typ_b);
	else
		synth_text_addf(t, "s5: none\n");

	synth_text_addf(t, "problems: %u\n", a->problem_count);
	uint32_t kept = a->problem_count < ACPI_MAX_PROBLEMS ? a->problem_count : ACPI_MAX_PROBLEMS;
	for (uint32_t i = 0; i < kept; i++)
	{
		const acpi_problem_t *p = &a->problems[i];
		synth_text_escape(p->signature, e1, sizeof(e1));
		synth_text_addf(t, "problem: %s 0x%016lx value 0x%lx %s\n", e1[0] ? e1 : "-",
		                p->phys, p->value, acpi_problem_name(p->code));
	}
}

// ── /sys/memory ─────────────────────────────────────────────────────────────

static void sys_gen_memory_lock(synth_text_t *t, const char *name, const allocator_lock_stats_t *l)
{
	synth_text_addf(t, "%s lock: %lu acquisitions, %lu waited, %lu us waiting in all\n",
	                name, l->acquires, l->contended, sys_cycles_to_us(l->wait_cycles));
	synth_text_addf(t, "  worst wait %lu us, worst hold %lu us since boot\n",
	                sys_cycles_to_us(l->max_wait_cycles), sys_cycles_to_us(l->max_hold_cycles));
	synth_text_addf(t, "  worst wait %lu us, worst hold %lu us since this file was last read\n",
	                sys_cycles_to_us(l->window_max_wait_cycles), sys_cycles_to_us(l->window_max_hold_cycles));
}

static void sys_gen_memory_frames(synth_text_t *t)
{
	allocator_stats_t s;
	allocator_stats(&s, ALLOCATOR_WINDOW_FRAMES);
	// THE BOOKS FIRST: everything else is detail on them.
	uint64_t accounted = s.free_bytes + s.used_bytes;
	if (accounted == s.usable_bytes)
		synth_text_addf(t, "books: usable %lu = free %lu + used %lu (held %lu): balanced\n",
		                s.usable_bytes, s.free_bytes, s.used_bytes, s.held_bytes);
	else
		synth_text_addf(t, "books: usable %lu != free %lu + used %lu (held %lu): DRIFT of %ld bytes\n",
		                s.usable_bytes, s.free_bytes, s.used_bytes, s.held_bytes,
		                (int64_t)(accounted - s.usable_bytes));
	synth_text_addf(t, "frames: %lu usable = %lu free + %lu in runs + %lu lent to the ledger\n",
	                s.frames_usable, s.frames_free, s.frames_run, s.frames_ledger);
	synth_text_addf(t, "free runs: %lu, longest %lu frames (%lu MiB)\n",
	                s.free_runs, s.largest_free_frames, s.largest_free_frames * PAGE_SIZE >> 20);
	synth_text_addf(t, "allocations: %lu, refused %lu; fallback walks %lu over %lu runs\n",
	                s.allocs, s.refusals, s.fallback_walks, s.fallback_examined);
	synth_text_addf(t, "runs by length    live      free\n");
	for (unsigned b = 0; b < FRAMES_SIZE_BUCKETS; b++)
	{
		char range[24];
		if (b + 1 < FRAMES_SIZE_BUCKETS && frames_bucket_low(b + 1) == frames_bucket_low(b) + 1)
			snprintf(range, sizeof(range), "%lu", frames_bucket_low(b));
		else if (b + 1 < FRAMES_SIZE_BUCKETS)
			snprintf(range, sizeof(range), "%lu-%lu", frames_bucket_low(b), frames_bucket_low(b + 1) - 1);
		else
			snprintf(range, sizeof(range), "%lu+", frames_bucket_low(b));
		synth_text_addf(t, "  %-12s %9lu %9lu\n", range, s.live_runs_sized[b], s.free_runs_sized[b]);
	}
	sys_gen_memory_lock(t, "frame", &s.frame_lock);
}

// /sys/memory/reap — ended threads' stacks waiting for kworker, and what the
// reap has given back (thread_reap.h). The window starts again at each read.
static void sys_gen_memory_reap(synth_text_t *t)
{
	thread_reap_counts_t c;
	thread_reap_read(&c);
	synth_text_addf(t, "pending: %u now, %u most, %u most since last read\n", c.queued, c.queued_most,
	                c.window_queued_most);
	synth_text_addf(t, "handed: %lu, %lu since last read\n", c.handed, c.window_handed);
	synth_text_addf(t, "released: %lu by kworker, %lu by burial, %lu since last read\n", c.by_kworker,
	                c.by_burial, c.window_released);
	synth_text_addf(t, "kworker rounds: %lu (one waited invalidation each, for every stack it released)\n", c.rounds);
	synth_text_addf(t, "given back: %lu bytes of stack, %lu I/O scratch blocks\n", c.frame_bytes, c.scratches);
	synth_text_addf(t, "thread makers parked for the backlog (over %u): %lu, %lu proceeded after %u ms, longest %lu us\n",
	                THREAD_REAP_BACKLOG, c.creator_parks, c.creator_proceeded, THREAD_REAP_PARK_MOST_US / 1000,
	                c.creator_park_most_us);
	synth_text_addf(t, "refused: %lu (a node handed or claimed in the wrong state)\n", c.refused);
}

// /sys/memory/usercopy — user copies that faulted on a page the handler
// could not give them (a sibling took it away between the check and the
// copy, or it could not be read in), each answered "not copied" instead of
// a panic (user_copy.h; USER_COPY.md). None is the expected number outside a
// program racing its own memory, as /tests/copyrace does on purpose.
// Then the check's task read two ways and the times they differed
// (user_copy.h's tripwire), then the CHECK'S REFUSALS: their counts, and the last ones kept, most
// recent first, each with the test that failed and the walk it read
// (user_refusal.h has the line). A refusal is a program handing the kernel
// an address it cannot use, or the check misjudging one; the walk and the
// second walk say which.
static void sys_gen_memory_usercopy(synth_text_t *t)
{
	user_copy_counts_t c;
	user_copy_counts_read(&c);
	synth_text_addf(t, "recovered: %lu, %lu since last read\n", c.total, c.since_read);
	if (c.total != 0)
		synth_text_addf(t, "last: task %lu, at 0x%016lx\n", c.last_task, c.last_cr2);
	// The check's task read two ways, and the times they differed: a thread
	// moved between CPUs mid-read (user_copy.h's tripwire). None expected.
	synth_text_addf(t, "moved mid-check: %lu, %lu since last read\n", c.moved, c.moved_since_read);
	if (c.moved != 0)
		synth_text_addf(t, "last moved: task %lu read through CPU %lu's storage (running thread %lu), call %ld\n",
		                c.moved_task, c.moved_other_cpu, c.moved_other_thread, c.moved_syscall);
	// The copy of the ring is the read's own: two readers may render at once.
	user_refusal_t *kept = kmalloc(USER_REFUSAL_KEEP * sizeof(*kept));
	uint64_t total, since_read, dropped;
	size_t n = user_copy_refusals_read(kept, kept != NULL ? USER_REFUSAL_KEEP : 0, &total, &since_read, &dropped);
	synth_text_addf(t, "refused: %lu, %lu since last read, %lu not kept (their slot was being written)\n", total,
	                since_read, dropped);
	for (size_t i = 0; i < n; i++)
	{
		char name[USER_REFUSAL_NAME + 1], escaped[4 * USER_REFUSAL_NAME + 1], line[USER_REFUSAL_LINE_MAX];
		memcpy(name, kept[i].name, USER_REFUSAL_NAME);
		name[USER_REFUSAL_NAME] = '\0';
		synth_text_escape(name, escaped, sizeof(escaped));
		user_refusal_format(&kept[i], escaped[0] != '\0' ? escaped : "-", line, sizeof(line));
		synth_text_addf(t, "%s", line);
	}
	kfree(kept);
}

// /sys/memory/shootdown — the waited invalidation's rounds (smp_core.h).
static void sys_gen_memory_shootdown(synth_text_t *t)
{
	shootdown_counts_t c;
	tlb_shootdown_read(&c);
	synth_text_addf(t, "rounds: %lu, %lu since last read\n", c.rounds, c.window_rounds);
	synth_text_addf(t, "late (over %u ms): %lu, %lu since last read\n", SHOOTDOWN_LATE_US / 1000, c.late,
	                c.window_late);
	// The CPU that answered the longest round last: a CPU long with
	// interrupts off holds a round, in a syscall (which runs with them off)
	// or in a scheduler pass, whose interrupt also keeps the flush's out
	// until its end of interrupt (same priority class). The thread and task
	// are what that CPU was running when the flush got in.
	synth_text_addf(t, "longest wait: %lu us (CPU %u answered last, from thread %lu of task %lu), "
	                "%lu us since last read (CPU %u, thread %lu of task %lu)\n",
	                c.wait_most_us, c.wait_most_cpu, c.wait_most_thread, c.wait_most_task,
	                c.window_wait_most_us, c.window_wait_most_cpu, c.window_wait_most_thread,
	                c.window_wait_most_task);
	// The unwaited side: a region released a batch of frames at a time
	// (frame_batch.h), one broadcast a batch and one to close the region.
	frame_batch_counts_t b;
	frame_batch_read(&kFrameBatchBooks, &b);
	synth_text_addf(t, "release batches: %lu broadcasts, %lu frames in %lu batches, largest %lu\n",
	                b.broadcasts, b.frames, b.batches, b.most);
	synth_text_addf(t, "release batches since last read: %lu broadcasts, %lu frames in %lu batches, largest %lu\n",
	                b.window_broadcasts, b.window_frames, b.window_batches, b.window_most);
}

static void sys_gen_memory_ledger(synth_text_t *t)
{
	allocator_stats_t s;
	allocator_stats(&s, ALLOCATOR_WINDOW_LEDGER);
	synth_text_addf(t, "rows: %lu of %lu (high water %lu)\n",
	                s.ledger_rows, s.ledger_rows_max, s.ledger_high_water);
	synth_text_addf(t, "entries: %lu live, %lu free, %lu dead\n",
	                s.ledger_inuse, s.ledger_free, s.ledger_dead);
	synth_text_addf(t, "chunks: %lu frames lent (%lu KiB); %lu bytes live, %lu free, longest free hole %lu\n",
	                s.frames_ledger, s.frames_ledger * PAGE_SIZE / 1024,
	                s.ledger_live_bytes, s.ledger_free_bytes, s.ledger_largest_free);
	synth_text_addf(t, "policy: exactfit %lu, splits %lu, merges %lu, compactions %lu\n",
	                s.exactfit, s.splits, s.merges, s.compactions);
	synth_text_addf(t, "common free holes: %lux%lu %lux%lu %lux%lu %lux%lu; %lu of a chunk or more\n",
	                s.top_hole_count[0], s.top_hole_size[0], s.top_hole_count[1], s.top_hole_size[1],
	                s.top_hole_count[2], s.top_hole_size[2], s.top_hole_count[3], s.top_hole_size[3],
	                s.ledger_chunk_holes);
	// The ledger lock's holds include report walks like the one that
	// produced this file: the walk is real time other allocations waited.
	// Reading a file restarts its own lock's "since last read" window.
	sys_gen_memory_lock(t, "ledger", &s.ledger_lock);
}

// /sys/shlib — every shared object the system has loaded, and what each one
// is actually costing.
//
// Born 2026-08-22, the day libos64 became a .so and the whole userland
// started sharing it. The claim the feature makes is "one copy, shared by
// everybody" — and until this file existed there was no way to CHECK that
// claim on a running machine, only a kernel regression test asserting it
// about a two-task fixture. `resident` is the honest measurement: how many
// pages of this object have actually been read, relocated and cached, which
// is the memory the object costs the whole system no matter how many programs
// are running it. Multiply by nothing; that is the total.
//
// This is also the seam an `ldd`-alike reads (the labor division: the kernel
// grows the view, the utility that presents it is Chris's). Everything a
// dependency lister needs is here — the objects, their dependency edges, and
// where each one landed.
//
// Deliberately NOT a directory of per-object files: the interesting question
// is almost always comparative ("what is loaded, what does it cost"), and a
// single readable table answers it in one `cat`. The clipboard's ruling
// applies in reverse — a file that wants to stay a file.

// /sys/audio — the sound stream's report. audio.c renders it from one look
// at the stream under its lock; the since-read counters start again at each
// open of this file.
#define SYS_AUDIO_TEXT_BYTES 2048
// /sys/mediakeys: the header and a line a session. Room for every session
// with a plain name; names that escape heavily can cut the last rows short.
#define SYS_MEDIAKEYS_TEXT_BYTES 8192
static void sys_gen_audio(synth_text_t *t)
{
	char *text = kmalloc(SYS_AUDIO_TEXT_BYTES);
	if (text == NULL)
		return;
	synth_text_add(t, text, audio_report(text, SYS_AUDIO_TEXT_BYTES));
	kfree(text);
}

// /sys/usb — which controller carries which device, how often the poll
// that serves them has come round, and what Bluetooth did when. Read it
// FIRST when a USB or Bluetooth device is slow to answer: it separates an
// event that sat unread from one that had not happened yet. The driver
// renders it, under the flag that serializes it with the poll.
#define SYS_USB_TEXT_BYTES 12288
static void sys_gen_usb(synth_text_t *t)
{
	char *text = kmalloc(SYS_USB_TEXT_BYTES);
	if (text == NULL)
		return;
	synth_text_add(t, text, xhci_usb_report(text, SYS_USB_TEXT_BYTES));
	kfree(text);
}

static void sys_gen_shlib(synth_text_t *t)
{
	synth_text_addf(t, "window: 0x%016lx-0x%016lx\n",
	                (uint64_t)TASK_SHLIB_VIRT_BASE, (uint64_t)TASK_SHLIB_VIRT_END);

	// The whole walk runs under the registry lock (review 2026-08-23): a
	// first-time load that fails on another core unlinks and frees its
	// object, and reading a freed node here is a lazy-HHDM panic from the
	// very file meant to diagnose linking trouble. The page_phys[] scan is
	// deliberately NOT made consistent — RESOLVING slots flip under the
	// fault traffic regardless, and the count is a census, not a ledger.
	shared_object_registry_lock();

	if (kLoadedSharedObjects == NULL || kLoadedSharedObjects->head == NULL)
	{
		// Not an error and worth saying plainly: a machine booted entirely
		// from static binaries is a legitimate state, and an empty table
		// should not read as a broken one.
		synth_text_addf(t, "objects: 0 (nothing dynamically linked has been loaded)\n");
		shared_object_registry_unlock();
		return;
	}

	uint64_t total_objects = 0, total_resident_pages = 0;
	for (dlist_node_t *n = kLoadedSharedObjects->head; n != NULL; n = n->next)
	{
		shared_object_t *so = (shared_object_t *)n->data;
		if (so == NULL)
			continue;
		total_objects++;

		size_t resident = 0;
		if (so->page_phys != NULL)
			for (size_t i = 0; i < so->total_pages; i++)
			{
				uintptr_t p = so->page_phys[i];
				// Skip the RESOLVING sentinel: a page some core is reading
				// right now is not resident yet, and counting it would make
				// this file's numbers flicker with the fault traffic.
				if (p != 0 && p != SHARED_OBJECT_PAGE_RESOLVING)
					resident++;
			}
		total_resident_pages += resident;

		// One line per object, then its dependency edges indented under it.
		// `kind` distinguishes the two things that live in this registry: a
		// LIBRARY placed in the shared window, and a dynamically-linked
		// EXECUTABLE, which is here for exactly the same reason (its pages
		// are shared between concurrent runs of the same program) but sits
		// at its own link address with no bias at all.
		synth_text_addf(t, "object: %s\n", so->path);
		synth_text_addf(t, "  kind: %s%s\n",
		                so->is_executable ? "executable" : "library",
		                // A PIE executable is both things at once — ET_DYN, so
		                // it takes a slot in the shared window like a library,
		                // while being somebody's program. Worth saying out
		                // loud rather than making the reader infer it from an
		                // address that looks surprising for a program.
		                (so->is_executable && so->load_bias != 0) ? " (position-independent)" : "");
		// Page 0's runtime address IS the base — through the accessor, not
		// the sum: CLAUDE.md's "never open-code it" rule was written the
		// same day this line broke it (review 2026-08-23).
		synth_text_addf(t, "  base: 0x%016lx\n", (uint64_t)shared_object_page_va(so, 0));
		synth_text_addf(t, "  pages: %lu resident of %lu (%lu bytes)\n",
		                (uint64_t)resident, (uint64_t)so->total_pages,
		                (uint64_t)resident * PAGE_SIZE);
		synth_text_addf(t, "  refs: %u\n", so->refcount);
		// WHICH FILE this is (shared_object.h `ident`) and whether the name
		// still points at it. A RETIRED object is the whole reason this line
		// exists: it is resident, it is costing pages, and it does not appear
		// at its own path any more — so a reader asking "why are there two
		// libos64.so?" gets the answer here instead of inferring it from a
		// resident_bytes total that grew for no visible reason.
		synth_text_addf(t, "  file: id %lu%s\n", so->ident,
		                so->retired ? " (RETIRED — replaced on disk; here for the "
		                              "programs already running it)" : "");
		for (size_t i = 0; i < so->dep_count; i++)
			synth_text_addf(t, "  needs: %s\n",
			                so->deps[i] != NULL ? so->deps[i]->path : "?");
	}

	shared_object_registry_unlock();

	synth_text_addf(t, "objects: %lu\n", total_objects);
	synth_text_addf(t, "resident_bytes: %lu\n", total_resident_pages * PAGE_SIZE);
}

// /sys/gui — is there a desktop on this boot, and what is it costing?
//
// Born 2026-08-19 from Chris's question: husk.rc unconditionally started
// gterm, and a text boot answered with a complaint. A startup file wants to
// ASK before it launches — X11 has published that fact in the environment
// since 1987 (DISPLAY), and os64 publishes it as a FILE instead, because a
// file tells the truth at read time while an inherited variable freezes at
// spawn. Today the GUI is a boot-time cmdline flag and cannot change under a
// running system, so both would work; the file is what stays honest if that
// ever stops being true.
//
// `running` comes first and is the whole answer for a script; everything
// below it is for a human with a question. The byte counts are here because
// a window is the one object in os64 that spends memory in TWO worlds — a
// task-mapped canvas and a kernel-side content surface — and /proc can only
// ever show the first (see wm_census_locked's comment for the afternoon that
// taught us).
// /sys/conf — where config files are looked for, and which one each reader
// actually took.
//
// The second half is the reason this file exists. Chris, ruling the search
// path: "for some time I'll want to be able to verify where each conf file is
// coming from." A ladder you can only READ tells you where a file COULD have
// come from; the per-reader lines say where it DID. Both halves in one `cat`.
//
// The lines are facts, not history: a name that is looked up twice shows its
// latest answer, because the file a reader is using is a property of now.
// A name with no path after it was searched for and not found anywhere.
// ── /sys/openfiles — the open-file registry as columns (2026-08-31) ─────────
// One line per open file on a DISK filesystem — the same list unmount's BUSY
// arithmetic trusts, so this file answers "busy with WHAT?". lsof's deep
// half: /proc/<pid>/handles knows WHO holds what, but only this list sees
// the kernel's own holds — a running program's image kept open for demand
// paging, a resident shared object, an orphan pinned by its last opener —
// and handles==0 marks exactly those (no task handle references the file).
// Synthetic files (procfs, sysfs, pipes) never register; their story stays
// in the handle tables. ident is the fs-local file identity (ext2 inode,
// FAT start cluster — vfs.h f_ident). The path and mount columns are DATA,
// so both are escaped — synth_text_escape in synthfs.h carries the rule and
// the reason.
static void sys_gen_openfiles(synth_text_t *t)
{
	synth_text_addf(t, "# path mount ident handles\n");
	int capacity = vfs_openfiles_snapshot(NULL, 0);
	if (capacity == 0)
		return;
	vfs_openfile_row_t *rows = NULL;
	int total = 0;
	while (capacity > 0)
	{
		rows = kmalloc((size_t)capacity * sizeof(*rows));
		if (rows == NULL)
			return;
		total = vfs_openfiles_snapshot(rows, capacity);
		if (total <= capacity)
			break;

		// The registry grew between the count and the copy. Retry at its new
		// size rather than publishing a plausible-looking partial listing.
		kfree(rows);
		rows = NULL;
		capacity = total;
	}
	for (int i = 0; i < total; i++)
	{
		// Root's prefix is "" so prefix+tail concatenates to the full path;
		// the mount column still says "/" out loud.
		//
		// Both are ESCAPED (synthfs.h): a filename may hold whatever a
		// filename may hold, and so may a mount path. Escaping the two
		// halves separately and joining them is the same bytes as escaping
		// the join — the transform is per-byte.
		const char *m = rows[i].mount[0] != '\0' ? rows[i].mount : "/";
		char emount[sizeof(rows[i].mount) * 4];
		char etail[sizeof(rows[i].tail) * 4];
		char ecolumn[sizeof(emount)];
		synth_text_escape(rows[i].mount, emount, sizeof(emount));
		synth_text_escape(rows[i].tail, etail, sizeof(etail));
		synth_text_escape(m, ecolumn, sizeof(ecolumn));
		// Several calls, not one, and each escaped field ALONE in its call:
		// a fully-escaped path can fill synth_text_addf's per-call line
		// buffer by itself (synthfs.c says so), and a row that overflows it
		// is TRUNCATED — half a field, which a column reader rejects whole.
		// Even the separator rides on the next call, so nothing here depends
		// on a field being a few bytes under the cap.
		synth_text_addf(t, "%s", emount);
		synth_text_addf(t, "%s", etail);
		synth_text_addf(t, " %s %lu %d\n", ecolumn, rows[i].ident, rows[i].handles);
	}
	kfree(rows);
}

// ── /sys/mounts — the mount table as columns (2026-08-30) ───────────────────
// One line per live mount, whitespace-separated, '#' header naming the
// columns; "-" is the honest absent value. df reads this file — the numbers
// come from each filesystem's space fop (real disk I/O for FAT, which is why
// this renders in kernel context like every synth file). The dir count rides
// beside the file count because unmount's BUSY answer is their sum, and the
// person df'ing before an unmount deserves the same arithmetic. The prefix
// and GPT-name columns are DATA and are escaped — synth_text_escape in
// synthfs.h carries the rule and the reason.
static void sys_gen_mounts(synth_text_t *t)
{
	synth_text_addf(t, "# prefix fstype device part name guid mode blocksz total free open_files open_dirs\n");
	for (int i = 0; i < kMountCount; i++)
	{
		vfs_filesystem_t *fs = kMountTable[i].fs;
		if (fs == NULL)
			continue;
		const char *fstype = kMountTable[i].fstype ? kMountTable[i].fstype : "?";

		char guid[40] = "-";
		char dev[16] = "-";
		char part[8] = "-";
		// A GPT name is 36 characters of somebody else's data, so it is
		// ESCAPED into a field four times that (synthfs.h) — otherwise
		// "Basic data partition" hands df fifteen columns where twelve
		// were promised and the whole report reads as malformed.
		char name[36 * 4 + 1] = "-";
		if (fs->block_device_info != NULL)
		{
			vfs_format_guid(kMountTable[i].part_guid, guid);
			block_device_t *bd = fs->block_device_info->block_device;
			if (bd != NULL && bd->dev_name[0] != '\0')
				sprintf(dev, "%s", bd->dev_name);
			sprintf(part, "%d", fs->partNumber);
			partEntry_t *pe = (bd != NULL && bd->partition_table != NULL &&
			                   fs->partNumber < bd->part_count)
			                  ? bd->partition_table->parts[fs->partNumber] : NULL;
			if (pe != NULL && pe->partName[0] != '\0')
			{
				char raw[37];
				sprintf(raw, "%.36s", pe->partName);
				synth_text_escape(raw, name, sizeof(name));
			}
		}

		// The prefix is a path, and a path may hold whatever a filename may.
		char prefix[VFS_MOUNT_PREFIX_MAX * 4];
		synth_text_escape(kMountTable[i].prefix, prefix, sizeof(prefix));

		uint64_t total = 0, free_b = 0;
		bool have_space = (fs->fops != NULL && fs->fops->space != NULL &&
		                   fs->fops->space(fs, &total, &free_b) == 0);

		synth_text_addf(t, "%s %s %s %s %s %s %s ",
		                prefix, fstype, dev, part, name, guid,
		                fs->read_only ? "ro" : "rw");
		if (fs->blockSize > 0)
			synth_text_addf(t, "%d ", fs->blockSize);
		else
			synth_text_addf(t, "- ");
		if (have_space)
			synth_text_addf(t, "%lu %lu ", total, free_b);
		else
			synth_text_addf(t, "- - ");
		synth_text_addf(t, "%d %d\n", vfs_openfiles_on(fs), fs->open_dir_count);
	}
}

// ── /sys/block — every device and partition, named and located ──────────────
// "dev" rows then their "part" rows, in enumeration order. The device name is
// THE system name ("nvme0" — block_assign_dev_names, and the future /dev
// nodes). A partition's last column is where it is mounted, or "-": the
// answer to "what CAN I mount?" is every "-" row with a filesystem word.
// The GPT-name and mounted-at columns are DATA and are escaped —
// synth_text_escape in synthfs.h carries the rule and the reason.
static void sys_gen_block(synth_text_t *t)
{
	synth_text_addf(t, "# dev  <name> <kind> <sectors> <sector_bytes>\n");
	synth_text_addf(t, "# part <dev> <n> <gpt_name> <fs> <guid> <mounted_at>\n");
	for (int i = 0; i < kBlockDeviceInfoCount; i++)
	{
		block_device_t *bd = kBlockDeviceInfo[i].block_device;
		if (bd == NULL)
			continue;
		const char *kind = "?";
		switch (kBlockDeviceInfo[i].ATADeviceType)
		{
			case ATA_DEVICE_TYPE_NVME_HD: kind = "nvme"; break;
			case ATA_DEVICE_TYPE_SATA_HD: kind = "sata"; break;
			case ATA_DEVICE_TYPE_HD:      kind = (bd->dev_name[0] == 'r') ? "ram" : "disk"; break;
			case ATA_DEVICE_TYPE_CD:
			case ATA_DEVICE_TYPE_SATA_CD: kind = "cd"; break;
		}
		synth_text_addf(t, "dev %s %s %u %u\n",
		                bd->dev_name[0] ? bd->dev_name : "-", kind,
		                kBlockDeviceInfo[i].totalSectorCount,
		                kBlockDeviceInfo[i].sectorSize);

		for (int p = 0; bd->partition_table != NULL && p < bd->part_count; p++)
		{
			partEntry_t *pe = bd->partition_table->parts[p];
			if (pe == NULL)
				continue;
			const char *fsword = "-";
			switch (pe->filesystemType)
			{
				case FILESYSTEM_TYPE_FAT:
				case FILESYSTEM_TYPE_FAT32: fsword = "fat";  break;
				case FILESYSTEM_TYPE_EXT2:  fsword = "ext2"; break;
				default: break;
			}
			char guid[40];
			vfs_format_guid(pe->uniquePartGUID, guid);

			// Both of these are DATA in a whitespace-columned row — a GPT
			// name off the disk and a mount path — so both are escaped
			// (synthfs.h). Windows names its data partition "Basic data
			// partition"; unescaped, that is four columns.
			char at[VFS_MOUNT_PREFIX_MAX * 4] = "-";
			for (int mi = 0; mi < kMountCount; mi++)
				if (kMountTable[mi].fs != NULL &&
				    memcmp(kMountTable[mi].part_guid, pe->uniquePartGUID, 16) == 0)
				{
					synth_text_escape(kMountTable[mi].prefix, at, sizeof(at));
					break;
				}
			char pname[36 * 4 + 1] = "-";
			if (pe->partName[0] != '\0')
			{
				char raw[37];
				sprintf(raw, "%.36s", pe->partName);
				synth_text_escape(raw, pname, sizeof(pname));
			}
			synth_text_addf(t, "part %s %d %s %s %s %s\n",
			                bd->dev_name[0] ? bd->dev_name : "-", p,
			                pname, fsword, guid, at);
		}
	}
}

static void sys_gen_conf(synth_text_t *t)
{
	synth_text_addf(t, "path: ");
	size_t n = conf_dir_count();
	for (size_t i = 0; i < n; i++)
		synth_text_addf(t, "%s%s", (i > 0) ? ":" : "", conf_dir(i));
	if (n == 0)
		synth_text_addf(t, "(none)");
	synth_text_addf(t, "\n");
	synth_text_addf(t, "source: %s\n", conf_source());

	char name[CONF_NAME_MAX];
	char path[CONF_PATH_MAX];
	bool any = false;
	for (size_t i = 0; conf_note(i, name, sizeof(name), path, sizeof(path)); i++)
	{
		synth_text_addf(t, "%s: %s\n", name,
		                path[0] != '\0' ? path : "(not found)");
		any = true;
	}
	if (!any)
		synth_text_addf(t, "(nothing has looked up a config file yet)\n");
}

// The frame clock itself (FRAME_CLOCK.md § 9): whether it is on, what it is
// doing now, where the compositor runs and whether its CPU is reserved, how
// long the clock has run and stood stopped, its frames and the late ones by
// cause, the lead and the aim, and its wakes. Counts since boot, then since
// this file was last read. Off, one line saying why.
static void sys_gen_gui_frame_clock_state(synth_text_t *t, const gui_composite_count_t *comp)
{
	gui_frame_clock_status_t s;
	gui_frame_clock_status(&s, true);
	// Frame requests are answered with the clock on or off (FRAME_CLOCK.md
	// § 6), so this line comes first. Held back counts one per waiting
	// covered window per frame.
	synth_text_addf(t, "frame requests: %lu made, %lu answered, %lu held back while covered; "
	                "waiting now %u shown, %u covered; frame number %lu\n",
	                s.fr_requests, s.fr_answered, s.fr_held_back,
	                s.fr_waiting_shown, s.fr_waiting_covered, s.fr_number);
	if (s.off_why != NULL)
	{
		synth_text_addf(t, "frame clock: off (%s)\n", s.off_why);
		return;
	}
	if (s.running)
		synth_text_addf(t, "frame clock: on, running %s\n",
		                s.free ? "free (no beam: a sixtieth of a second on the clock)" : "aimed at the beam");
	else
		synth_text_addf(t, "frame clock: on, stopped (%s)\n", s.stop_why);
	// Reserved: while the clock runs, the compositor's CPU runs only threads
	// pinned to it, and the machine has one CPU fewer for everything else.
	synth_text_addf(t, "frame clock pin: CPU %u; %s\n", s.cpu,
	                !s.reserve_applies ? "shared (fewer than 4 CPUs)"
	                : !s.reserve_dial ? "shared (reserve off)"
	                : s.reserved ? "reserved (reserve on)" : "shared while stopped (reserve on)");
	synth_text_addf(t, "frame clock time: running %lu ms, stopped %lu ms, started %lu times; "
	                "since this file was last read running %lu ms, stopped %lu ms, started %lu times\n",
	                s.running_us / 1000, s.stopped_us / 1000, s.starts,
	                s.running_since_read_us / 1000, s.stopped_since_read_us / 1000, s.starts_since_read);
	for (int pass = 0; pass < 2; pass++)
	{
		const gui_frame_clock_count_t *c = pass == 0 ? &comp->clk : &comp->clk_since_read;
		uint64_t late = 0;
		for (int k = 0; k < FC_LATE_CAUSES; k++)
			late += c->late[k];
		// `late` counts missed blanks; a frame held once and missing again is
		// also `forced`: copied wherever the sweep was (frame_clock_hold_step).
		synth_text_addf(t, "frame clock frames%s: %lu, %lu late (off its CPU %lu, the wake %lu, "
		                "the pass %lu, past the blank %lu, overran the aim %lu), %lu forced\n",
		                pass == 0 ? "" : " since this file was last read", c->frames, late,
		                c->late[FC_LATE_OFF_CPU], c->late[FC_LATE_WAKE], c->late[FC_LATE_PASS],
		                c->late[FC_LATE_PAST], c->late[FC_LATE_OVERRUN], c->forced);
	}
	uint64_t aim_avg = comp->clk.aims ? comp->clk.aim_us / comp->clk.aims : 0;
	synth_text_addf(t, "frame clock lead: %u us; aims %lu, %lu us average, longest %lu us, "
	                "longest %lu us since this file was last read\n",
	                s.lead_us, comp->clk.aims, aim_avg, comp->clk.aim_max_us, comp->clk_since_read.aim_max_us);
	// A wake is the compositor's own count of the frames it slept toward,
	// with how late each arrived by bucket; its halts are its sleeps that
	// halted at all, before a frame or after its pass. The fires are its
	// CPU's timer passes, split three ways: its own wakes, a co-tenant's
	// lease cut at its wake, and the lease's expiries (scheduler.c, where
	// the split is close, not exact). A halted sleep ends at one of the
	// first two, so together they roughly match the halts: a little over
	// when a wake fires early and is set again inside the same sleep, a
	// little under when an interrupt ends a sleep at its instant.
	const uint64_t *w = comp->clk.wake_late;
	synth_text_addf(t, "frame clock wakes: %lu, %lu sleeps halted (timer on CPU %u: %lu frame wakes, "
	                "%lu cut leases, %lu lease expiries); "
	                "late by under 50 us %lu, under 100 us %lu, under 200 us %lu, under 400 us %lu, "
	                "under 800 us %lu, under 1.6 ms %lu, 1.6 ms or more %lu\n",
	                comp->clk.wakes, comp->clk.halts, s.cpu, s.frame_wake_fires, s.cut_fires, s.lease_fires,
	                w[0], w[1], w[2], w[3], w[4], w[5], w[6]);
	// The tripwire: none is the expected number. DEBUG_EXCEPTIONS has the
	// report of each (compositor.c, gui_frame_clock_watch_locked).
	synth_text_addf(t, "frame clock stalls: %lu, longest %lu ms (over half a second with damage "
	                "owed and nothing shown, or with work to do and the compositor's loop still)\n",
	                s.stalls, s.stall_longest_us / 1000);
}

// The frame clock's block of /sys/gui: where the display's sweep is read
// from, the frame it describes, and where the sweep was at each of the
// compositor's copies to the framebuffer (compositor.c, the frame clock,
// measured; FRAME_CLOCK.md slice F1). Without a beam, three lines saying so.
static void sys_gen_gui_frame_clock(synth_text_t *t, const gui_composite_count_t *comp)
{
	fc_frame_t f;
	if (!beam_frame(&f))
	{
		const char *driver = beam_driver();
		if (driver != NULL)
			synth_text_addf(t, "frame clock: source none (%s at %s: %s)\n", driver, beam_where(), beam_why());
		else
			synth_text_addf(t, "frame clock: source none (%s)\n", beam_why());
		synth_text_addf(t, "frame clock: no refresh rate and no lines without a beam\n");
		synth_text_addf(t, "frame clock: copies are not judged without a beam\n");
		return;
	}
	const char *why = beam_why();   // NULL while the beam is present
	synth_text_addf(t, "frame clock: source %s (%s)%s%s\n", beam_driver(), beam_where(),
	                why != NULL ? "; " : "", why != NULL ? why : "");
	uint32_t active = frame_clock_active_rows(&f);
	uint32_t blank = f.lines - active;
	uint64_t hz_x100 = (100000000000ull + f.period_ns / 2) / f.period_ns;
	uint64_t blank_us = ((uint64_t)blank * f.period_ns / f.lines + 500) / 1000;
	synth_text_addf(t, "frame clock: %lu.%02lu Hz, %u lines a frame, %u shown, %u blank "
	                "(lines %u to %u), the blank %lu us\n",
	                hz_x100 / 100, hz_x100 % 100, f.lines, active, blank,
	                f.blank_start, (f.blank_end + f.lines - 1) % f.lines, blank_us);
	// A copy is one pass's flush; torn is the verdict (frame_clock_judge):
	// the sweep read some of a rectangle new and some old, or the copy
	// lasted a whole frame.
	const gui_frame_copies_t *all = &comp->fc, *recent = &comp->fc_since_read;
	synth_text_addf(t, "frame clock copies: %lu since boot, %lu began in the blank, %lu torn; "
	                "%lu since this file was last read, %lu began in the blank, %lu torn\n",
	                all->copies, all->blank, all->torn, recent->copies, recent->blank, recent->torn);
	// Where the sweep was when each copy began, by eighths of the shown rows
	// top to bottom, then the blank.
	for (int pass = 0; pass < 2; pass++)
	{
		const gui_frame_copies_t *c = pass == 0 ? all : recent;
		synth_text_addf(t, "frame clock sweep at a copy's start%s:",
		                pass == 0 ? "" : " since this file was last read");
		for (uint32_t b = 0; b < 8; b++)
		{
			uint32_t first = (b * active + 7) / 8, next = ((b + 1) * active + 7) / 8;
			synth_text_addf(t, " rows %u-%u %lu,", first, next - 1, c->bands[b]);
		}
		synth_text_addf(t, " blank %lu\n", c->bands[FC_BAND_BLANK]);
	}
	synth_text_addf(t, "frame clock beam reads failed: %lu\n", beam_read_failures());
}

// A window's planes (gui/plane.h, VIDEO_PLANE.md § 3.9): the machine's
// pairs of stores, the refusals by reason, then one line a plane. `composed`
// is what the compositor drew of it: picture pixels copied, content pixels
// in an overlay read and put over it (`blended`, whatever their top byte),
// content read as opaque where the picture did not reach, and the time all
// of that took, so a reader can price each kind. Then its frames: whether
// it is shown now (the frame wait's test) and its creator parked, frames
// asked for and answered, and waits ended by a poke, the patience or a
// caught signal.
// Full screen (GUI_WINDOW_FULL_SCREEN): the window over every band now and
// for how long, how many windows are full screen, the edges since boot by
// whom (its program, the person's Ctrl+Alt+F, or the window destroyed while
// full screen), and the black edges' ends: how many, how many by a partial
// publish that filled the content black first, and that fill's longest hold
// of kGuiLock, which is what an edge costs the lock.
static void sys_gen_gui_full_screen(synth_text_t *t)
{
	wm_full_screen_status_t s;
	gui_full_screen_status(&s);
	if (s.front_id != 0)
		synth_text_addf(t, "full screen: window %u (task %lu) in front for %lu ms",
		                s.front_id, s.front_owner,
		                (kTicksSinceStart - s.front_since_tick) * 1000 / TICKS_PER_SECOND);
	else
		synth_text_addf(t, "full screen: none in front");
	synth_text_addf(t, "; %u full screen now; entered %lu (%lu by chord), left %lu (%lu by chord), "
	                "destroyed while full screen %lu; black edges ended %lu, %lu by a partial publish "
	                "(fill longest %lu us)\n",
	                s.full_screen_now, s.entered, s.entered_by_chord, s.left, s.left_by_chord, s.gone,
	                s.blank_ends, s.blank_fills, s.blank_fill_worst_us);
}

static void sys_gen_gui_planes(synth_text_t *t)
{
	enum { ROWS = 8 };
	static const char *const kStates[] = {"free", "created", "hidden", "placed"};
	gui_plane_status_t rows[ROWS];
	uint64_t refused[GUI_PLANE_REFUSALS], pairs, kept, bytes;
	uint32_t n = gui_planes_status(rows, ROWS, refused, &pairs, &kept, &bytes);
	synth_text_addf(t, "planes: %u, pairs of stores %lu (%lu kept), %lu bytes; refused:", n, pairs, kept, bytes);
	for (unsigned i = 0; i < GUI_PLANE_REFUSALS; i++)
		synth_text_addf(t, "%s %s %lu", i ? "," : "", gui_plane_refusal_name((gui_plane_refusal_t)i), refused[i]);
	synth_text_addf(t, "\n");
	for (uint32_t i = 0; i < n && i < ROWS; i++) {
		const gui_plane_status_t *r = &rows[i];
		synth_text_addf(t, "plane %u of window %u: %s, class %ux%u, picture %ux%u, origin %d,%d %dx%d, "
		                "clip %d,%d %dx%d, overlays %u (%lu pixels), publishes %lu, composed %lu copied "
		                "%lu blended %lu opaque in %lu ns; %s, %s; frames %lu asked, %lu answered; waits ended "
		                "by a poke %lu, the patience %lu, a signal %lu\n",
		                r->name, r->window, r->state < 4 ? kStates[r->state] : "?", r->cap_w, r->cap_h,
		                r->pic_w, r->pic_h, r->origin.x, r->origin.y, r->origin.w, r->origin.h, r->clip.x,
		                r->clip.y, r->clip.w, r->clip.h, r->noverlays, r->overlay_area, r->publishes,
		                r->composed.copied, r->composed.blended, r->composed.opaque, r->compose_ns,
		                r->shown ? "shown" : "not shown", r->waiting ? "waiting" : "not waiting", r->frames_asked,
		                r->frames_answered, r->waits_poked, r->waits_patience, r->waits_interrupted);
	}
	if (n > ROWS)
		synth_text_addf(t, "plane lines past the first %u left out: %u\n", ROWS, n - ROWS);
}

static void sys_gen_gui(synth_text_t *t)
{
	synth_text_addf(t, "running: %s\n", kEnableGUI ? "yes" : "no");
	if (!kEnableGUI)
	{
		// Say WHY, and say how — a file that reports a "no" without naming
		// the switch that makes it "yes" sends its reader to the source.
		synth_text_addf(t, "reason: no GUI flag on the kernel commandline\n");
		return;
	}

	synth_text_addf(t, "resolution: %ux%u\n",
	                kFrameBuffer.width, kFrameBuffer.height);
	// The two halves of glass ownership, separately, because they fail
	// separately: seated says the compositor holds VT8's seat, owns_glass
	// says VT8 is also the terminal you are looking at. A desktop that is
	// seated but not showing is an Alt+F8 away, and that is a different
	// problem from one that never started.
	synth_text_addf(t, "seated: %s\n", gui_vt8_seated() ? "yes" : "no");
	synth_text_addf(t, "owns_glass: %s\n", gui_owns_glass() ? "yes" : "no");

	uint32_t windows = 0;
	uint64_t surface_bytes = 0;
	gui_census(&windows, &surface_bytes);
	synth_text_addf(t, "windows: %u\n", windows);
	synth_text_addf(t, "window_bytes: %lu\n", surface_bytes);
	// What one more window would cost, so the number above is predictive and
	// not merely historical: both stores are reserved at the screen's size
	// (GRAPHICS.md's capacity reservation), so this scales with resolution.
	synth_text_addf(t, "bytes_per_window: %lu\n",
	                2ull * kFrameBuffer.width * kFrameBuffer.height * 4);
	// Who is watching the screen through /dev/glass (gui/glass.h) — a
	// remote viewer is otherwise invisible from the machine it watches.
	synth_text_addf(t, "glass_viewers: %u\n", glass_view_count());
	// The scheduler's owed wakes (WAKE_OWED.md), machine-wide, here until the
	// scheduler has a file of its own. paid counts wakes that landed mid-park
	// and would have waited for the backstop; refused counts slots that
	// outlived their thread's wait. owed = paid + voided + outstanding.
	scheduler_wake_counts_t wakes = scheduler_wake_counts();
	synth_text_addf(t, "wakes_owed: %lu\n", wakes.owed);
	synth_text_addf(t, "wakes_paid: %lu\n", wakes.paid);
	synth_text_addf(t, "wakes_voided: %lu\n", wakes.voided);
	synth_text_addf(t, "wakes_refused: %lu\n", wakes.refused);
	// Who waits for kGuiLock and who holds it (gui_lock): every taker names
	// its site, so a stall reads as "the ring waited this long while publish
	// held it". Totals since boot, so a read before and after a workload
	// measures it; the worst of each since this file was last read.
	gui_lock_count_t locks[GUI_LOCK_SITES];
	gui_composite_count_t comp;
	gui_lock_counts(locks, &comp, true);
	for (int s = 0; s < GUI_LOCK_SITES; s++) {
		const gui_lock_count_t *l = &locks[s];
		synth_text_addf(t, "lock %s: %lu acquisitions, %lu waited, %lu us waiting, %lu us holding; "
		                "worst wait %lu us, worst hold %lu us since this file was last read\n",
		                gui_lock_site_name((gui_lock_site_t)s), l->acquires, l->contended,
		                sys_cycles_to_us(l->wait_cycles), sys_cycles_to_us(l->hold_cycles),
		                sys_cycles_to_us(l->max_wait_cycles), sys_cycles_to_us(l->max_hold_cycles));
	}
	// What the compositor's passes did, totals since boot: a pass that
	// composited nothing is mostly the idle wake at the tick; a collapse is the
	// damage list full and turned into one union of everything, which makes
	// the next pass long (GUI_LOCK.md). Then its holds by length.
	synth_text_addf(t, "compositor: %lu passes, %lu drew, %lu rectangles, %lu pixels, "
	                "%lu collapses of the damage list into one\n",
	                comp.passes, comp.drawn, comp.rects, comp.pixels, comp.collapses);
	// Each damaged pixel is drawn by the one layer visible there, so painted
	// over pixels is exactly 1.00 unless a rectangle's claim walk stopped
	// early (the old painter draws what it left once per layer) or its pieces
	// did not add up to it, which is a bug in the geometry and counted apart.
	uint64_t times_x100 = comp.pixels ? comp.painted * 100 / comp.pixels : 0;
	synth_text_addf(t, "compositor painted: %lu pixels by the background and windows, "
	                "%lu.%02lu times each damaged pixel, %lu rectangles finished by the old "
	                "painter, %lu partition faults\n",
	                comp.painted, times_x100 / 100, times_x100 % 100, comp.stops, comp.faults);
	synth_text_addf(t, "compositor holds: under 250 us %lu, under 500 us %lu, under 1 ms %lu, "
	                "under 2 ms %lu, under 4 ms %lu, under 8 ms %lu, 8 ms or more %lu\n",
	                comp.holds[0], comp.holds[1], comp.holds[2], comp.holds[3], comp.holds[4],
	                comp.holds[5], comp.holds[6]);
	// How long a client's published pixels waited to be on the framebuffer:
	// the compositor's latency as a video player sees it (gui_internal.h).
	// Voided publishes had nothing visible to show. A pass's waits are counted
	// from the next pass on (compositor.c, publish to glass).
	uint64_t glass_avg = comp.glass_waits ? comp.glass_wait_us / comp.glass_waits : 0;
	synth_text_addf(t, "publish to glass: %lu waits, %lu us waiting, %lu us average, longest %lu us, "
	                "longest %lu us since this file was last read, %lu voided; "
	                "under 1 ms %lu, under 2 ms %lu, under 4 ms %lu, under 8 ms %lu, "
	                "under 16 ms %lu, under 32 ms %lu, 32 ms or more %lu\n",
	                comp.glass_waits, comp.glass_wait_us, glass_avg, comp.glass_wait_max_us,
	                comp.glass_wait_max_since_read_us, comp.glass_voided,
	                comp.glass_buckets[0], comp.glass_buckets[1], comp.glass_buckets[2],
	                comp.glass_buckets[3], comp.glass_buckets[4], comp.glass_buckets[5],
	                comp.glass_buckets[6]);
	sys_gen_gui_full_screen(t);
	sys_gen_gui_planes(t);
	sys_gen_gui_frame_clock_state(t, &comp);
	sys_gen_gui_frame_clock(t, &comp);
}

// ── /sys/net (2026-08-20) ───────────────────────────────────────────────────
//
// Chris asked for "a sys entry for what any currently enabled NIC's network
// settings are", and the interesting part turned out to be the shape rather
// than the data. os64 registers up to NET_MAX_DEVICES cards but has exactly
// ONE address: kNetIPv4Address/Gateway/Netmask are globals and s_dhcp is a
// single client bound to a single device. So a per-card `ip` file would be a
// LIE IN THE FILESYSTEM — four cards each appearing to own an address that
// only one of them carries.
//
// Hence the split. `<card>` holds what is genuinely per-card (identity, link,
// counters); `ip` holds the machine's addressing and says out loud that it is
// machine-wide; `dhcp` holds how that address was come by. The day addressing
// becomes per-interface, `ip` grows a column or moves into the card files and
// nothing else has to change.
//
// THE TWO TRADITIONS, since this had to pick one. Linux splits the same facts
// across /sys/class/net/<if> (link only — MAC, MTU, operstate) and rtnetlink
// (the addresses, reachable by ioctl and `ip addr` but NOT by cat), with DHCP
// nowhere in the kernel at all. That split is chronology, not design:
// rtnetlink predates sysfs, so the addresses never moved. Plan 9 put the whole
// stack in the filesystem — /net/ipifc/<n>/status hands you device, MTU and
// every address in one read. os64 already follows Plan 9 for /proc, and this
// follows it here: everything about the network is readable with cat.
//
// One place per QUESTION, not per object: a NIC also appears under
// /sys/bus/pci, because "what is on the bus" and "what does networking look
// like" are different questions. That is why `location` is printed in lspci's
// spelling — so the two entries can be read against each other. It is
// deliberately NOT a second device tree; the header's 2026-08-08 ruling (no
// devices/, no symlinks) is what keeps os64 out of sysfs's three-views-of-one-
// device maze.

// net/ip — the machine's addressing. Machine-wide, and it says so.
static void sys_gen_net_ip(synth_text_t *t)
{
	synth_text_addf(t, "address: %u.%u.%u.%u\n", NET_IPV4_OCTETS(kNetIPv4Address));
	synth_text_addf(t, "netmask: %u.%u.%u.%u\n", NET_IPV4_OCTETS(kNetIPv4Netmask));
	synth_text_addf(t, "gateway: %u.%u.%u.%u\n", NET_IPV4_OCTETS(kNetIPv4Gateway));

	// Where it came from, in the words the boot line uses. DHCP_BOUND is the
	// only state that means "the network gave us this"; everything else means
	// the cmdline's IP=/GW=/MASK= (or their built-in defaults) are in force.
	synth_text_addf(t, "source: %s\n",
	                kDhcpStats.state == DHCP_BOUND ? "dhcp" : "static");

	// SINGLE-HOMED, stated rather than implied. A reader with two cards
	// installed will otherwise reasonably wonder which one this belongs to —
	// and the honest answer is "the machine", until addressing goes
	// per-interface. Naming the card that carries it costs one line and saves
	// that question. Loopback is the one other address, and it is on no card.
	synth_text_addf(t, "scope: machine (os64 is single-homed: one LAN address, %u NIC slot(s))\n",
	                (unsigned)NET_MAX_DEVICES);
	if (kNetLoopback != NULL)
		synth_text_addf(t, "loopback: 127.0.0.1 (lo, 127.0.0.0/8, TCP only)\n");
	// A 127/8 source or destination arriving on a card: a forgery, dropped
	// (ipv4_input). Nonzero means something on the LAN is trying.
	synth_text_addf(t, "martians_dropped: %lu\n", kIPv4Stats.rx_martian);
}

// net/dhcp — how the address above was come by, and whether it is still a
// conversation. Renewal is a booked debt (dhcp.h), so a BOUND lease here is
// held until reboot no matter what lease_seconds says; the file reports the
// number honestly rather than implying a timer that does not exist.
static void sys_gen_net_dhcp(synth_text_t *t)
{
	static const char *kStateNames[] = {
		"IDLE", "SELECTING", "REQUESTING", "BOUND", "GAVE_UP"
	};
	unsigned s = (unsigned)kDhcpStats.state;
	synth_text_addf(t, "state: %s\n",
	                s < (sizeof(kStateNames) / sizeof(kStateNames[0]))
	                    ? kStateNames[s] : "?");

	if (kDhcpStats.state == DHCP_IDLE)
	{
		// Same courtesy /sys/gui pays: a "no" that names the reason instead
		// of sending its reader to the source.
		synth_text_addf(t, "reason: never started (no NIC, or IP= chose static)\n");
	}

	if (kDhcpStats.state == DHCP_BOUND)
	{
		synth_text_addf(t, "lease: %u.%u.%u.%u/%u.%u.%u.%u\n",
		                NET_IPV4_OCTETS(kDhcpStats.lease_ip),
		                NET_IPV4_OCTETS(kDhcpStats.lease_mask));
		synth_text_addf(t, "gateway: %u.%u.%u.%u\n",
		                NET_IPV4_OCTETS(kDhcpStats.lease_gateway));
		// The server is the address to dial on the P5's segment: under ICS
		// the machine sharing its connection IS the DHCP server and the
		// gateway, which is why the lifeboat entry tells you to read it.
		synth_text_addf(t, "server: %u.%u.%u.%u\n",
		                NET_IPV4_OCTETS(kDhcpStats.lease_server));
		// The name server the lease offered (option 6). READ BY SOFTWARE,
		// not just by people: libos64's resolver takes its server from this
		// line when /etc/net.conf names none — so the key and the shape are
		// a contract. "none" when the lease was silent.
		if (kDhcpStats.lease_dns != 0)
			synth_text_addf(t, "dns: %u.%u.%u.%u\n",
			                NET_IPV4_OCTETS(kDhcpStats.lease_dns));
		else
			synth_text_addf(t, "dns: none\n");
		synth_text_addf(t, "lease_seconds: %u (recorded; renewal is a DEBT)\n",
		                kDhcpStats.lease_seconds);
	}

	// The conversation itself, which is what you read when the state is not
	// the one you wanted: sent vs received tells you whether the wire is
	// carrying, and `ignored` is the tell for a second DHCP server or a
	// stale transaction answering late.
	synth_text_addf(t, "discovers_sent: %lu\n", kDhcpStats.discovers_sent);
	synth_text_addf(t, "offers_received: %lu\n", kDhcpStats.offers_received);
	synth_text_addf(t, "requests_sent: %lu\n", kDhcpStats.requests_sent);
	synth_text_addf(t, "acks_received: %lu\n", kDhcpStats.acks_received);
	synth_text_addf(t, "naks_received: %lu\n", kDhcpStats.naks_received);
	synth_text_addf(t, "ignored: %lu\n", kDhcpStats.ignored);
}

// net/tcp — the transport. Counters first, then one row per connection the
// machine currently holds — TIME_WAIT ghosts included (they are real: each
// one is a port pair still spoken for), and the recently dead too, kept
// listed for TCP_MORGUE_TICKS so the aftermath of a failed dial or a
// finished fetch is readable instead of gone by the next poll (tcp_poll
// owns that linger and says why). netstat(1) is the pretty-printer —
// kernel emits the truth, userland makes it sing, the lspci division. The
// rows are the house table dialect: a `#` header naming the columns,
// whitespace-separated fields. Nothing here needs escaping; every column
// is machine-made.
//
// The counters are the shakedown instruments. This stack spent its first
// weeks on a LAN, where retransmits and out_of_order_held read zero
// forever; the chaos rig (VERIFICATION.md) and the real internet are where
// they report weather, and whether a booked v1 debt (SACK — tcp.h states
// it) is worth paying is a question these numbers answer with data instead
// of theory. Reassembly was the first one paid that way (out_of_order_dropped
// priced it, out_of_order_held is the receipt), the measured retransmit
// timer the second (retransmits priced it; rto and srtt are the receipt),
// the send window the third (an upload's seconds priced it; inflight, sndq
// and cwnd are the receipt), and window scaling the fourth (a download's
// rate against its round trip priced it; a win column past 65535 is the
// receipt).
static void sys_gen_net_tcp(synth_text_t *t)
{
	// RFC 793's own vocabulary, netstat's spelling since 4.2BSD.
	static const char *kTcpStateNames[] = {
		"CLOSED", "LISTEN", "SYN_SENT", "SYN_RECEIVED", "ESTABLISHED",
		"FIN_WAIT_1", "FIN_WAIT_2", "CLOSE_WAIT", "CLOSING", "LAST_ACK",
		"TIME_WAIT"
	};

	synth_text_addf(t, "connections_opened: %lu\n", kTcpStats.connections_opened);
	synth_text_addf(t, "connections_refused: %lu\n", kTcpStats.connections_refused);
	synth_text_addf(t, "connect_timeouts: %lu\n", kTcpStats.connect_timeouts);
	synth_text_addf(t, "connections_reaped: %lu\n", kTcpStats.connections_reaped);
	synth_text_addf(t, "resets_received: %lu\n", kTcpStats.resets_received);
	synth_text_addf(t, "connections_accepted: %lu\n", kTcpStats.connections_accepted);
	synth_text_addf(t, "syns_dropped_full: %lu\n", kTcpStats.syns_dropped_full);
	synth_text_addf(t, "passive_buffered: %lu\n", kTcpStats.passive_buffered);
	synth_text_addf(t, "passive_buffer_limit: %u\n", TCP_PASSIVE_BUFFER_LIMIT);
	synth_text_addf(t, "syns_dropped_storage: %lu\n", kTcpStats.syns_dropped_storage);
	synth_text_addf(t, "segments_in: %lu\n", kTcpStats.segments_in);
	synth_text_addf(t, "segments_out: %lu\n", kTcpStats.segments_out);
	synth_text_addf(t, "retransmits: %lu\n", kTcpStats.retransmits);
	synth_text_addf(t, "fast_retransmits: %lu\n", kTcpStats.fast_retransmits);
	synth_text_addf(t, "window_probes: %lu\n", kTcpStats.window_probes);
	synth_text_addf(t, "tx_local_drops: %lu\n", kTcpStats.tx_local_drops);
	synth_text_addf(t, "rtt_samples: %lu\n", kTcpStats.rtt_samples);
	synth_text_addf(t, "out_of_order_held: %lu\n", kTcpStats.out_of_order_held);
	synth_text_addf(t, "out_of_order_dropped: %lu\n", kTcpStats.out_of_order_dropped);
	synth_text_addf(t, "duplicates_dropped: %lu\n", kTcpStats.duplicates_dropped);
	synth_text_addf(t, "ack_delays: %lu\n", kTcpStats.ack_delays);
	synth_text_addf(t, "ack_delay_timeouts: %lu\n", kTcpStats.ack_delay_timeouts);
	synth_text_addf(t, "heap_moves: %lu\n", kTcpStats.heap_moves);
	synth_text_addf(t, "bad_checksum: %lu\n", kTcpStats.bad_checksum);
	synth_text_addf(t, "no_connection: %lu\n", kTcpStats.no_connection);

	// tcp_poll's discipline for READING — the list lock across the walk,
	// each conn's own lock for its fields — and NO FORMATTING under
	// either: synth_text_addf grows its buffer by kmalloc/copy/kfree, and
	// the list lock is irqsave, so rendering the table inside it held
	// interrupts off on this core for the whole render while every TCP
	// user on the other cores spun on the lock (Codex, PR #46). So the
	// walk fills a row-snapshot array — one bounded kmalloc, sized by the
	// count just taken — and the formatting runs after both locks are
	// gone.
	struct tcp_row
	{
		uint32_t peer_ip;
		uint16_t peer_port;
		uint16_t local_port;
		uint32_t state;
		uint16_t mss;
		uint32_t win;          // the peer's window, after its shift — past 16 bits when it scales
		uint32_t buf_used;
		uint64_t rx, tx, rexmit, ooo, held;
		uint32_t rto_ms, srtt_ms;
		uint32_t inflight, sndq, cwnd;
		bool     detached, zwin, rst;
	};

	// The snapshot lives in PAGE-SIZED CHUNKS, linked, never one array.
	// The allocator does not fail — exhaustion is a panic, by name
	// (allocator.c) — so "what if kmalloc returns NULL" is not the
	// question; "how big a contiguous block does cat'ing this file
	// demand" is. One array sized by the count is ~1MB at the full
	// ephemeral range, the largest single request in sysfs and, on a
	// fragmented map, the request likeliest to be the one that finds no
	// free block (Codex, PR #46). A chunk is one page — the size class
	// the renderer's own buffer growth asks for — so the snapshot risks
	// nothing the file's text does not already.
	//
	// Chunks are allocated between the census and the copy, under no
	// lock; a list that grew in that gap overflows the chunks, and the
	// overflow is REPORTED, not silently cropped.
	struct tcp_row_chunk
	{
		struct tcp_row_chunk *next;
		struct tcp_row rows[(PAGE_SIZE - sizeof(void *)) / sizeof(struct tcp_row)];
	};
	const uint32_t rows_per_chunk = sizeof(((struct tcp_row_chunk *)0)->rows) / sizeof(struct tcp_row);

	uint64_t lf = spinlock_acquire_irqsave(&kTcpListLock);
	uint32_t count = 0;
	for (tcp_conn_t *c = kTcpConnList; c != NULL; c = c->next)
		count++;
	spinlock_release_irqrestore(&kTcpListLock, lf);

	struct tcp_row_chunk *chunks = NULL, **link = &chunks;
	uint32_t capacity = 0;
	while (capacity < count)
	{
		struct tcp_row_chunk *ch = kmalloc(sizeof(*ch));
		*link = ch;
		link = &ch->next;
		capacity += rows_per_chunk;
	}

	lf = spinlock_acquire_irqsave(&kTcpListLock);
	uint32_t n = 0, omitted = 0;
	struct tcp_row_chunk *fill = chunks;
	for (tcp_conn_t *c = kTcpConnList; c != NULL; c = c->next)
	{
		if (n >= capacity)
		{
			omitted++;
			continue;
		}
		if (n > 0 && n % rows_per_chunk == 0)
			fill = fill->next;
		struct tcp_row *r = &fill->rows[n % rows_per_chunk];
		n++;
		uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
		r->peer_ip    = c->peer_ip;
		r->peer_port  = c->peer_port;
		r->local_port = c->local_port;
		r->state      = (uint32_t)c->state;
		r->mss        = c->snd_mss;
		r->win        = c->snd_wnd;
		r->buf_used   = c->rcv_count;
		r->rx         = c->rx_bytes;
		r->tx         = c->tx_bytes;
		r->rexmit     = c->retransmits;
		r->ooo        = c->out_of_order_dropped;
		r->held       = c->out_of_order_held;
		// THE TIMER IN FORCE, not the estimator's answer: after a timeout
		// rto_ticks is the doubled value the next deadline will use and
		// stays so until the peer acknowledges new data, while c->rto is
		// what the last sample said. A row reading the estimator during a backoff
		// experiment would show 200 while the deadline was 800 (Codex, PR
		// #62).
		r->rto_ms     = (c->rto_backed_off ? c->rto_ticks : c->rto) * 1000u / TICKS_PER_SECOND;
		r->srtt_ms    = (c->srtt_x8 >> 3) * 1000u / TICKS_PER_SECOND;
		// Submission flight includes SYN/FIN sequence units; sndq is
		// ring bytes, including those waiting behind the window. Flight
		// stays visible while a retransmission cursor walks it again.
		r->inflight   = c->snd_max - c->snd_una;
		r->sndq       = c->snd_count;
		r->cwnd       = c->cwnd;
		r->detached   = c->detached;
		r->zwin       = c->zero_window;
		r->rst        = c->reset;
		spinlock_release_irqrestore(&c->lock, irqflags);
		}
	spinlock_release_irqrestore(&kTcpListLock, lf);

	// The announced ports (SERVERS.md § 1): copied out under the lock like
	// the rows above, formatted after it. `pending` is half-open plus
	// queued-unread against the backlog; a rising `dropped` beside a full
	// `pending` is a listener nobody reads, or a flood.
	struct listener_row { uint16_t port; uint32_t ip, pending; uint64_t accepted, dropped; };
	struct listener_row lrows[16];
	uint32_t ln = 0, lomitted = 0;
	lf = spinlock_acquire_irqsave(&kTcpListLock);
	for (tcp_listener_t *l = kTcpListenerList; l != NULL; l = l->next)
	{
		if (ln >= sizeof(lrows) / sizeof(lrows[0]))
		{
			lomitted++;
			continue;
		}
		spinlock_acquire(&l->lock);
		lrows[ln].port = l->port;
		lrows[ln].ip = l->ip;
		lrows[ln].pending = l->pending;
		lrows[ln].accepted = l->accepted;
		lrows[ln].dropped = l->syns_dropped;
		spinlock_release(&l->lock);
		ln++;
	}
	spinlock_release_irqrestore(&kTcpListLock, lf);
	synth_text_addf(t, "listeners: %u\n", ln + lomitted);
	if (ln > 0)
	{
		// The address is the LAST column so the earlier ones keep their
		// positions: `*` for every address, else the loopback address the
		// door was opened on.
		synth_text_addf(t, "# port state pending backlog accepted dropped address\n");
		for (uint32_t i = 0; i < ln; i++)
		{
			if (lrows[i].ip == 0)
				synth_text_addf(t, "%u LISTEN %u %u %lu %lu *\n", lrows[i].port, lrows[i].pending,
				                (uint32_t)TCP_LISTEN_BACKLOG, lrows[i].accepted, lrows[i].dropped);
			else
				synth_text_addf(t, "%u LISTEN %u %u %lu %lu %u.%u.%u.%u\n", lrows[i].port,
				                lrows[i].pending, (uint32_t)TCP_LISTEN_BACKLOG, lrows[i].accepted,
				                lrows[i].dropped, NET_IPV4_OCTETS(lrows[i].ip));
		}
	}

	synth_text_addf(t, "connections: %u\n", n + omitted);
	if (n > 0)
	{
		synth_text_addf(t, "# local peer state mss win buf rx_bytes tx_bytes rexmit ooo held rto_ms srtt_ms inflight sndq cwnd flags\n");
		struct tcp_row_chunk *ch = chunks;
		for (uint32_t i = 0; i < n; i++)
		{
			if (i > 0 && i % rows_per_chunk == 0)
				ch = ch->next;
			struct tcp_row *r = &ch->rows[i % rows_per_chunk];

			// `win` is the PEER's advertised window — the term of
			// throughput = window/RTT that tcp.c's TCPRX trace watches
			// from the other direction. `buf` is our side of the same
			// bargain: how full the receive ring the peer is throttled
			// by. `zwin` in flags means we have told them to stop.
			// `rst` is what separates a morgue row that was REFUSED or
			// reset from one that timed out or ended politely — the
			// same split dial reports to its caller, readable after
			// the fact. Comma-joined by hand; "-" when nothing is set.
			char flags[16];
			size_t fl = 0;
			if (r->detached) { flags[fl++] = 'd'; flags[fl++] = 'e'; flags[fl++] = 't'; }
			if (r->zwin)
			{
				if (fl) flags[fl++] = ',';
				flags[fl++] = 'z'; flags[fl++] = 'w'; flags[fl++] = 'i'; flags[fl++] = 'n';
			}
			if (r->rst)
			{
				if (fl) flags[fl++] = ',';
				flags[fl++] = 'r'; flags[fl++] = 's'; flags[fl++] = 't';
			}
			if (fl == 0)
				flags[fl++] = '-';
			flags[fl] = '\0';

			synth_text_addf(t, "%u %u.%u.%u.%u:%u %s %u %u %u/%u %lu %lu %lu %lu %lu %u %u %u %u %u %s\n",
			                (unsigned)r->local_port,
			                NET_IPV4_OCTETS(r->peer_ip), (unsigned)r->peer_port,
			                r->state < (sizeof(kTcpStateNames) / sizeof(kTcpStateNames[0]))
			                    ? kTcpStateNames[r->state] : "?",
			                (unsigned)r->mss, (unsigned)r->win,
			                (unsigned)r->buf_used, (unsigned)TCP_RCV_BUF,
			                r->rx, r->tx, r->rexmit, r->ooo, r->held, r->rto_ms, r->srtt_ms,
			                (unsigned)r->inflight, (unsigned)r->sndq, (unsigned)r->cwnd, flags);
		}
	}
	if (omitted > 0)
		// The count above is the live list; the rows are the census's.
		// Connections dialed between the two overflowed the chunks, and
		// saying so beats a table that looks complete and is not.
		synth_text_addf(t, "# rows omitted: %u (dialed after the snapshot was sized)\n", omitted);

	while (chunks != NULL)
	{
		struct tcp_row_chunk *next = chunks->next;
		kfree(chunks);
		chunks = next;
	}
}

// net/knet — the drainer thread and the doorbell it parks on (DOORBELL.md).
// The numbers a person reads when a transfer is slower than the wire: how
// often the drainer woke, how many drain rounds those wakes took, how often
// its budget ran out while a round was still moving (so it rang itself to
// come back and check), and the longest single wake. The bell's own tally
// says who rang: `rings` counts every ring
// (interrupt handlers and the tick alike), `wakes` the ones that found the
// thread parked and relinked it — the rest found it already awake.
static void sys_gen_net_knet(synth_text_t *t)
{
	synth_text_addf(t, "thread: %s\n", kKnetTask != NULL ? "running" : "none (networking disabled)");
	synth_text_addf(t, "mode: %s\n", kNetPoll ? "tick-driven (NETPOLL)" : "doorbell");
	synth_text_addf(t, "wakes: %lu\n", kKnetWakes);
	synth_text_addf(t, "drain_rounds: %lu\n", kKnetDrainRounds);
	synth_text_addf(t, "budget_exhausted: %lu\n", kKnetBudgetExhausted);
	synth_text_addf(t, "wake_cycles_max: %lu\n", kKnetWakeCyclesMax);
	// How long rings waited to be answered (knet.h), in microseconds, over
	// the rings that were timed (stamped on knet's own core) and split by
	// what they waited on: `wake_latency_*` is the scheduler (the park had
	// slept), `response_latency_*` is a running loop coming round (the ring
	// landed mid-drain; the loop's work plus any preemption of it). A NIC's
	// rx_overruns climbing beside wake late_10ms says a parked drainer was
	// scheduled too late; beside response late_10ms, that a running one
	// took that long to come round.
	uint64_t per_us = kCPUCyclesPerSecond / 1000000;
	if (per_us == 0)
		per_us = 1;
	synth_text_addf(t, "wake_latency_samples: %lu\n", kKnetWakeLatencySamples);
	synth_text_addf(t, "wake_latency_max_us: %lu\n", kKnetWakeLatencyMax / per_us);
	synth_text_addf(t, "wake_latency_avg_us: %lu\n",
	                kKnetWakeLatencySamples != 0
	                    ? (kKnetWakeLatencyTotal / per_us) / kKnetWakeLatencySamples : 0);
	synth_text_addf(t, "wake_latency_late_1ms: %lu\n", kKnetWakeLatencyLate1ms);
	synth_text_addf(t, "wake_latency_late_10ms: %lu\n", kKnetWakeLatencyLate10ms);
	synth_text_addf(t, "response_latency_samples: %lu\n", kKnetResponseLatencySamples);
	synth_text_addf(t, "response_latency_max_us: %lu\n", kKnetResponseLatencyMax / per_us);
	synth_text_addf(t, "response_latency_late_10ms: %lu\n", kKnetResponseLatencyLate10ms);
	synth_text_addf(t, "bell_rings: %lu\n", kNetDoorbell.rings);
	synth_text_addf(t, "bell_wakes: %lu\n", kNetDoorbell.wakes);
	synth_text_addf(t, "bell_rung_runnable: %lu\n", kNetDoorbell.rung_runnable);
	// lo's queue, which knet drains beside the cards (loopback.h). A
	// depth_max near slots means a sender outran the drainer; dropped_full
	// is what that cost, in segments TCP had to send again.
	if (kNetLoopback != NULL)
	{
		loopback_stats_t lo;
		loopback_get_stats(&lo);
		synth_text_addf(t, "lo: queued %lu delivered %lu dropped_full %lu depth %u depth_max %u slots %u\n",
		                lo.queued, lo.delivered, lo.dropped_full, lo.depth, lo.depth_max, lo.slots);
	}
	// Every bell in the registry, for the day there is a second daemon on
	// one — async NVMe is the named next customer.
	for (uint32_t i = 0; i < doorbell_count(); i++)
	{
		doorbell_t *db = doorbell_at(i);
		if (db == NULL)
			continue;
		synth_text_addf(t, "bell %s: rings %lu wakes %lu rung_runnable %lu\n",
		                db->name != NULL ? db->name : "?", db->rings, db->wakes, db->rung_runnable);
	}
}

// net/<card> — one registered NIC: what it is, whether the wire is good, and
// what has actually moved through it.
static void sys_gen_net_card(synth_text_t *t, uint32_t index)
{
	net_device_t *d = kNetDevices[index];
	if (d == NULL)
		return;

	synth_text_addf(t, "name: %s\n", d->name);
	// Both optional by contract (net_device.h): a device with no part number
	// omits the line rather than inventing one. virtio-net is a contract, not
	// a chip, and saying so by silence is more honest than "unknown".
	if (d->model != NULL)
		synth_text_addf(t, "model: %s\n", d->model);
	if (d->location[0] != '\0')
		synth_text_addf(t, "location: %s\n", d->location);

	synth_text_addf(t, "mac: %02x:%02x:%02x:%02x:%02x:%02x\n",
	                d->mac[0], d->mac[1], d->mac[2], d->mac[3], d->mac[4], d->mac[5]);
	synth_text_addf(t, "mtu: %u\n", d->mtu);
	// Speed/duplex when the card knows them (link_mbps 0 = unknown: virtio has
	// no wire, and a link word a driver cannot decode is still a link). Same
	// silence-over-guessing contract as model and location — and the whole
	// reason those fields moved onto the seam, since until 2026-08-20 the
	// e1000 knew its speed and had nowhere to say it.
	if (d->link_up && d->link_mbps != 0)
		synth_text_addf(t, "link: up, %u/%s\n", d->link_mbps,
		                d->full_duplex ? "full" : "half");
	else
		synth_text_addf(t, "link: %s\n", d->link_up ? "up" : "down");
	// The register behind that line, verbatim, when the driver has one
	// (net_device.h): the number to read against the chip's datasheet when
	// "up, 100/full" is not the answer anyone expected.
	if (d->link_raw[0] != '\0')
		synth_text_addf(t, "link_raw: %s\n", d->link_raw);

	// Does this card carry the machine's one address? kNetDevices[0] does:
	// syscall dial hands it to tcp/udp/icmp_conn_dial, and kernel_init hands
	// it to dhcp_start — "kNetDevices[0] is the NIC the stack dials", in
	// kernel.c's own words. That makes registration ORDER load-bearing, which
	// is exactly the sort of thing a person deserves to read rather than
	// deduce, especially on a machine with two cards in it.
	synth_text_addf(t, "carries_address: %s\n", index == 0 ? "yes" : "no");

	synth_text_addf(t, "tx_frames: %lu\n", d->tx_frames);
	synth_text_addf(t, "tx_bytes: %lu\n", d->tx_bytes);
	synth_text_addf(t, "tx_errors: %lu\n", d->tx_errors);
	synth_text_addf(t, "rx_frames: %lu\n", d->rx_frames);
	synth_text_addf(t, "rx_bytes: %lu\n", d->rx_bytes);
	synth_text_addf(t, "rx_errors: %lu\n", d->rx_errors);
	// TWO drop reasons, kept apart because they accuse different things:
	// no-handler means frames arrived before the stack claimed RX (a boot
	// ordering story), too-big means the wire carried something longer than
	// NET_FRAME_MAX (counted, never truncated — net_device.h's rule).
	synth_text_addf(t, "rx_dropped_no_handler: %lu\n", d->rx_dropped_no_handler);
	synth_text_addf(t, "rx_dropped_too_big: %lu\n", d->rx_dropped_too_big);
	// The card ran out of ring and dropped frames (net_device.h): the number
	// that says a download's pauses are the drainer arriving late, read
	// beside /sys/net/knet's wake_latency_late_10ms.
	synth_text_addf(t, "rx_overruns: %lu\n", d->rx_overruns);
}

// cpu/<n>/time — one core's slice of the CPU-time ledger (/proc/cores' whole
// table until 2026-08-12, split per-core when it moved to the machine's tree).
//
// A coherent core tuple partitions committed time into user, system, idle
// and scheduler spans. The per-core sequence protects the copy across
// another core's short charge; no remote/local TSC subtraction is needed.
static void sys_gen_cpu_time(synth_text_t *t, uint32_t core)
{
	// Settle-on-read: every core charges its in-flight span (locally, own
	// TSC) before we render — so the books are never staler than this IPI
	// round-trip, and tickless mode's lumpy settlement can't staircase a
	// reader. Rate-limited inside (once per tick), so top's sweep across
	// all N core files pays once.
	mpAcctSettleAll();

	core_local_storage_t *cls = get_core_local_storage_for_core(core);
	if (cls == NULL)
		return;
	accounting_core_cycles_t cycles;
	if (accounting_read_core(cls, &cycles))
	{
		// Round the disjoint buckets first. A remainder derived from
		// separately rounded totals can decrease while its raw cycles grow.
		uint64_t idle = sys_cycles_to_us(cycles.idle);
		uint64_t sched = sys_cycles_to_us(cycles.sched);
		uint64_t user = sys_cycles_to_us(cycles.user);
		uint64_t system = sys_cycles_to_us(cycles.system);
		uint64_t busy = user + system;
		uint64_t total = busy + idle + sched;
		synth_text_addf(t, "total_us: %lu\n", total);
		synth_text_addf(t, "busy_us: %lu\n", busy);
		synth_text_addf(t, "idle_us: %lu\n", idle);
		synth_text_addf(t, "sched_us: %lu\n", sched);
		synth_text_addf(t, "user_us: %lu\n", user);
		synth_text_addf(t, "system_us: %lu\n", system);
		return;
	}

	// An empty report marks a bounded coherent-read failure. Rendering a
	// mixture of raw counters here can create a plausible but false delta.
}

// cpu/<n>/state — its APIC ID and the scheduling bits, raw. This file exists because of a core
// that spent thirteen hours struck off the P5's schedule while every
// instrument we owned needed that core's cooperation to say so (2026-08-11).
// These are plain globals in the shared upper half: reading them cross-core
// is free, always safe, and needs nothing from the core being asked — the
// NMI answers WHY a core is stuck; this file answers WHETHER, for the price
// of a cat.
//
// DELIBERATELY NO SETTLE, no IPI, no side effects of any kind: the machinery
// a settle rides is exactly the machinery this file exists to diagnose, and
// the reader most likely to be here is standing over a half-broken machine.
//
// NO LAPIC FIELDS, and that is physics, not laziness: LAPIC registers are
// core-local MMIO — the same address read here answers about the ASKING
// core (nmi_probe.c documents the rule). The target's LAPIC truth is only
// capturable standing on the target, which is the probe file's job.
static void sys_gen_cpu_state(synth_text_t *t, uint32_t core)
{
	core_local_storage_t *cls = get_core_local_storage_for_core(core);

	synth_text_addf(t, "cpu: %u\n", core);
	// The hardware's name for this CPU: what CPUID reports to a program
	// running on it, so ring 3 can turn that answer into a CPU number.
	synth_text_addf(t, "apic: %u\n", kCPUs[core].apic.id);
	// The three bits that can each strike a core off the roster alone
	// (nmi_probe.h walks through the three disappearances in_scheduler
	// causes). in_scheduler STUCK at 1 was the leading hypothesis for the
	// P5 wedge — this line is that hypothesis testable in four keystrokes.
	synth_text_addf(t, "in_scheduler: %u\n", mp_inScheduler[core] ? 1 : 0);
	synth_text_addf(t, "settle_ack: %u\n", mp_acctSettleAck[core] ? 1 : 0);
	synth_text_addf(t, "scheduler_enabled: %u\n", mp_schedulerEnabled[core] ? 1 : 0);
	synth_text_addf(t, "last_iretq_rip: 0x%016lx\n", mp_lastIretqRIP[core]);
	if (cls != NULL)
	{
		synth_text_addf(t, "current_thread: 0x%016lx\n", (uint64_t)cls->currentThread);
		synth_text_addf(t, "current_task: 0x%016lx\n", (uint64_t)cls->task);
		// The core's own last bookkeeping stamp, raw TSC. Frozen across two
		// reads = the core has stopped keeping books ("parked" in top's
		// vocabulary). Compare successive reads of THIS field, not against
		// the asker's clock — remote-TSC arithmetic is the trap the time
		// generator's comment warns about.
		synth_text_addf(t, "last_settle_tsc: %lu\n", cls->acctLastDispatchTSC);
	}
}

// cpu/<n>/probe (READ) — the last NMI snapshot, rendered through the same
// formatter the wire report uses (nmi_probe_render — one formatter, zero
// drift). Reading never fires anything: no snapshot is an answer too.
static void sys_cpu_probe_line(void *ctx, const char *line)
{
	synth_text_addf((synth_text_t *)ctx, "%s", line);
}

static void sys_gen_cpu_probe(synth_text_t *t, uint32_t core)
{
	const nmi_probe_snapshot_t *s = nmi_probe_last(core);
	if (s == NULL)
	{
		synth_text_addf(t, "no snapshot for CPU %u — write \"probe\" here to fire a diagnostic NMI\n", core);
		return;
	}
	nmi_probe_render(s, sys_cpu_probe_line, t);
}

// ── File operations ─────────────────────────────────────────────────────────

// Ordinary nodes own rendered snapshots. Probe handles also carry a target;
// clipboard handles hold an entry or pending copy. Appearance writers issue
// complete publication commands and do not accumulate bytes at close.
typedef enum
{
	SYS_HANDLE_SNAPSHOT = 0,   // the ordinary case: text generated at open
	SYS_HANDLE_MOUSE_WRITE,
	SYS_HANDLE_MEDIAKEYS_WRITE,   // /sys/mediakeys opened "w" — each line is a press
	SYS_HANDLE_GUI_WRITE,         // /sys/gui opened "w" — each line sets the frame clock's dial
	SYS_HANDLE_APPEARANCE_WRITE,
	SYS_HANDLE_DECORATIONS_WRITE,
	SYS_HANDLE_BOOTKERNEL,     // immutable ELF kept alive by the boot mapping
	SYS_HANDLE_CLIPREAD,       // /sys/clipboard opened "r" — holds a ref
	SYS_HANDLE_CLIPWRITE,      // /sys/clipboard opened "w" — holds a pending
	SYS_HANDLE_FONTWRITE,      // /sys/console/font opened "w" — holds an image
	SYS_HANDLE_BTWRITE,        // Bluetooth commands assembled until close
} sys_handle_kind_t;

typedef struct
{
	synth_snapshot_t snap;   // MUST be first — the generic fops see only this
	                         // head, and close frees the whole struct by it
	bool     is_probe;       // writes to this handle fire the NMI
	uint32_t core;           // ...at this core

	// The clipboard's private state. A CLIPREAD handle points snap.data
	// straight AT the entry's immutable bytes — zero copy, even at 16MB — and
	// the generic read/seek/tell then work unmodified, because an immutable
	// ref-held entry is exactly what a snapshot is. Only close differs: it
	// must release the reference instead of kfree'ing the bytes out from
	// under the store (see sys_close).
	sys_handle_kind_t kind;
	snarf_entry_t    *entry;     // CLIPREAD: the entry this handle is reading
	snarf_pending_t  *pending;   // CLIPWRITE: the copy being accumulated
	decoration_pending_t *decoration;
	console_font_pending_t *font; // FONTWRITE: the image being accumulated
	// One writer at a time in the command being assembled below (bt_* and
	// mk_*): two threads may write one handle at once, and a length checked
	// by one and advanced by the other indexes past the buffer.
	spinlock_t cmd_lock;
	char bt_command[64];
	bool bt_connection;
	uint8_t bt_length;
	bool bt_refused;
	char mk_line[32];         // MEDIAKEYS_WRITE and GUI_WRITE: the line so far
	uint8_t mk_length;
	bool mk_refused;          // the line outgrew mk_line: refused at its newline
} sys_file_handle_t;

static int sys_open(vfs_file_t **vfs_file, const char *path, const char *mode,
                    vfs_filesystem_t *vfs_fs)
{
	sys_path_t sp;

	sys_parse_path(path, &sp);

	// Writable nodes opt in here; append and combined read/write modes have
	// no contract for these command or immutable-snapshot interfaces.
	bool is_probe = (sp.type == SYS_NODE_CPUFILE && strcmp(sp.name, "probe") == 0);
	bool is_clip  = (sp.type == SYS_NODE_CLIPFILE);
	bool is_decoration = (sp.type == SYS_NODE_DECORATIONS);
	bool is_mouse = (sp.type == SYS_NODE_MOUSE);
	bool is_mediakeys = (sp.type == SYS_NODE_MEDIAKEYS);
	bool is_appearance = (sp.type == SYS_NODE_APPEARANCE);
	bool is_font = (sp.type == SYS_NODE_CONSOLEFONT);
	bool is_bt = (sp.type == SYS_NODE_BTSCAN || sp.type == SYS_NODE_BTCONNECTION);
	bool is_gui = (sp.type == SYS_NODE_GUIFILE);
	if (mode == NULL || mode[0] == '\0' || mode[1] != '\0' || (mode[0] != 'r' && mode[0] != 'w'))
		return -1;
	if (mode[0] == 'w' && !is_probe && !is_clip && !is_appearance && !is_font && !is_decoration && !is_bt && !is_mouse
	    && !is_mediakeys && !is_gui)
		return -1;

	if (sp.type == SYS_NODE_BOOTKERNEL)
	{
		if (!kKernelFileAddress || !kKernelFileSize)
			return -1;
		synth_text_t empty = {0};
		sys_file_handle_t *h = synth_snapshot_publish(vfs_file, &empty, path, vfs_fs,
		                                               sizeof(*h), FILETYPE_SYSFILE);
		if (!h)
			return -1;
		h->kind = SYS_HANDLE_BOOTKERNEL;
		h->snap.data = (char *)kKernelFileAddress;
		h->snap.size = kKernelFileSize;
		return 0;
	}

	// /sys/gui written: the frame clock's lines (gui_frame_clock_command:
	// the reservation's dial, and the stall tripwire's proof). Read, it is
	// the report below, like any snapshot.
	if (is_gui && mode[0] == 'w')
	{
		synth_text_t text = {0};
		sys_file_handle_t *gh = synth_snapshot_publish(vfs_file, &text, path, vfs_fs,
		                                              sizeof(sys_file_handle_t), FILETYPE_SYSFILE);
		if (gh == NULL)
			return -1;
		gh->kind = SYS_HANDLE_GUI_WRITE;
		return 0;
	}

	// Read: the report. Write: `press <key>` lines (sys_line_write),
	// and anyone may write them, as anyone may write /dev/audioctl.
	if (is_mediakeys)
	{
		synth_text_t text = {0};
		if (mode[0] == 'r')
		{
			if (!synth_text_init(&text, SYS_MEDIAKEYS_TEXT_BYTES)) return -1;
			text.len = media_keys_report(text.buf, text.cap);
		}
		sys_file_handle_t *mh = synth_snapshot_publish(vfs_file, &text, path, vfs_fs,
		                                              sizeof(sys_file_handle_t), FILETYPE_SYSFILE);
		if (mh == NULL)
			return -1;
		if (mode[0] == 'w')
			mh->kind = SYS_HANDLE_MEDIAKEYS_WRITE;
		return 0;
	}

	if (is_bt || sp.type == SYS_NODE_BTDEVICES) {
		synth_text_t text = {0};
		if (mode[0] == 'r') {
			if (!synth_text_init(&text, BT_SCAN_TEXT_BYTES)) return -1;
			text.len = xhci_bluetooth_read(text.buf, text.cap,
			    sp.type == SYS_NODE_BTCONNECTION ? 2 : sp.type == SYS_NODE_BTDEVICES ? 1 : 0);
		}
		sys_file_handle_t *h = synth_snapshot_publish(vfs_file, &text, path, vfs_fs,
		    sizeof(sys_file_handle_t), FILETYPE_SYSFILE);
		if (!h) return -1;
		if (mode[0] == 'w') h->kind = SYS_HANDLE_BTWRITE;
		h->bt_connection = sp.type == SYS_NODE_BTCONNECTION;
		return 0;
	}

	// The console's face. A reader gets the status text as an ordinary
	// snapshot; a writer gets an empty handle that owns the image it is about
	// to be given, the clipboard writer's arrangement and for its reason — a
	// half-written font must never reach the glass, so nothing is judged
	// until close.
	if (is_font)
	{
		synth_text_t text = {0};
		console_font_pending_t *font = NULL;
		if (mode[0] == 'r')
		{
			if (!synth_text_init(&text, 512)) return -1;
			text.len = console_font_status(text.buf, text.cap);
		}
		else if ((font = console_font_begin()) == NULL)
			return -1;

		sys_file_handle_t *fh = synth_snapshot_publish(vfs_file, &text, path, vfs_fs,
		                                              sizeof(sys_file_handle_t),
		                                              FILETYPE_SYSFILE);
		if (fh == NULL)
		{
			// The open is failing: the caller never gets a handle and never
			// writes a byte, so there is nothing to judge. Discard, not submit.
			console_font_discard(font);
			return -1;
		}
		if (mode[0] == 'w')
		{
			fh->kind = SYS_HANDLE_FONTWRITE;
			fh->font = font;
		}
		return 0;
	}

	if (is_decoration) {
		synth_text_t text = {0};
		decoration_pending_t *pending = NULL;
		if (mode[0] == 'r') {
			if (!synth_text_init(&text, OS64_DECOR_STATUS_MAX)) return -1;
			int n = decorations_status(text.buf, text.cap);
			if (n < 0) { kfree(text.buf); return -1; }
			text.len = (size_t)n;
		} else if (!(pending = decorations_begin())) return -1;
		sys_file_handle_t *dh = synth_snapshot_publish(vfs_file, &text, path, vfs_fs,
			sizeof(sys_file_handle_t), FILETYPE_SYSFILE);
		if (!dh) { decorations_discard(pending); return -1; }
		if (pending) { dh->kind = SYS_HANDLE_DECORATIONS_WRITE; dh->decoration = pending; }
		return 0;
	}

	if (is_mouse) {
        synth_text_t text={0};
        if(mode[0]=='r') {
            if(!synth_text_init(&text,sizeof(os64_mouse_snapshot_t))) return -1;
            int n=input_mouse_snapshot(text.buf,text.cap);
            if(n<0) { kfree(text.buf); return -1; }
            text.len=(size_t)n;
        }
        sys_file_handle_t *h=synth_snapshot_publish(vfs_file,&text,path,vfs_fs,
            sizeof(sys_file_handle_t),FILETYPE_SYSFILE);
        if(!h) return -1;
        if(mode[0]=='w') h->kind=SYS_HANDLE_MOUSE_WRITE;
        return 0;
    }

	if (is_appearance)
	{
		synth_text_t text = {0};
		if (mode[0] == 'r') {
			if (!synth_text_init(&text, OS64_APPEARANCE_MAX)) return -1;
			int n = appearance_snapshot(text.buf, text.cap);
			if (n < 0) { kfree(text.buf); return -1; }
			text.len = (size_t)n;
		}
		sys_file_handle_t *ah = synth_snapshot_publish(vfs_file, &text, path, vfs_fs,
		                                              sizeof(sys_file_handle_t),
		                                              FILETYPE_SYSFILE);
		if (!ah) return -1;
		if (mode[0] == 'w') ah->kind = SYS_HANDLE_APPEARANCE_WRITE;
		return 0;
	}

	// The clipboard is served from the store, not from generated text, so it
	// leaves the generator ladder below entirely. Both directions publish a
	// handle with NO snapshot buffer of their own: the reader borrows the
	// entry's bytes, the writer has nothing to read yet.
	if (is_clip)
	{
		synth_text_t empty = { 0 };   // no allocation: publish takes it as-is

		snarf_entry_t   *entry   = NULL;
		snarf_pending_t *pending = NULL;

		if (mode[0] == 'w')
		{
			pending = clipboard_begin();
			if (pending == NULL)
				return -1;
		}
		else
		{
			// NULL is not a failure — it is an empty clipboard, which reads
			// as an empty file. `cat /sys/clipboard` before anyone has ever
			// copied prints nothing and exits 0, exactly like an empty file.
			entry = clipboard_acquire();
		}

		sys_file_handle_t *ch = synth_snapshot_publish(vfs_file, &empty, path, vfs_fs,
		                                              sizeof(sys_file_handle_t),
		                                              FILETYPE_SYSFILE);
		if (ch == NULL)
		{
			// Publish failed after we had already taken the store's word for
			// it — hand both back rather than leaking an entry reference.
			//
			// DISCARD, not seal. The open is about to fail, so the caller
			// never gets a handle and never writes a byte; sealing here would
			// publish the empty pending as the newest snarf and throw away
			// whatever the user had copied — an allocation failure inside a
			// failed `open("/sys/clipboard","w")` erasing the clipboard is a
			// bad trade for anyone. (Codex review, 2026-08-22.)
			clipboard_discard(pending);
			clipboard_release(entry);
			return -1;
		}

		ch->kind    = (mode[0] == 'w') ? SYS_HANDLE_CLIPWRITE : SYS_HANDLE_CLIPREAD;
		ch->entry   = entry;
		ch->pending = pending;
		if (entry != NULL)
		{
			// Point the snapshot head at the entry's immutable bytes. Nothing
			// is copied; the reference taken above is what keeps them alive.
			ch->snap.data = (char *)entry->bytes;
			ch->snap.size = entry->length;
		}
		return 0;
	}

	sys_pci_view_t v;
	if (sp.type == SYS_NODE_PCIFILE)
	{
		if (!sys_pci_find(sp.pci_key, &v))
			return -1;
	}
	else if (sp.type != SYS_NODE_CPUCOUNT && sp.type != SYS_NODE_CPUWAITS && sp.type != SYS_NODE_CPUFILE
	         && sp.type != SYS_NODE_CACHEFILE && sp.type != SYS_NODE_LOGFILE
	         && sp.type != SYS_NODE_GUIFILE && sp.type != SYS_NODE_NETIP
	         && sp.type != SYS_NODE_NETDHCP && sp.type != SYS_NODE_NETTCP
	         && sp.type != SYS_NODE_NETKNET && sp.type != SYS_NODE_NETWIFI
	         && sp.type != SYS_NODE_NETCARD
	         && sp.type != SYS_NODE_SHLIBFILE && sp.type != SYS_NODE_CONFFILE
	         && sp.type != SYS_NODE_USBFILE && sp.type != SYS_NODE_AUDIOFILE
	         && sp.type != SYS_NODE_MOUNTSFILE && sp.type != SYS_NODE_BLOCKFILE
	         && sp.type != SYS_NODE_OPENFILESFILE && sp.type != SYS_NODE_RANDOMFILE
	         && sp.type != SYS_NODE_ACPIFILE
	         && sp.type != SYS_NODE_MEMFRAMES && sp.type != SYS_NODE_MEMLEDGER
	         && sp.type != SYS_NODE_MEMREAP && sp.type != SYS_NODE_MEMSHOOTDOWN
	         && sp.type != SYS_NODE_MEMUSERCOPY)
		return -1;   // directories go through dops; everything else is not a file

	synth_text_t text;
	if (!synth_text_init(&text, 512))
		return -1;

	if (sp.type == SYS_NODE_PCIFILE)
		sys_gen_pci_device(&text, &v);
	else if (sp.type == SYS_NODE_CACHEFILE)
		sys_gen_cache(&text);
	else if (sp.type == SYS_NODE_LOGFILE)
		sys_gen_log(&text);
	else if (sp.type == SYS_NODE_GUIFILE)
		sys_gen_gui(&text);
	else if (sp.type == SYS_NODE_SHLIBFILE)
		sys_gen_shlib(&text);
	else if (sp.type == SYS_NODE_USBFILE)
		sys_gen_usb(&text);
	else if (sp.type == SYS_NODE_AUDIOFILE)
		sys_gen_audio(&text);
	else if (sp.type == SYS_NODE_RANDOMFILE)
		sys_gen_random(&text);
	else if (sp.type == SYS_NODE_ACPIFILE)
		sys_gen_acpi(&text);
	else if (sp.type == SYS_NODE_MEMFRAMES)
		sys_gen_memory_frames(&text);
	else if (sp.type == SYS_NODE_MEMLEDGER)
		sys_gen_memory_ledger(&text);
	else if (sp.type == SYS_NODE_MEMREAP)
		sys_gen_memory_reap(&text);
	else if (sp.type == SYS_NODE_MEMSHOOTDOWN)
		sys_gen_memory_shootdown(&text);
	else if (sp.type == SYS_NODE_MEMUSERCOPY)
		sys_gen_memory_usercopy(&text);
	else if (sp.type == SYS_NODE_CONFFILE)
		sys_gen_conf(&text);
	else if (sp.type == SYS_NODE_MOUNTSFILE)
		sys_gen_mounts(&text);
	else if (sp.type == SYS_NODE_BLOCKFILE)
		sys_gen_block(&text);
	else if (sp.type == SYS_NODE_OPENFILESFILE)
		sys_gen_openfiles(&text);
	else if (sp.type == SYS_NODE_NETIP)
		sys_gen_net_ip(&text);
	else if (sp.type == SYS_NODE_NETDHCP)
		sys_gen_net_dhcp(&text);
	else if (sp.type == SYS_NODE_NETTCP)
		sys_gen_net_tcp(&text);
	else if (sp.type == SYS_NODE_NETKNET)
		sys_gen_net_knet(&text);
	else if (sp.type == SYS_NODE_NETWIFI)
		synth_text_addf(&text, "%s", ax210_probe_report());
	else if (sp.type == SYS_NODE_NETCARD)
		sys_gen_net_card(&text, sp.net);
	else if (sp.type == SYS_NODE_CPUCOUNT)
		sys_gen_cpu_count(&text);
	else if (sp.type == SYS_NODE_CPUWAITS)
		sys_gen_cpu_waits(&text);
	else if (strcmp(sp.name, "time") == 0)
		sys_gen_cpu_time(&text, sp.cpu);
	else if (strcmp(sp.name, "state") == 0)
		sys_gen_cpu_state(&text, sp.cpu);
	else   // probe — a "w" open still renders the snapshot; harmless to read
		sys_gen_cpu_probe(&text, sp.cpu);

	sys_file_handle_t *h = synth_snapshot_publish(vfs_file, &text, path, vfs_fs,
	                                              sizeof(sys_file_handle_t),
	                                              FILETYPE_SYSFILE);
	if (h == NULL)
		return -1;

	h->is_probe = is_probe;
	h->core     = sp.cpu;
	return 0;
}

// /sys/mediakeys and /sys/gui take a line a command. echo writes its words,
// the spaces between and the newline separately, so the bytes are gathered
// until a newline and the line is carried out by the write that brought it —
// never at close, which can run with interrupts off or inside a burial: text
// left without a newline when the handle closes is refused there. A refused
// line does not stop the lines after it in the same write; the write answers
// -1 when any of its lines was refused. The line is assembled under
// cmd_lock, and a finished one is copied out and carried out after it is
// released.
static int sys_line_write(sys_file_handle_t *h, const char *b, size_t size,
                          long (*command)(const char *line, size_t length))
{
	bool refused = false;
	size_t i = 0;
	while (i < size)
	{
		char line[sizeof(h->mk_line)];
		size_t length = 0;
		bool complete = false, outgrown = false;
		uint64_t flags = spinlock_acquire_irqsave(&h->cmd_lock);
		for (; i < size && !complete; i++)
		{
			if (b[i] == '\n')
			{
				complete = true;
				outgrown = h->mk_refused;
				length = h->mk_length;
				memcpy(line, h->mk_line, length);
				h->mk_length = 0;
				h->mk_refused = false;
			}
			else if (h->mk_length == sizeof(h->mk_line))
				h->mk_refused = true;
			else
				h->mk_line[h->mk_length++] = b[i];
		}
		spinlock_release_irqrestore(&h->cmd_lock, flags);
		if (complete && (outgrown || command(line, length) != 0))
			refused = true;
	}
	return refused ? -1 : (int)size;
}

// Probe, appearance and mouse writes are complete commands, never partial streams;
// media-key commands are lines, each carried out by the write that ends it.
// Clipboard writes accumulate content which becomes visible at close;
// Bluetooth scan writes assemble one bounded command, submitted at close.
static int sys_write(vfs_file_t *vfs_file, const void *buffer, size_t size)
{
	sys_file_handle_t *h = (sys_file_handle_t *)vfs_file->handle;
	char word[SYS_NAME_MAX];
	size_t i = 0, n = 0;

	if (h == NULL || buffer == NULL)
		return -1;
	if (h->kind == SYS_HANDLE_BTWRITE) {
		uint64_t flags = spinlock_acquire_irqsave(&h->cmd_lock);
		if (h->bt_refused || size > (h->bt_connection ? sizeof(h->bt_command) : 32u) - h->bt_length) {
			h->bt_refused = true;
			spinlock_release_irqrestore(&h->cmd_lock, flags);
			return -1;
		}
		memcpy(h->bt_command + h->bt_length, buffer, size);
		h->bt_length += size;
		spinlock_release_irqrestore(&h->cmd_lock, flags);
		return (int)size;
	}

	if (h->kind == SYS_HANDLE_DECORATIONS_WRITE)
		return decorations_write(h->decoration, buffer, size);

	if (h->kind == SYS_HANDLE_MOUSE_WRITE)
		return input_mouse_apply(buffer, size);

	if (h->kind == SYS_HANDLE_MEDIAKEYS_WRITE)
		return sys_line_write(h, buffer, size, media_keys_command);

	if (h->kind == SYS_HANDLE_GUI_WRITE)
		return sys_line_write(h, buffer, size, gui_frame_clock_command);

	if (h->kind == SYS_HANDLE_APPEARANCE_WRITE)
		return appearance_publish(buffer, size);

	if (h->kind == SYS_HANDLE_CLIPWRITE)
	{
		if (size == 0)
			return 0;   // nothing offered, nothing refused
		// A refusal (over the ceiling, or out of memory) has already poisoned
		// the copy and said so on the glass; -1 here is for the tools that do
		// check, and the poison is for the ones that don't.
		if (clipboard_append(h->pending, buffer, size) < 0)
			return -1;
		return (int)size;
	}

	if (h->kind == SYS_HANDLE_FONTWRITE)
	{
		if (size == 0)
			return 0;
		// Past the loader's size fence the image is poisoned, so the close
		// refuses it whether or not the writer looked at this -1.
		if (console_font_append(h->font, buffer, size) < 0)
			return -1;
		return (int)size;
	}

	if (!h->is_probe || size == 0)
		return -1;

	const char *b = (const char *)buffer;

	while (i < size && (b[i] == ' ' || b[i] == '\t' || b[i] == '\n' || b[i] == '\r'))
		i++;
	while (i < size && b[i] != ' ' && b[i] != '\t' && b[i] != '\n' && b[i] != '\r')
	{
		if (n + 1 < sizeof(word))
			word[n++] = b[i];
		i++;
	}
	word[n] = '\0';

	if (n == 0)
		return (int)size;   // whitespace only — consumed, nothing commanded

	// A one-word vocabulary, checked anyway: `echo probe` is a person aiming
	// an NMI on purpose; a stray byte stream landing here by accident is not.
	if (strcmp(word, "probe") != 0)
		return -1;

	// Fire and wait — interrupts enabled, wall-clock bound, all of it
	// nmi_probe_core's own doctrine. False covers both the self-probe
	// refusal and the timeout verdict; each prints its own line, and -1
	// tells the shell the knock got no answer.
	if (!nmi_probe_core(h->core, 10))
		return -1;

	// Crash insurance, the moment the answer lands: the full report goes to
	// the WIRE now (permanent, greppable, survives the machine), and the
	// reader gets the same text from this file at leisure. The glass is
	// spared — whoever fired this is about to cat the answer anyway.
	nmi_probe_report_wire(h->core);
	return (int)size;
}

// Close releases borrowed clipboard storage and submits accumulated writes.
// Bluetooth assembles the command here because echo can write its word and
// newline separately; malformed or oversized writes must not start a procedure.
static int sys_close(vfs_file_t *vfs_file)
{
	sys_file_handle_t *h = (sys_file_handle_t *)vfs_file->handle;
	int verdict = 0;

	if (h != NULL)
	{
		if (h->kind == SYS_HANDLE_BTWRITE) {
			if (h->bt_refused || (h->bt_length &&
			    (h->bt_connection ? !xhci_bluetooth_connection(h->bt_command, h->bt_length) :
			     (!bt_scan_request_valid(h->bt_command, h->bt_length) ||
			      !xhci_bluetooth_scan(bt_scan_request_classic(h->bt_command, h->bt_length))))))
				verdict = -1;
		}
		else if (h->kind == SYS_HANDLE_MEDIAKEYS_WRITE || h->kind == SYS_HANDLE_GUI_WRITE) {
			if (h->mk_length != 0 || h->mk_refused)
				verdict = -1;   // a line with no newline: refused, never carried out here
		}
		else if (h->kind == SYS_HANDLE_DECORATIONS_WRITE) {
			decorations_discard(h->decoration);
			h->decoration = NULL;
		}
		else if (h->kind == SYS_HANDLE_FONTWRITE)
		{
			// Judged here, installed later: the submit validates the image
			// and queues it for kworker, because this close may be running
			// with interrupts off or inside a burial (console_font.h). A
			// refusal is what this function returns; the REASON is in
			// /sys/console/font, which is what a program should read.
			verdict = console_font_submit(h->font);
			h->font = NULL;
		}
		else if (h->kind == SYS_HANDLE_CLIPWRITE)
		{
			// Publishes, or discards a poisoned copy. Either way the pending
			// is freed and the handle owns nothing afterwards.
			clipboard_seal(h->pending);
			h->pending = NULL;
		}
		else if (h->kind == SYS_HANDLE_BOOTKERNEL)
			h->snap.data = NULL; // the boot mapping owns these bytes
		else if (h->kind == SYS_HANDLE_CLIPREAD)
		{
			// Disown the borrowed bytes BEFORE the generic close sees them,
			// then drop the reference that was keeping them alive.
			h->snap.data = NULL;
			h->snap.size = 0;
			clipboard_release(h->entry);
			h->entry = NULL;
		}
	}

	int closed = synth_snapshot_close(vfs_file);   // frees the handle and the vfs_file
	return verdict < 0 ? verdict : closed;
}

// ── Directory operations ────────────────────────────────────────────────────

typedef struct
{
	sys_path_t path;
	int      index;      // cursor for the fixed name tables
	uint32_t lastKey;    // cursor for the PCI listing (strictly ascending)
	bool     started;
} sys_dir_handle_t;

static int sys_open_dir(vfs_directory_t **vfs_dir, const char *path,
                        vfs_filesystem_t *vfs_fs)
{
	sys_path_t sp;
	sys_parse_path(path, &sp);

	if (sp.type != SYS_NODE_ROOT && sp.type != SYS_NODE_BUSDIR &&
	    sp.type != SYS_NODE_PCIDIR && sp.type != SYS_NODE_CPUDIR &&
	    sp.type != SYS_NODE_CPUCORE && sp.type != SYS_NODE_NETDIR &&
	    sp.type != SYS_NODE_CONSOLEDIR && sp.type != SYS_NODE_MEMDIR && sp.type != SYS_NODE_BTDIR)
		return -1;

	sys_dir_handle_t *h = kmalloc(sizeof(sys_dir_handle_t));
	*vfs_dir = kmalloc(sizeof(vfs_directory_t));
	if (h == NULL || *vfs_dir == NULL)
	{
		if (h) kfree(h);
		if (*vfs_dir) kfree(*vfs_dir);
		*vfs_dir = NULL;
		return -1;
	}

	h->path = sp;
	h->index = 0;
	h->lastKey = 0;
	h->started = false;

	(*vfs_dir)->handle = h;
	(*vfs_dir)->f_path = (char *)path;   // same lifetime contract as files
	(*vfs_dir)->dops   = vfs_fs->dops;
	(*vfs_dir)->owner  = vfs_fs;
	return 0;
}

static int sys_read_dir(vfs_directory_t *vfs_dir, os64_dirent_t *entry)
{
	sys_dir_handle_t *h = (sys_dir_handle_t *)vfs_dir->handle;

	memset(entry, 0, sizeof(*entry));

	switch (h->path.type)
	{
		case SYS_NODE_ROOT:
		{
			// Directories first, then the root files — a root that lists what
			// a path can reach, nothing hidden (the /proc/self lesson).
			// COUNTED, never a literal: "net" joined this table 2026-08-20
			// and the hardcoded `2` that used to sit in both tests below was
			// how a new entry silently fails to list. (The same class of bug
			// as the "log" entry that went missing from a merge in August —
			// a listing that drops a name reads exactly like a name that
			// does not exist.)
			static const char *kSysRootDirs[] = { "bluetooth", "bus", "console", "cpu", "memory", "net" };
			static const char *kSysRootFiles[] = { "acpi", "block", "boot-kernel", "cache", "conf", "gui", "log", "mounts", "openfiles", "random", "shlib", "clipboard", "appearance", "decorations", "mouse", "usb", "audio", "mediakeys" };
			const int kDirCount  = (int)(sizeof(kSysRootDirs) / sizeof(kSysRootDirs[0]));
			const int kFileCount = (int)(sizeof(kSysRootFiles) / sizeof(kSysRootFiles[0]));
			if (h->index < kDirCount)
			{
				entry->flags = OS64_DE_DIR;
				strncpy(entry->name, kSysRootDirs[h->index], OS64_DIRENT_NAME_MAX);
				h->index++;
				return 1;
			}
			if (h->index < kDirCount + kFileCount)
			{
				const char *name = kSysRootFiles[h->index - kDirCount];
				strncpy(entry->name, name, OS64_DIRENT_NAME_MAX);
				// Stored snapshots report their current sizes; generated
				// reports use zero until opened.
				if (strcmp(name, "clipboard") == 0)
					entry->size = clipboard_length();
				if (strcmp(name, "appearance") == 0)
					entry->size = appearance_length();
				h->index++;
				return 1;
			}
			return 0;
		}

		case SYS_NODE_CPUDIR:
		{
			// "count" first (the file a script reads before iterating), then
			// "waits", then one directory per core. index 0 = count,
			// 1 = waits, 2..N+1 = core index+2.
			if (h->index == 0)
			{
				h->index = 1;
				strncpy(entry->name, "count", OS64_DIRENT_NAME_MAX);
				return 1;
			}
			if (h->index == 1)
			{
				h->index = 2;
				strncpy(entry->name, "waits", OS64_DIRENT_NAME_MAX);
				return 1;
			}
			int core = h->index - 2;
			if (core < (int)kCPUCount)
			{
				h->index++;
				entry->flags = OS64_DE_DIR;
				snprintf(entry->name, OS64_DIRENT_NAME_MAX, "%u", (unsigned)core);
				return 1;
			}
			return 0;
		}

		case SYS_NODE_CPUCORE:
		{
			if (h->index < (int)SYS_CPU_FILE_COUNT)
			{
				strncpy(entry->name, kSysCpuFiles[h->index], OS64_DIRENT_NAME_MAX);
				h->index++;
				return 1;
			}
			return 0;
		}

		case SYS_NODE_BUSDIR:
		{
			if (h->index == 0)
			{
				h->index = 1;
				entry->flags = OS64_DE_DIR;
				strncpy(entry->name, "pci", OS64_DIRENT_NAME_MAX);
				return 1;
			}
			return 0;
		}

		case SYS_NODE_CONSOLEDIR:
			if (h->index != 0)
				return 0;
			h->index = 1;
			strncpy(entry->name, "font", OS64_DIRENT_NAME_MAX);
			return 1;

		case SYS_NODE_MEMDIR:
		{
			static const char *kSysMemoryFiles[] = { "frames", "ledger", "reap", "shootdown", "usercopy" };
			if (h->index >= (int)(sizeof(kSysMemoryFiles) / sizeof(kSysMemoryFiles[0])))
				return 0;
			strncpy(entry->name, kSysMemoryFiles[h->index], OS64_DIRENT_NAME_MAX);
			h->index++;
			return 1;
		}

		case SYS_NODE_BTDIR:
			if (h->index >= 3) return 0;
			strncpy(entry->name, h->index == 0 ? "scan" : h->index == 1 ? "devices" : "connection", OS64_DIRENT_NAME_MAX);
			h->index++;
			return 1;
		case SYS_NODE_NETDIR:
		{
			// The machine's own facts first — a reader asking "what are my
			// network settings" wants `ip` before a card roster — then one
			// file per REGISTERED card, in registration order, which is the
			// order that decides who carries the address.
			static const char *kSysNetFiles[] = { "ip", "dhcp", "tcp", "knet", "wifi" };
			const int kNetFileCount = (int)(sizeof(kSysNetFiles) / sizeof(kSysNetFiles[0]));
			if (h->index < kNetFileCount)
			{
				strncpy(entry->name, kSysNetFiles[h->index], OS64_DIRENT_NAME_MAX);
				h->index++;
				return 1;
			}
			// Skip empty slots rather than stopping at the first one: the
			// table is a fixed array and nothing promises it is packed.
			for (int i = h->index - kNetFileCount; i < NET_MAX_DEVICES; i++)
			{
				if (kNetDevices[i] == NULL)
					continue;
				h->index = kNetFileCount + i + 1;
				strncpy(entry->name, kNetDevices[i]->name, OS64_DIRENT_NAME_MAX);
				return 1;
			}
			return 0;
		}

		case SYS_NODE_PCIDIR:
		{
			// The lowest address greater than the last one handed out —
			// sorted output and a stable cursor from the same trick, and it
			// dedupes any address the discovery arrays might hold twice.
			sys_pci_view_t v, best;
			bool have = false;
			for (int i = 0; i < sys_pci_total(); i++)
			{
				if (!sys_pci_at(i, &v))
					continue;
				uint32_t key = sys_pci_key(&v);
				if (h->started && key <= h->lastKey)
					continue;
				if (!have || key < sys_pci_key(&best))
				{
					best = v;
					have = true;
				}
			}
			if (!have)
				return 0;   // end of directory

			h->lastKey = sys_pci_key(&best);
			h->started = true;
			// Size 0 for every synthetic file: the content does not exist
			// until something opens it. `ls` prints 0; `cat` reads to EOF.
			sys_pci_name(&best, entry->name, OS64_DIRENT_NAME_MAX);
			return 1;
		}

		default:
			return -1;
	}
}

static int sys_close_dir(vfs_directory_t *vfs_dir)
{
	if (vfs_dir->handle != NULL)
		kfree(vfs_dir->handle);
	kfree(vfs_dir);
	return 0;
}

// stat is readdir for exactly one name (vfs.h): fill the same os64_dirent_t
// for whatever the path names, file or directory.
static int sys_stat(const char *path, os64_dirent_t *entry, vfs_filesystem_t *vfs_fs)
{
	sys_path_t sp;
	(void)vfs_fs;

	sys_parse_path(path, &sp);
	memset(entry, 0, sizeof(*entry));

	switch (sp.type)
	{
		case SYS_NODE_ROOT:
			entry->flags = OS64_DE_DIR;
			strncpy(entry->name, "sys", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_BTDIR:
			entry->flags = OS64_DE_DIR;
			strncpy(entry->name, "bluetooth", OS64_DIRENT_NAME_MAX);
			return 0;
		case SYS_NODE_BTSCAN:
			strncpy(entry->name, "scan", OS64_DIRENT_NAME_MAX);
			return 0;
		case SYS_NODE_BTCONNECTION:
			strncpy(entry->name, "connection", OS64_DIRENT_NAME_MAX);
			return 0;
		case SYS_NODE_BTDEVICES:
			strncpy(entry->name, "devices", OS64_DIRENT_NAME_MAX);
			return 0;
		case SYS_NODE_BUSDIR:
			entry->flags = OS64_DE_DIR;
			strncpy(entry->name, "bus", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_PCIDIR:
			entry->flags = OS64_DE_DIR;
			strncpy(entry->name, "pci", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_PCIFILE:
		{
			sys_pci_view_t v;
			if (!sys_pci_find(sp.pci_key, &v))
				return -1;
			strncpy(entry->name, sp.name, OS64_DIRENT_NAME_MAX);
			return 0;
		}

		case SYS_NODE_GUIFILE:
			strncpy(entry->name, "gui", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_CACHEFILE:
			strncpy(entry->name, "cache", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_LOGFILE:
			strncpy(entry->name, "log", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_SHLIBFILE:
			strncpy(entry->name, "shlib", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_USBFILE:
			strncpy(entry->name, "usb", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_AUDIOFILE:
			strncpy(entry->name, "audio", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_MEDIAKEYS:
			strncpy(entry->name, "mediakeys", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_CONFFILE:
			strncpy(entry->name, "conf", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_RANDOMFILE:
			strncpy(entry->name, "random", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_ACPIFILE:
			strncpy(entry->name, "acpi", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_BOOTKERNEL:
			strncpy(entry->name, "boot-kernel", OS64_DIRENT_NAME_MAX);
			entry->size = kKernelFileSize;
			return 0;

		case SYS_NODE_MOUNTSFILE:
			strncpy(entry->name, "mounts", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_BLOCKFILE:
			strncpy(entry->name, "block", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_OPENFILESFILE:
			strncpy(entry->name, "openfiles", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_MOUSE:
			strncpy(entry->name, "mouse", OS64_DIRENT_NAME_MAX);
			entry->size = sizeof(os64_mouse_snapshot_t);
			return 0;
		case SYS_NODE_DECORATIONS:
			strncpy(entry->name, "decorations", OS64_DIRENT_NAME_MAX);
			entry->size = 0;
			return 0;
		case SYS_NODE_APPEARANCE:
			strncpy(entry->name, "appearance", OS64_DIRENT_NAME_MAX);
			entry->size = appearance_length();
			return 0;

		// Stored bytes have a size even before a reader opens a snapshot.
		case SYS_NODE_CLIPFILE:
			strncpy(entry->name, "clipboard", OS64_DIRENT_NAME_MAX);
			entry->size = clipboard_length();
			return 0;

		case SYS_NODE_CPUDIR:
			entry->flags = OS64_DE_DIR;
			strncpy(entry->name, "cpu", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_CPUCOUNT:
			strncpy(entry->name, "count", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_CPUWAITS:
			strncpy(entry->name, "waits", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_CPUCORE:
			entry->flags = OS64_DE_DIR;
			snprintf(entry->name, OS64_DIRENT_NAME_MAX, "%u", (unsigned)sp.cpu);
			return 0;

		case SYS_NODE_CPUFILE:
			strncpy(entry->name, sp.name, OS64_DIRENT_NAME_MAX);
			return 0;

		// The net nodes. MISSING THESE IS WHY `ls /sys/net` answered "could
		// not stat" on its first outing (2026-08-20, found by Chris on VBox):
		// the parser, opendir and readdir all knew about /sys/net, but stat
		// did not, and ls stats a path before it lists it. Four doors, and a
		// node has to be let through EVERY one — the `default: return -1`
		// below is a closed door by design, which is right, and is exactly
		// why a new node type has to be walked through this switch too.
		case SYS_NODE_NETDIR:
			entry->flags = OS64_DE_DIR;
			strncpy(entry->name, "net", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_CONSOLEDIR:
			entry->flags = OS64_DE_DIR;
			strncpy(entry->name, "console", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_CONSOLEFONT:
			strncpy(entry->name, "font", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_MEMDIR:
			entry->flags = OS64_DE_DIR;
			strncpy(entry->name, "memory", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_MEMFRAMES:
			strncpy(entry->name, "frames", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_MEMLEDGER:
			strncpy(entry->name, "ledger", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_MEMREAP:
			strncpy(entry->name, "reap", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_MEMSHOOTDOWN:
			strncpy(entry->name, "shootdown", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_MEMUSERCOPY:
			strncpy(entry->name, "usercopy", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_NETIP:
			strncpy(entry->name, "ip", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_NETDHCP:
			strncpy(entry->name, "dhcp", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_NETKNET:
			strncpy(entry->name, "knet", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_NETWIFI:
			strncpy(entry->name, "wifi", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_NETTCP:
			strncpy(entry->name, "tcp", OS64_DIRENT_NAME_MAX);
			return 0;

		case SYS_NODE_NETCARD:
			// The parser already proved this index names a registered card;
			// re-read it rather than trusting a stale copy of the name.
			if (kNetDevices[sp.net] == NULL)
				return -1;
			strncpy(entry->name, kNetDevices[sp.net]->name, OS64_DIRENT_NAME_MAX);
			return 0;

		default:
			return -1;
	}
}

vfs_file_operations_t sys_fops = {
	.open  = sys_open,
	.read  = synth_snapshot_read,    // the generic snapshot fops (synthfs.h)
	.write = sys_write,
	.seek  = synth_snapshot_seek,
	.tell  = synth_snapshot_tell,
	.close = sys_close,              // snapshot close + the clipboard's seal
};

vfs_directory_operations_t sys_dops = {
	.open  = sys_open_dir,
	.read  = sys_read_dir,
	.close = sys_close_dir,
	.stat  = sys_stat,
};

// ── Mounting ────────────────────────────────────────────────────────────────

void sysfs_mount(void)
{
	synthfs_mount("/sys", &sys_fops, &sys_dops, "the machine as files");
}
