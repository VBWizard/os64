# DIVERGENCES.md — where os64 deliberately parts ways with Unix/Linux

*The ledger of every place this OS looked at what Unix does and chose
differently — on purpose, with a reason. Breadcrumbs, not essays: each row
points at the doc or header that carries the full argument. Started
2026-07-25, when the divergences still fit in living memory.*

**Why this file exists twice over:** (1) Chris mentally tracks every
divergence and forgets them just as fast; paper doesn't. (2) The day os64
considers running Linux executables, this file IS the requirements list —
every row below is a spot where a compat layer has to translate, and every
row in "Kept on merit" is one it doesn't.

**Absence is not divergence.** Things os64 simply hasn't built yet (quoting
in husk, symlinks, users/permissions, TTY objects) don't belong here. This
file records *decisions*, not gaps — gaps live in DEBTS.md.

---

## Kept on merit (the convergences — just as deliberate)

| Kept | Note |
|---|---|
| `fork` AND `exec`, both first-class | Alongside spawn. Good names, good ideas (LIBOS64 § process model) |
| Handles 0/1/2 = in/out/err | The contract every filter is written against |
| The single-rooted tree | Without the sediment — see the tree section below |
| Linux's 200ms retransmit-timer floor, against RFC 6298's "SHOULD 1 second" | Kept from Linux on MERIT, not inheritance (2026-09-04): the floor exists so a peer's delayed ack is not read as loss, 200ms clears that, and one second — the fixed timer os64 had — made every lost segment on a millisecond wire cost a second (rig: 11.8s → 3.3s for 100KB at 10% loss). tcp.h's timer comment carries the argument |
| Delayed acknowledgements (RFC 1122 §4.2.3.2): one ACK for two segments, 40ms at most | Kept on merit (2026-11-29): an ACK for every segment was 44% of a Wi-Fi download's airtime. The delay is Linux's 40ms, a fixed one. The exceptions are the RFCs' (a hole) and the cases where a sender can be shown to be waiting (a silence ended, a window nearly shut), and one of them is os64's own choice among those the RFCs allow: a segment the sender PUSHED is acknowledged at once, because a pushing sender has nothing more to send and a sender running Nagle's algorithm is waiting for exactly that ACK (the forty-millisecond stall that write-write-read programs have met on other systems since 1984). tcp.c § the receiver's acknowledgement carries the argument |
| `#!` on line one, handled by the KERNEL's exec — and `$1`..`$9`, `$*`, `$#` in husk | Ritchie's V8 (1980) put `#!` in exec() so the loader answers "what runs this file" and every program, not just the shell, can run a script. os64 does it in task_create (elf_loader.h): one level, an absolute interpreter, one optional argument, V7/BSD semantics. No filename extensions, ever — the file says what it is on its first line (Chris, 2026-08-22). The positional sigil is `$` because husk already expands `$CWD`/`$NAME` with it; `%1` was DOS's and a second sigil would be the wart |
| Small tools composed by pipes | The whole userland doctrine |
| `/etc/environment` — the first environment as a key=value DATA file, not a script | `bootenv.conf` (2026-08-30), on the config ladder, `/home` layered over `/etc`, read by the kernel into the first task's block. V7's `/etc/profile` (1979) was a script the login shell ran — husk.rc's ancestor, with the same blind spot: a program that is not a shell's child never sees it (the desktop's clock showed UTC while husk's showed Eastern). PAM's `/etc/environment` closed the same gap in the 90s, as data. `kernel/include/bootenv.h` |
| `\|` `<` `>` `&` shell notation | `<` predates `\|` by two years; `&` is Thompson 1973 |
| `$?`, exit code 0 = success | Bourne 1977; last pipeline stage speaks for the job |
| 128+signo death codes (130, 137) | Human-legible corpse tags, kept even though signal *bits* diverged |
| **200+vector for a CPU exception with no signal** (200 = `#DE`, 206 = `#UD`, 213 = `#GP`, 216 = `#MF`, 219 = `#XM`) — a DIVERGENCE inside the convergence | Unix would say 136 (SIGFPE) or 132 (SIGILL); os64 sends no such signals, and a `$?` that names a signal that never existed is a lie. The band sits above 128+31 so the two can never be confused, and the number names the vector without the log (`user_exception_kill`, 2026-08-27) |
| `cd` as a builtin | Inherited cwd at spawn makes it structural, same as every shell since V6 |
| The `-NUM` count form (`tail -40`, `head -20`, `grep -3`) | POSIX marks it OBSOLESCENT and it stays anyway, as an opt-in `numeric_alias` row in os64_args. The ambiguity POSIX cites — collisions with negative operands and with option bundling — does not exist in this grammar (bundles are letters; no program declares a digit as an option letter), so the objection is inherited, not earned. Decades of muscle memory is a real interface requirement in an OS with one daily user (args.h, 2026-08-01) |
| cwd-first, then PATH walk; argv[0] stays as typed | V6 behavior, colon-separated PATH (V7's gift) |
| Ctrl+letter = control codes; Ctrl+D = EOT = EOF | 1963 semantics, done properly (one-shot EOF, then normal reads) |
| ELF, SysV x86-64 calling convention | Interop with the toolchain — a *specific reason*, per the philosophy |
| Syscall args in RDI/RSI/RDX/R10/R8/R9 | Hardware forces R10-for-RCX; happens to match Linux |
| ext2 on-disk format | FFS re-expressed; full read/write, including writable root, judged by the host's own e2fsck (`make fsck-ext2`); FAT keeps boot/interop forever |

---

## Syscalls

| Unix/Linux | os64 | Why | Recorded |
|---|---|---|---|
| `clock_gettime(CLOCK_MONOTONIC, &ts)` — a struct of seconds and nanoseconds through a pointer, one of several clock IDs | `micros()` returns microseconds since boot in RAX; `ticks()` is the scheduler's own count beside it | One number in the unit an interval wants, and no pointer to get wrong; nanoseconds would promise a precision a 3-second TSC calibration cannot keep. Two calls on purpose: they can disagree (lost ticks), and a struct carrying both invites adding them | ABI #59, `os64/ticks.h`, ARRIVAL_WAKE.md |
| `errno` (global, action at a distance) | In-band errors only; designed convention = RAX:RDX value:status pair (interim: two high sentinels) | The error check belongs at the call site | ABI § register contract |
| `lseek` (whence + offset dance, return needs care) | `seek` returns the NEW absolute position; `SEEK_END+0` = file size, no fstat needed | The useful answer, directly | ABI inventory #10 |
| `getdents` + per-entry `stat` dance; `struct dirent`'s poverty | `readdir` yields name+size+kind in ONE call; returns 1/0/<0; EOF is sticky | One call, whole answer | dirent.h, ABI #11 |
| Separate `struct stat` | `stat` fills the SAME `os64_dirent_t` readdir yields — "stat is readdir for exactly one name" | One struct, no fork | ABI #23 |
| `readdir` delivers `.` and `..` | Never. They are not directory content | Plan 9 was right | SUCCESSION #7 |
| `open` flag ints (O_RDONLY\|O_CREAT\|...) | Mode strings "r"/"w"/"a"/"c", "u" for update, "x" for atomic create-new, "d" for directories; unknown modes REFUSED at the boundary | The common operations get names; unsupported combinations cannot slip through as flag arithmetic | ABI #9 |
| `O_DIRECTORY` / opendir as separate machinery | Directories open with mode "d", same open, same close, one handle type | One door | ABI #9 |
| `brk`/`sbrk` | NEVER. `map(len)`/`unmap(base)` regions: demand-paged, zeroed, guard page after, VAs never reused | brk frees only from the end; stale pointers must fault | DEBTS not-debts, MALLOC.md, ABI #12-13 |
| `waitpid(WNOHANG)` | `reap` is its OWN syscall; returns 0 = "nobody died" as an ordinary answer | A wait that doesn't wait is a name that lies | syscall.c reap, task.h |
| `/proc/meminfo` (text file, parsed with string code; "free" changed meaning when the page cache arrived; MemAvailable = 2014 errata for 1992 fields; linuxatemyram.com) | `memory(out)` syscall fills a typed struct: every field's meaning fixed FOREVER — `reclaimable` is the future page cache's seat (0 today, honestly), `available` = free+reclaimable summed BY THE KERNEL, `free + used == usable` is a live audit any program can check | Numbers may change; meanings never do. Userland never does column arithmetic | os64/memory.h, ABI |
| `kill(2)` | Does not exist and never will. `echo kill > /proc/N/ctl` | kill(pid, SIGCONT) resumes a process — the name has lied since 1971; ctl is self-describing | PROC.md § ctl |
| `getpid(2)` | `taskid()` — same syscall (40), same answer, os64's noun. The `get` is gone too: it earns its keep opposite a `set`, and nothing sets its own identity | Renamed 2026-08-24, and NOT for tidiness. os64 runs tasks, so "pid" names a thing it doesn't have — but the cost was concrete: "pid" reads as per-*process*, libos64's config writer believed it and built its temporary file name out of "the pid", and every thread of a program collided on that one name (Codex #29 rd8). The V1-1971 lineage is kept in the comment; only the noun changed. Still PER-TASK — there is no thread id yet, and the header says so out loud so the next reader doesn't repeat the mistake | abi syscall_numbers.h #40, os64/proc.h |
| Unknown flags silently ignored (much of POSIX) | Unknown spawn flags / open modes / ctl verbs REFUSED | A silently dropped request "succeeded" and didn't | syscall.c boundaries |
| `unlink(2)` + `rmdir(2)`, two removal verbs | ONE verb: `unlink` removes files AND empty directories; rmdir will never exist (ratified 2026-08-04) | POSIX's split is a pre-4.2BSD scar (setuid rmdir(1) hand-unlinking `.`, `..`, then the entry); Plan 9's `remove()` got it right | abi syscall_numbers.h #35, ABI #35 |
| `unlink` of an open file succeeds (blocks freed at last close) | **CONVERGED 2026-08-16** — os64 now does the same for regular FILES, and `rename` over an open file likewise. An open DIRECTORY still refuses | Refused from 2026-08-04, explicitly consumer-driven ("built the day a consumer needs it"). The consumer arrived: replacing `/bin/husk` over the network while husk is running — a task holds its own ELF open for demand paging. Converged on MERIT, not inheritance: the inode outliving its name is what makes a file a file rather than a directory entry. Kept honest by the CRASH story rather than the happy path — the orphan list lives on disk in `s_last_orphan`, a mount replays it out loud, and e2fsck already knows that field | ext2_write.c orphan chain / VERIFICATION.md crash procedure |
| `rename(2)` replaces almost anything: file over file, empty dir over empty dir; some systems even swap | REPLACEMENT IS FILE-ONTO-FILE ONLY. A directory is never replaced, and a directory never lands on an existing name. Legacy replacement is atomic on ext2; FAT retains its remove-first behavior. Callers that require safety use `rename_with_flags`: atomic no-replace everywhere, or atomic replacement where supported and refusal otherwise | The window rename(2) was invented to close (4.2BSD, 1983, because link-then-unlink couldn't be atomic) is worth every line; the directory-replacement corners are where POSIX's rename grew its `..`-and-link-count folklore, and no os64 consumer has asked for them | `abi/include/os64/syscall_numbers.h` #43/#54, ABI #43/#54 |
| `rename(2)` across filesystems fails with EXDEV and the caller copies | Same line, same reason — refused at the syscall boundary, and `mv` does copy-then-unlink in userland | A convergence kept on MERIT, not inheritance: a half-finished copy needs a cleanup policy (retry? keep the partial? prompt?), and policy belongs where a human can be asked | syscall.c syscall_rename |
| `rename(2)` of an open file succeeds | **CONVERGED, same day it was written (2026-08-16)** — open FILES rename freely on both sides; an open DIRECTORY refuses | Shipped that morning REFUSING both sides, inheriting rm's 2026-08-04 ruling. By evening the orphan chain had shown the inheritance was wrong on the source side (an ext2 handle holds an inode number, not a path, so a reader cannot even perceive a rename) and unnecessary on the destination side (the displaced inode simply survives, nameless, until last close). A directory handle IS mid-walk through what a move re-parents, so that one stands | ext2_write.c ext2_rename |
| `fsync(2)` matters (write-back caches defer everything) | ext2 writes are FULL WRITE-THROUGH: data + inode committed before write() returns; `sync` is an already-kept promise | No block cache to flush, and a file being appended reads at true length to everyone immediately — honestly better than FAT's looks-empty-until-sync (which is why sync exists at all). A future block cache re-earns sync | ext2_write.c durability doctrine |
| `O_NONBLOCK` open flag + `EAGAIN` errno; `SO_RCVTIMEO` where 0 = block forever | read() carries its patience as an argument: 0 = wait zero ms (poll), N = deadline, `OS64_WAIT_FOREVER` = block; empty wait returns `OS64_ERR_TIMEOUT`, its own verdict | Ruled 2026-08-05. V7's O_NDELAY let an empty read return EOF's 0 — a decade-long in-band lie POSIX had to apologize for with O_NONBLOCK/EAGAIN; and SO_RCVTIMEO's 0-means-forever makes zero's one honest meaning unsayable. os64 follows the poll()/select() tradition: zero means zero, forever is spelled out. Refused (not ignored) on handles that don't honor it | abi syscall_numbers.h #4 |

---

## Processes & jobs

| Unix/Linux | os64 | Why | Recorded |
|---|---|---|---|
| fork+exec as the only birth | `spawn(path, argv, in/out/err, flags)` first-class beside fork | The everyday launch deserves one syscall | ABI #5 |
| Child inherits the WHOLE fd table | NO blanket inheritance: the parent's 0/1/2 + exactly the handles asked for | Kills the classic held-open-pipe-end pipeline hang | DEBTS not-debts |
| Background job reads tty → SIGTTIN stop (sessions, pgrps, tcsetpgrp) | `OS64_SPAWN_BACKGROUND` is kernel-known; a background read of handle 0 returns EOF (`cmd &` ≡ `cmd < /dev/null &`) | v1 shape; ctl stop/start later makes it SIGTTIN-like without the session machinery | task.h backgroundJob, syscall_numbers.h |
| Sessions / process groups / controlling terminal | `controllingShell` flag + `kForegroundTask`, riding `wait` not spawn | The 10% that does the job; generalizes to per-tty later | SIGINT.md |
| Shells may leak zombies; init adopts orphans | Reporting a finished job and reaping it are the same act — `&` cannot leak | The shell buries its own dead | jobs commit 6167aa3, husk.c |

---

## Signals

| Unix/Linux | os64 | Why | Recorded |
|---|---|---|---|
| Signals are small integers (SIGKILL = 9) | Signals are BITS in a mask (SIGKILL = 1<<8) | Pending-set arithmetic is one OR; 9 in a bitmask reads as SIGHALT\|SIGINT — found the hard way | signals.h |
| `kill(2)` delivers | A ctl write ORs a pending bit; delivery rides the existing checkpoints | See syscalls table; the ONLY safe async raise | PROC.md § ctl safety rule |
| SIGPIPE default: terminate | Kept — but enforced in-kernel until ring-3 delivery exists | It's what makes `yes \| head` exit | DEBTS § userland signal delivery |

---

## Pipes & handles

| Unix/Linux | os64 | Why | Recorded |
|---|---|---|---|
| fds are ints into a table of many object kinds with per-kind APIs | ONE handle type: tagged reference; read/write/close dispatch on the tag (files, pipes, dirs, someday windows) | Routing changes, the contract doesn't | LIBOS64 § handle model |
| `PIPE_BUF` (4096) atomicity | One sentence: a write ≤ PIPE_CAPACITY lands WHOLE or waits; reads return SHORT | No magic constant to memorize; the asymmetry is intentional | pipe.h, DEBTS not-debts |
| Pipe buffer can be grown (`F_SETPIPE_SZ`) | The bound IS the flow control; never grows | An unbounded pipe is a memory leak with a friendly API | DEBTS not-debts |
| Zero-copy ambitions in-band | Two copies through a kernel ring, always; a future `splice` hides BEHIND the handle API | Userland must never own the ring's head/tail | DEBTS not-debts |
| One refcount per fd | TWO refcounts per pipe: EOF = absence of writers, EPIPE = absence of readers | Each end's absence means a different thing | pipe.h |
| `dup2` fights redirection | Redirect beats pipe when both claim a slot | One rule, no ordering puzzle | SUCCESSION #6 |

---

## Networking (rulings ratified 2026-07-28; NETWORK.md carries the arguments)

| Unix/Linux | os64 | Why | Recorded |
|---|---|---|---|
| `sockaddr` cast circus, address families, `connect(fd, (struct sockaddr*)&sa, ...)` | Kernel ABI: typed structs ONLY, no text at the syscall boundary; libos64 speaks Plan 9 dial strings — `os64_dial("tcp!10.0.2.2!80")`, protocol segment ALWAYS explicit (it's the verb: stream vs datagram), `net!` wildcard refused | The struct is the contract; the string is user-input syntax and user input is a library problem. The `!` is UUCP bang-path lineage via Plan 9 — ruled fitting by the resident hippie | NETWORK.md ruling #1 |
| `htons()`/`ntohs()`/`htonl()`/`ntohl()` at every call site, forever | ABI is HOST-ORDER everywhere; the kernel owns the wire. The entire swap surface of the OS is four helpers in net_wire.h; htons never exists in libos64 | 1981's big-endian coin toss is not every application's problem; forgetting htons compiles clean and connects to port 20480 | NETWORK.md ruling #2, net_wire.h |
| `listen()`/`accept()` trio: vestigial backlog int, sockaddr out-param, then `getpeername()` | A listener HANDLE whose read() yields one `os64_netconn_t {handle, peer_ip, peer_port}` — accept IS read; peer identity arrives with the connection | Berkeley's own poll() reports a pending connection as READABLE — its event API spent 40 years admitting accept is a read | NETWORK.md ruling #3 |
| `sendto`/`recvfrom` per-packet addressing as UDP's front door | Dial a UDP peer once, then plain read/write on the handle; a recvfrom-equivalent arrives only when a real consumer demands it | Covers DHCP/DNS/ping cleanly; consumer-driven growth (the args-parser precedent) | NETWORK.md ruling #4 |
| `/proc/net/*` text files (network state squatting in the process filesystem) | Syscall first (memory(out) pattern: typed struct, meanings fixed forever) for fixed-shape state; a real `/net` mount later (procfs template) for browsable tables. /proc stays processes-only, constitutionally | Numbers may change; meanings never do — and /proc's scope creep is exactly how Linux's happened | NETWORK.md ruling #5 |
| `ftp` opens in ASCII mode and offers `ascii`/`binary` as commands | `/bin/ftp` sends `TYPE I` once at login and has no way to ask for anything else | ASCII mode translates line endings between machines that disagree about them. os64 agrees with Unix, so the translation can only corrupt a binary somebody forgot to switch modes for — which is the accident the mode is famous for, not a hazard invented here | FTP.md ruling 3 |
| RFC 9113 § 8.2.1: a field value that starts or ends with a space or tab makes an HTTP/2 head malformed, a stream error | libfetch takes them off a response's values, trailers included, and obeys what is left; a pseudo-header's stay and are refused, which was not asked of the browsers | Chrome 159 and Firefox 161 both take a field's off, so a server that sends one is a server whose pages work; what the value means is what HTTP/1.1 has always taken the same line to mean | HTTP2.md § 4 H2.3, as built |

---

## The browser's script requests (yonder, Modern Web slice 2, 2026-10-23)

Where yonder's fetch and XMLHttpRequest depart from the Fetch standard on
purpose; ORIGIN.md carries each argument.

| The standard / browsers | yonder | Why | Recorded |
|---|---|---|---|
| A script may set `User-Agent` (no longer a forbidden request-header) | `User-Agent` stays forbidden: a page's own is dropped, the browser's goes | The agent is the person's setting (Settings), and a page rewriting it per request is fingerprinting yonder's agent setting exists to prevent | ORIGIN.md § 3 |
| A preflight-cache entry from `Access-Control-Allow-Methods: *` (or `-Headers: *`) serves a later request by the standard's match rule | A `*` grant is kept as an UNCREDENTIALED one whatever request earned it | The standard's match would let a `*` from a credentialed answer that also named one method stand in for a method it never named | ORIGIN.md § 5 |
| `Access-Control-Max-Age` caps vary by browser (Chrome 7200 s, Firefox 86400 s) | Capped at 7200 s | The shorter of the common caps: a grant outlives a server's change of mind for less time | ORIGIN.md § 5 |
| `http://localhost` is a potentially trustworthy origin | Only `127.0.0.0/8` literals are; the NAME `localhost` is not | os64 cannot promise the name resolves to loopback | ORIGIN.md § 12 |
| An `http` page's script follows an `https` to `http` redirect | Every `https` to `http` redirect of a script request is a network error | A 307 replays a body in the clear to an address the page never named; a page may still name an `http` address itself | ORIGIN.md § 8 (ruling 3), `fetch.h`'s house policy |
| A header name repeated in a list takes its first spelling (§ 2.2.2 "append") | The request's header names go on the wire as written | No script-visible reader shows a spelling and HTTP folds case, while the rule costs a scan per append, quadratic over a list a page or a server hands over whole | LIBDOM.md § Slice 2's rows, `fetch.c` `list_take` |

## Windows a page opens (yonder, WINDOW_OPEN.md, 2026-12-12)

| The standard / browsers | yonder | Why | Recorded |
|---|---|---|---|
| `Cross-Origin-Opener-Policy: noopener-allow-popups` cuts a document from the windows that opened it (HTML, Chrome 159). Firefox 161 does not know the value and reads it as `unsafe-none`: of 64 captured cases, each read from both windows, it kept the link in 12 (24 of 128 readings), and in 1 of the 6 later navigations captured between two documents of one policy (noopener-allow-popups to itself, on two origins) | Honoured, as HTML and Chrome do | The value exists so a page can refuse to be scripted by its opener; reading it as nothing keeps the link the page asked to cut | WINDOW_OPEN.md § WO.4a, as built; `tools/test_opener_policy_capture.inc`, `tools/test_opener_policy_capture_later.inc` |
| A response whose policy switches and whose connection ends after the head with no byte of the body: Chrome 159 cuts the link (the switch is taken with the head), Firefox 161 keeps it (2 of 2 runs, first and later navigations). Where any of the body arrived, both cut | Cut when the head is taken, as Chrome does | The policy is the response's, and it is known once the head is; a window that kept its link until a body byte came would let the opener script a document that asked not to be, for as long as the server held the body back | WINDOW_OPEN.md § WO.4b, as built; `tools/test_opener_policy_capture_later.inc` |
| A Date parameter in the policy's value (`same-origin;x=@1`): Chrome 159 refuses the whole value (RFC 8941's items had no Dates), Firefox 161 takes it | Taken, as RFC 9651 reads an item | HTML's structured fields are RFC 9651's, and a parameter's kind changes nothing the policy says | WINDOW_OPEN.md § WO.4a, as built |
| `MessagePort.postMessage` never throws for a full queue (HTML) | A post on a port whose partner is in another window throws QuotaExceededError with nothing detached when the link's send queue is full, as a post through the handle does; a window relaying a port drops the message and counts it | The other window is another program behind a bounded pipe. Holding without bound breaks the send bound, and a silent drop loses data no page can detect; a page that catches the error can wait and post again | WINDOW_OPEN.md § WO.6, as built |
| A port sent through another context and back is one port entangled with its partner; the context it passed through holds nothing of it, so the pair outlives that context (HTML; Chrome) | A port sent to another window or a worker and handed on, or back, is a relay: the context it passed through pairs the two lanes, so the pair ends when that window closes or that worker ends | Each yonder window and each worker is a runtime of its own, and a lane belongs to one link; rewiring a pair across links needs the two far ends to agree with no relayer, which the lanes do not do | WINDOW_OPEN.md § WO.6, as built; WORKERS.md § W3, as built |
| A window's name is of any length (HTML) | A name over 255 bytes opens no window: `window.open` answers `null`, a link or a form aimed at it goes nowhere, and the status line says "A page asked for a window by a name over 255 bytes; it was refused." | The name goes to the new window in a field of its first record, which has a bound; refused rather than cut, since two long names cut alike would be one window | WINDOW_OPEN.md § WO.5, as built; DEBTS.md |
| A `javascript:` link aimed at `_blank`, or at a name nobody has, runs its script in a new window, an `about:blank` one of the page's origin (HTML's follow-the-hyperlink steps; Chrome and Firefox) | Run in the document that holds the link, the page's or a frame's, as a `javascript:` link with no target is; no window opens and nothing is asked | A new window would start a second yonder whose only document is the opener's script, run against an empty page; a link of this kind is a button in all but name, and its script expects the page it was written for | WINDOW_OPEN.md § WO.5, as built |
| HTML clears a top-level window's name when a document of another origin is committed in it, unless the window is auxiliary (a script opened it and it still has its opener) ("finalize a cross-document navigation"). Chrome 159 keeps the name across another origin and another site, with an opener or without one, and clears it only when an opener-policy switch commits a document (the frames-f3 kit's chrome_f38.txt: t_xback, t_xsite_back, w_noopener_x, w_opener_null; w_coop) | Kept, as the capture shows Chrome 159 doing, frames off or on: the one clear is the opener-policy switch, at the departure (`coop_departs`) | Under the Chrome agent yonder follows what Chrome does. The cost, plainly: a name a page sets is readable by the next site the window visits, so a page that keeps anything in `window.name` hands it to wherever the window goes next. Firefox and Safari are not captured and may follow HTML | IFRAME.md § The window's name; yonder.c § The window's name |
| An element's own `target` wins over `<base target>` whenever it is present, an empty one included (HTML's "get an element's target"), so `target=""` under a base goes in place. Chrome 159 takes the base's for a link, a form and a button's `formtarget`; Firefox 161 takes it for a link and goes in place for the other two (the frames-f3 kit's `named/chrome_nt.txt` and `named/firefox_nt.txt`) | The base's, for all three, as Chrome does | Both browsers differ from the text for a link, and one rule for the three is what a page tested in Chrome was written against | libpage `os64_page_target`; IFRAME.md § As built, F.10.3 |
| A popup blocker asks nothing: Chrome and Firefox open a window a page asks for at a press, refuse one with none, and show the refusal beside the address, where the person may allow it | `popups = ask`, the default, puts every window a script asks for to the person on the question bar, press or not; a link or a form the person pressed or sent is never asked | A window in yonder is another program on the desktop, started for the page: the person decides whether the page may start one, and a handle returned at once makes the wait invisible to the page (WINDOW_OPEN.md § 4) | WINDOW_OPEN.md § 4 and § WO.5, as built |

## The browser's downloads (yonder, 2026-12-27)

| The standard / browsers | yonder | Why | Recorded |
|---|---|---|---|
| Chrome 159 without a window saves every file a page or a frame comes to, one sent as an attachment included, and asks nothing | The Save question, one at a time, whoever asked for the file | A file lands on the person's disk because the person said so, under a name they saw | IFRAME.md § A file aimed at a frame; DEBTS.md (files nobody pressed for) |
| A 204 with `Content-Disposition: attachment`: Chrome 159 saves an empty file | Nothing is saved; the page or frame keeps its document, as at any 204 | The status says there is no content, and an empty file nobody asked for is no use to a person | libway `load.c` `way_open`; `tools/test_way_fetch_host.c` |
| A path in a `Content-Disposition` name: Chrome 159 keeps all of it as one name, each slash made `_` (`../../etc/passwd` is `_.._etc_passwd`) | Its last part alone (`passwd`) | RFC 6266 § 4.3 says to take the last path segment; both keep the file inside the folder | `download.c` `yonder_download_name`; `tools/test_yonder_host.c` |

## Variable font coordinates (S9c, 2026-12-29)

For axis-dependent glyph selection use the same 16.16 blend as the
outlines, rounding once to 2.14 after `avar` as OpenType specifies.
HarfBuzz 8.3.0 can choose a neighboring value on finer inputs. See the
[nonlinear sweep and its fixture](docs/design/pending/VARIABLE_FONTS_CAPTURES.md#coordinate-order).

| Design 16.16 | FreeType blend 16.16 | S9c selection 2.14 | HarfBuzz 2.14 |
|---:|---:|---:|---:|
| −2 | −2 | 0 | 0 |
| 1 | 2 | 1 | 0 |
| 32,767 | 49,151 | 12,288 | 12,288 |
| 32,769 | 49,153 | 12,288 | 12,288 |
| 32,770 | 49,153 | 12,288 | 12,289 |

## The browser's identity (yonder, 2026-10-24)

| The standard / browsers | yonder | Why | Recorded |
|---|---|---|---|
| A browser's request carries its engine: Chrome and Firefox send `Accept-Encoding: gzip, deflate, br, zstd`, Chrome's navigation `Accept` names JPEG XL, AVIF, WebP, APNG and signed exchanges and Firefox's picture `Accept` AVIF, JPEG XL, WebP and SVG, both speak HTTP/2, and each greets a server with its own TLS handshake | An agent preset sends that browser's string, client hints, `Accept-Language`, `Priority` and `Connection: keep-alive` byte for byte and in its browser's order, and libway its Fetch Metadata; it claims nothing yonder cannot do: the browser's `Accept` for each destination LESS the types yonder cannot decode (WebP and APNG among them, whose animations it cannot play), `Accept-Encoding: gzip, identity`, and os64's own TLS handshake. Over HTTP/2 it greets as that browser greets (its SETTINGS, its windows, its first stream, its priority on each request, its pseudo-header order: HTTP2.md § 4 H2.5), under os64's own handshake | A header that claims a decoder yonder lacks is a header that lies, and invites a body it must refuse. A gate that scores the handshake will keep flagging yonder, which is the honest outcome for a browser that is not pretending to be another engine | `agent.c`; WIRE.md § 1 and § 2, each as built |
| A kept connection belongs to a network partition (Fetch § 2.6, "connection pool"): keyed by the top-level site that asked as well as the origin, so a connection opened under one site is never used for another's request, as Chrome and Firefox partition | libfetch's pool is keyed by origin (or proxy) and trust store alone, shared across every top-level site, as yonder's cookie jar is shared (`way/jar.h`, one jar per browser) | A tracker embedded on two sites can link a person's visits by the connection both reuse, as it can by a cookie the jar keeps for both: the same cost, from the same missing partition. Partitioning the jar and the pool is one change, the site that asked becoming part of both keys | `userland/libfetch/pool.h` `fetch_pool_key_t`; WIRE.md § 2 as built |
| A script's navigation inside a person's gesture (a listener's `a.click()`, `form.submit()` or `location=` during their click) carries their activation: HTML's "create navigation params by fetching" takes it from the source's transient activation, and the request sends `Sec-Fetch-User: ?1` | A navigation a page's script asks for in its own window is nobody's: no `Sec-Fetch-User`. One asked of another window carries the activation, and a GET form that starts a window with an opener says `?1` where Chrome 159 says nothing | The in-window path does not ask the activation yonder keeps; saying less than a browser would is honest, saying a person acted when nobody did would not be. Booked in BROWSER_DEBTS. The record that starts a window does not say whether a link or a form asked for a GET | `way/origin.h` (`WAY_BY_PAGE`); WIRE.md § 1 as built |
| A form's POST, or a script's `no-cors` one, that a 307 or 308 sends to another origin still names its page there: Fetch's redirect-taint makes `Origin` `null` only once a hop leaves an origin that was already not the page's. Firefox 161 does so | `Origin: null` from the first hop off the origin of the address asked for, under every agent, the Firefox preset among them. A script's `cors` request keeps the standard's rule | It is Chrome's rule for both, and where the two browsers differ yonder sends the value that says less: the second server was the first one's choice, not the page's | `way_origin_header` (`left`); ORIGIN.md § 11 |
| A script's POST outside `cors` mode, under a referrer policy that hides the page (`no-referrer`, `same-origin` to another origin, or the default from `https` to loopback `http`), carries `Origin: null` | The page's origin under the Chrome agent, whose policy never hides a script's; every other agent sends the standard's `null` | An agent that says it is Chrome sends what Chrome 159 sends (captured from our own pages); without that reason yonder sends the value that says less, which is Firefox 161's too | `way_identity_t.post_origin`, `way_origin_header`; ORIGIN.md § 11 |
| A `cors` GET to the page's own origin carries no `Origin`: Fetch names one only when the request leaves the origin or may change something. Firefox 161 sends none for any element | The Chrome agent names the page's origin on the GET of a script, a module, a style sheet and a picture asked for in `cors` mode, and not on a sound's, a video's or a script's `fetch()`; every other agent sends none | An agent that says it is Chrome sends what Chrome 159 sends (captured from our own pages); without that reason yonder keeps the standard's rule | `way_identity_t.element_origin`, `way_origin_header`; ORIGIN.md § 11 |
| A video's `poster` is asked for with no CORS whatever the video's `crossorigin` says (HTML, "poster frame"). Firefox 161 does so | The Chrome agent asks for it as the word says: `cors`, with cookies for `use-credentials` alone; every other agent as HTML says | An agent that says it is Chrome sends what Chrome 159 sends (captured from our own pages); without that reason yonder keeps the standard's rule | `way_identity_t.poster_cors`, yonder `posters_turn`; VIDEO.md § 8 |
| Firefox 161 plays a sound or a video whose first request is answered with a 206 that has no `Content-Range` | The load fails, under every agent, as it does in Chrome 159 (both captured from our own pages) | Such an answer does not say which bytes came, and bytes from another place would be read as the file's beginning | yonder `media.c` (`head_taken`); AUDIO_YONDER.md § As built (Y.2.3) |
| Firefox 161 takes a beacon of any length: one of 65,537 bytes, and four of 105,537 together, were sent and answered `true` (captured from our own pages) | `sendBeacon` answers `false` past 64 KiB of bodies out at once for a document, under every agent | It is the Beacon standard's rule and Chrome 159's: a page being left cannot keep the network busy. The page hears `false` and may send less | `OS64_DOM_OUTLIVING_MAX`, `outlive.c`; ORIGIN.md § 13a |
| Chrome 159 sends a beacon whose `Blob` has a type that is no MIME type (`"no type"`) with no `Content-Type`, in `no-cors` mode | The type is sent as written, in `cors` mode, so another origin is asked first | The Beacon standard's rule, and what Firefox 161 sends; the refusal is the safe side of a header nobody can name | `send_beacon`, `userland/libdom/fetch.c` |
| A request that outlives its page has no limit of time while the browser runs; one that quits says nothing of how long it waits. Chrome 159 lets one end after its tab has closed, however long that is, and as it quits waits for no answer | A closed yonder window is a program ending: its beacons and `keepalive` fetches are given 2 s from the window's going, less what its pages' last events took, then cancelled | Each window is a program, so nothing would outlive it otherwise; the number is ours, enough for a connection to be made and a small body sent and answered | `OUTLIVING_LEAVE_MS`; ORIGIN.md § 13a |
| A page being left may keep the next one waiting: Chrome 159 ran a `pagehide` listener of 3 s to its end, the next page after it (captured from our own pages) | 2 s for all of a page's last events together, or the person's limit on a script where that is less; the one running then is ended and no later one is raised | The person asked for another page. yonder's own limit on a script may be a minute, which is far too long to hold Back | `LEAVING_MS`; LEAVING.md |
| A plain `fetch` a page makes from `pagehide` reaches the server however large its body: 5,000,000 bytes did (Chrome 159, captured from our own pages) | One made while the page is being left counts against the 64 KiB a document may have out past its going, and fails beyond that | It has to outlive its page to be sent at all, so it is held to what every request that does is held to; a second budget for it would let a page being left keep the network busy | `outlive.c`; LEAVING.md, ORIGIN.md § 13a |
| A redirect's own `Referrer-Policy` is the policy of the next hop's `Origin` as well as of its `Referer` (Fetch judges each hop by the request's policy then). Firefox 161 does so: a form's POST a 307 sends on with `no-referrer` arrives with `null`, and one that began under `no-referrer` names the page once a 307 says `unsafe-url` | For a form's POST the redirect's word moves the `Referer` and not the `Origin`, which stays judged by the policy the form was sent under, whatever the agent. A script's request keeps the standard's rule, but for a POST outside `cors` mode by the Chrome agent, whose `Origin` no policy moves (the row above) | It is Chrome's rule for a navigation. A page that asked to be hidden stays hidden whatever a server on the way says; and a page that did not has its name kept within the origin it posted to, off which the form's row sends `null` | `way_navigation_origin`; ORIGIN.md § 11 |

---

## The tree & filesystems

| Unix/Linux | os64 | Why | Recorded |
|---|---|---|---|
| /usr split, /sbin, /usr/local sediment | /bin holds ALL executables; /lib, /etc, /home, /tmp, /dev later; NO /usr ever | The /usr split was Ken and Dennis's 1971 disk shortage (a full RK05), not a design | SUCCESSION #7 |
| fstab + mount(2) | fstab's one row conflated WHAT mounts (local policy) with WHERE (now the disk's own business — a partition mounts at its GPT label). os64 splits them: `/etc/mounts.conf` lists only WHAT joins the namespace at boot (`mount = <name> [/where] [ro]`, gui.conf's whole-list rule; absent file = the authored-GUIDs default sweep — the old Windows-safety allowlist demoted from gate to default). Runtime mount(52)/unmount(53) since 2026-08-30: `mount` names a PARTITION (GPT name or GUID — PARTLABEL-first, where Linux ended up), never a device path, and any partition it can name is mountable — naming is the deliberateness | Boots self-describing; the not-fstab is a list of names, no columns to drift; Windows-safety kept where the accident lived (the uninvited sweep) | vfs.c, os64/mount.h, CLAUDE.md |
| A mount point must be an existing directory | The mount table IS the namespace at that level (Plan 9's view, ratified 2026-08-30): the point itself need not exist, only its PARENT must be a real directory — so `ls` never invents one. Unix mounts OVER a directory because a second RK05 needed a name inside the first one's tree (1971) | No empty stub directories to curate | vfs.c vfs_mount_explicit |
| lsof duplicates a shared hold per process (`txt`/`mem` rows for every instance running one binary) | One kernel-held row per ACTUAL open: a dyn-linked program's image is held once by the shared-object registry however many instances run, and `/sys/openfiles` says so — lsof prints it under `kernel`, not once per task. Linux duplicates because its lsof's *source* is per-process (`/proc/pid/maps`); the shared `struct file` under its hood is just as singular, never shown. Ratified 2026-08-31: "duplication would just be for the sake of parity, which we don't do." Per-task attribution stays available in `/proc/<pid>/maps` for any tool that wants the other view | The ledger answers "how many holds keep this busy?" without counting ghosts | /sys/openfiles, lsof(1) |
| df(1) reads statfs(2) | df reads `/sys/mounts` — a FILE (the /proc/self/tty doctrine): one line per mount with fstype, device, GUID, mode, totals from each fs's `space` fop. lsblk reads `/sys/block` the same way | One `cat` answers what a syscall would; the tools are trivially HIS to write | sysfs.c |
| Path hygiene scattered everywhere | ONE canonicalization point (`vfs_canonicalize_path`, at chdir/open); cwd stored canonical, kernel-owned | Path hygiene happens in exactly one place | ABI #15 |
| Mouse on a text console is a USERLAND DAEMON (gpm, 1994) reading /dev/mouse and handing the selection back through `ioctl(TIOCLINUX)` | In the kernel, beside the pieces it needs: `vt_select.c` reads the events the compositor already drains, the console's own cell grid, and the kernel clipboard | gpm was a daemon because of where Linux's pieces LIVED — the mouse was a character device with no in-kernel consumer, while the highlight and the paste were always kernel code. os64 holds all three on one side already; a daemon would mean inventing a /dev/mouse to export events and a control path to feed them straight back in. The seam stays open if selection POLICY (word/line modes — gpm's real value-add) ever wants userland | CLIPBOARD.md § slice 4, vt_select.h |
| A clipboard is a windowing-system API (X11 selections, Win32 `OpenClipboard`) with TWO buffers — PRIMARY and CLIPBOARD | ONE buffer, and it is a FILE: `/sys/clipboard`. `cmd > /sys/clipboard` copies, `cat /sys/clipboard` pastes. No new syscall, no GUI dependency — a headless text VT has the same clipboard the desktop does | Content belongs in the byte-stream world, where pipes and redirection already work; forty years of X11 users pasting the wrong buffer is the argument against two. **Convergence with Plan 9**, which served snarf as `/dev/snarf` for the same reason — os64 files it under /sys because its /dev is the narrower Unix-shaped one (stateless devices), not Plan 9's service namespace | CLIPBOARD.md, sysfs.c |

---

## /proc

| Unix/Linux | os64 | Why | Recorded |
|---|---|---|---|
| /proc = processes + cpuinfo + meminfo + sys + everything | Processes ONLY. Ever. Kernel state will get its own mount with its own name | "Designing it here is exactly how Linux's /proc happened" | PROC.md § constitution |
| Threads fudged under `task/` | Threads first-class: `/proc/N/thread/T/` | They ARE first-class in the kernel | PROC.md § namespace |
| Mixed formats (positional stat, key: value status) | TEXT, `key<TAB>value`, one record per line, everywhere | One parsing contract for ps/top/free | PROC.md § format |
| Writable knobs sprinkled around | NOTHING writable except `ctl`; reading ctl prints its own vocabulary | Self-describing control surface | PROC.md § ctl |
| `/proc/self` | Absent until a program demands it | Consumer-driven, like everything | PROC.md § not here |
| `/proc/N/mem` | `maps` for the listing; `mem` name RESERVED for byte-readable address space when a debugger wants it | Names mean things | PROC.md |

---

## The library (libos64 vs libc)

| Unix/Linux | os64 | Why | Recorded |
|---|---|---|---|
| `strcpy`/`strncpy`/`strlcpy`/`strcpy_s`/... (50+ ways to copy a string) | ONE: `os64_strcopy(dst, cap, src)` — always terminates, returns the length src wanted | strlcpy's semantics adopted on merit, renamed (the 'l' tells a reader nothing); strcpy and strncpy deliberately absent | str.h |
| `strcmp` three-way for everything | `os64_streq` returns bool; ordering arrives when something needs to sort | "strcmp()==0 means equal" has confused people for fifty years | str.h |
| `getopt` (optind/optarg globals, argv permutation) | `os64_args`: caller-owned struct, table-driven, argv NEVER touched, `--help` falls out free | A global cursor makes two loops eat each other | args.h |
| `environ` as `char**` of "KEY=VALUE" strings | Env block: packed `key\0value\0` pairs behind a header, read-only in the address space; `os64_env_next` walks it with a CALLER-owned cursor, handing back copies | Real keys, no re-splitting, no writable shared state | env.h (abi) |
| `crt0` | `launch` | Names mean things | SUCCESSION #3, launch.S |
| libc as the world | Freestanding libos64, `<os64/...>` headers, shipped as `/lib/libos64.so` since 2026-08-22 | os64 owns the whole world here | LIBOS64.md |
| `ld.so` — a userspace dynamic linker named in every dynamic binary's `PT_INTERP`, exec'd by the kernel, which then loads the real program | **THE KERNEL IS THE DYNAMIC LINKER.** No ld.so, no PT_INTERP (app.ld discards `.interp` outright), no auxv rendezvous. `shared_object.c` reads, relocates and caches each page on first touch | SunOS 4.0 put the linker in userspace in 1988 so it could be *replaced*; os64 wants the opposite — ONE loader that can hand the same physical page to every task that maps the library. A per-process userspace linker relocates per process and shares nothing | shared_object.h, app.ld |
| Lazy PLT binding through `_dl_runtime_resolve` | Every relocation on a page is applied eagerly the first time that page is touched. There is no resolver trampoline to enter | Lazy binding buys startup time by adding the single most fragile mechanism in dynamic linking. Per-page laziness already gets the win — an untouched page costs nothing — without a runtime resolver at all. (It is also where libChrisOS's internal calls used to crash) | LIBOS64 § fingerprints |
| Libraries export variables freely; non-PIE executables reference them through `R_X86_64_COPY` relocations | **libos64 exports functions, not variables.** Zero COPY relocations exist anywhere in os64, and the one global that would have needed one (`__os64_env`) became a function argument instead | A COPY relocation gives the executable its own copy of a library's variable and quietly redirects the library's references to it. It is the ugliest corner of the format, and os64 got to skip it entirely for the price of one parameter | env.c, launch.S |
| Every executable at the same address (`0x400000` non-PIE, random bias for PIE) | Every app at its OWN fixed base, hashed from its name | Only because the debugger sits *outside* the MMU: host GDB on QEMU sees one flat address space and cannot tell two processes apart. A no-MMU technique paid for by a machine that has an MMU. Retires the day an in-OS debug server exists | app_bases.py |
| `LD_LIBRARY_PATH`, `RPATH`, `RUNPATH`, a search-path algorithm with cache | `DT_NEEDED` name → `/lib/<name>`. One directory, no search, no cache, no environment override | Nothing has asked for a second answer, and every mechanism above exists to resolve a conflict os64 does not have | shared_object.c |
| Buffered stdio as the default | Raw handles first; buffered layer is a future second phase | Consumer-driven growth | LIBOS64 § gaps |
| `char`/`short`/`int`/`long` where width matters | stdint names everywhere in new code; no u8-style aliases either | The width IS the contract | house convention |
| snprintf's (dst, size) vs strcpy's (dst, src) argument chaos | (destination, its cap, source) everywhere — buffer and bound always adjacent | One shape to remember | str.h, fmt.h |

---

## The shell (husk)

| Unix/Linux | os64 | Why | Recorded |
|---|---|---|---|
| Fat shells (builtins that duplicate utilities) | husk does NOTHING a real program can do | Zero feature duplication, thin forever | husk.c header |
| `$PWD` env var (drifts from reality) | `$CWD` fetched LIVE at expansion; the env seed that lied was deleted | A cache that can lie is worse than a syscall | husk expand_line |
| `kill %1` job notation | Job reports print job number AND task number — the task number IS the handle you type into `/proc/N/ctl` | No second process-naming scheme | husk job_announce |
| Shells glue newlines onto ragged output | Shell adds NOTHING; GENERATORS terminate their own last line, FILTERS are byte-faithful (`cat < a > b` must equal `a`) | State it the two-clause way — the short form caused a real bug | roadmap memory 7/19 |
| `2>&1` binds POSITIONALLY — stderr gets whatever stdout was bound to at the moment the token was read, so `cmd 2>&1 > f` leaves stderr on the terminal | `2>&1` (and `>&2`, `&>`) bind LAST, to the other stream's final destination — file, pipe or console — wherever on the line they were written | Forty-five years of tutorials carry a paragraph explaining the positional rule; nobody has ever *meant* it. Chris, 2026-08-28: "the other way just sounds annoying." The rest of the vocabulary is Bourne's verbatim: the digit is the handle number, `2>>` appends, `&>` is bash's 1989 both-streams shorthand | husk extract_redirections |
| Two kinds of variable: shell variables are private until `export`ed into the environment (Bourne 1977; csh's `set` vs `setenv`) | ONE kind. `NAME=value` sets an environment variable; `$NAME` reads it; children inherit it; `export NAME=value` is the same act under its older name | The split was a PDP-11 economy (the environment is copied at every exec) that became a silent trap — a child that cannot see a value says nothing, so everyone exports everything and pays for a distinction they never use (Chris: "95% of the time I used export"). One namespace means a variable means the same thing at the prompt, in a script, in a `for`, and in the child. Costs, accepted: a loop counter leaks into children's environments; nothing is kept from a child by default — `env -u NAME command` withholds one variable from one program, and the day os64 has secrets in scripts, the answer is a `local`-shaped verb, not a private tier. Refused on purpose: a case-of-the-name rule (uppercase flows, lowercase stays) — magic hiding in spelling. Ruled 2026-08-28 | husk run_assignment |
| `` `cmd` `` backquote substitution, and `$(cmd)` forks a SUBSHELL | `$(cmd)` only (Korn 1983 — nests, quotes sanely); the inner line runs IN THIS SHELL, one expansion depth down | No second spelling for one idea. In-process because the inner text must reach exactly one parser — expanding it in the outer shell and again in a `husk -c` child would hand substituted values to the second parser as syntax (PR #28's rule). Consequences, deliberate: a builtin inside `$()` acts on THIS shell (`$(cd /x)` moves you) and its output is not captured (builtins write to the console, not through the capture pipe — `$(pwd)` works because pwd is a program); `$?` after the line is the LINE's — with Bourne's one exception, adopted 2026-08-29 when the first `x=$(cmd)` needed its verdict: a bare assignment answers with the substitution's status (the value IS the command there), while `echo $(false)` stays echo's 0 | husk run_substitution / run_assignment |
| Bracketed paste (`ESC[200~`/`ESC[201~`, xterm 2002) so the shell can refuse to run a pasted newline | NOT IMPLEMENTED, deliberately. gterm's right-click writes the snarf to the pty master as if typed; a pasted newline RUNS the line | Chris's ruling, 2026-08-21: "I am a smart guy. If I want to run multiple lines I copy multiple lines. If I want to review first, I review before copy or copy one line at a time, no newline." The wrapper exists so a shell can second-guess its user; os64 has one user and he is not asking for that. (The copy side helps: a one-row copy carries no trailing newline, so it lands on the prompt un-run) | CLIPBOARD.md § slice 3, gterm.c |

---

## Scheduled work (cron, 2026-08-29)

| Unix/Linux | os64 | Why | Recorded |
|---|---|---|---|
| Five compressed fields — `0 3 * * 1` — where day-of-month and day-of-week are OR'd, not AND'd | Words, left to right: `@reboot`, `every 5m`, `every 2h`, `daily 03:00`, `weekly sun 04:30` | The five fields are compression for a file parsed by a tiny C program and typed on a teletype. Nobody reads `*/5 2-4 * * 1-5` right the first time, and the dom/dow OR has surprised people for forty-five years. What os64 gives up is range and step expressiveness; it buys that back the day something asks for it | cron.c header |
| cron runs in LOCAL time, so DST gives it an hour that never happens and an hour that happens twice — a real source of jobs that run twice or never, which Vixie documented and worked around rather than solved | UTC, always, read straight from the kernel epoch rather than through anybody's `TZ` | The system clock is UTC by ruling (the sysfs arc); a UTC cron simply cannot have the bug. Cost, stated in `/etc/crontab` rather than hidden: `daily 03:00` is 03:00 UTC | cron.c `utc_now` |
| `*/5` is a calendar match; interval schedulers elsewhere measure from last run | `every 5m` is a CALENDAR MATCH too — minute % 5 — which makes every schedule STATELESS | Due-ness becomes a question about the clock alone, so nothing survives a re-read and a restarted cron is exactly where a running one would be. The wart, stated: `every 7m` is lumpy at the hour (60 ∤ 7). No cron has ever been otherwise | cron.c `job_is_due` |
| Per-user spools plus `crontab(1)` to manage them | One file, found on the config search path, and no command | `crontab(1)` exists to enforce per-user permissions on a spool directory. os64 has neither users nor a spool, so the command would be a wrapper around `scribe` | cron.c header |
| `/etc/crontab` is one file; user tables live elsewhere | `/home/crontab` MERGES on top of `/etc/crontab` | A crontab is a LIST, not a setting — the `hosts` treatment (Chris, 2026-08-22), for the same reason: your jobs should join the system's, not erase them. Consequence, stated in the file: adding a crontab cannot turn a system job OFF, only add to it | cron.c `load_crontabs` |
| cron MAILS a job's output to its owner | Output goes to the console and the log; the exit status is logged for every job, not just failures | There is no mail. The log is where you go looking for "what happened while nobody was watching", and "nothing was printed" is not an answer you can act on | cron.c `reap_finished` |
| `@reboot` is a scheduling verb because Unix already had rc scripts and Vixie needed a hook an unprivileged user could reach | `@reboot` is os64's ONLY boot hook, because os64 has no init at all | Kept knowingly, not inherited: `husk.rc` runs in EVERY shell (VT1 and VT2 both), so a system service started there starts twice — the bug that moved the desktop's startup list out of it. The day os64 grows an init, cron becomes its tenant and this row gets revisited | kernel.c cron launch |

---

## Kernel-internal doctrine (not ABI, but porters should know)

| Convention elsewhere | os64 | Why | Recorded |
|---|---|---|---|
| `free(NULL)` is a no-op | `kfree(NULL)` PANICS **in the kernel**; userland `os64_free(NULL)` IS a no-op, as it has been since V7 | Kernel-side, NULL is a wild pointer's favorite disguise; ring-3 side, refusing it would only make every caller write the same `if` | CLAUDE.md fingerprints / MALLOC.md |
| malloc returns dirty memory | **Kernel:** EVERY allocation zeroed at the allocator choke point. **Userland (2026-08-15):** a fresh block is kernel-zeroed and a RECYCLED one holds 0xA5 poison — `os64_malloc` promises neither, `os64_calloc` promises zero and skips the memset when the memory is provably virgin | One kernel choke point kills the "uninitialized" bug class; at ring 3, poison catches use-after-free (a tripwire beats a favor), and the zeroed-region guarantee makes calloc free on first touch | CLAUDE.md / MALLOC.md |
| Heap statistics need LD_PRELOAD or a debug build | `cat /proc/<pid>/heap` — malloc publishes one struct, the kernel renders the file, `watch` makes it a live profiler | The allocator is the only thing that knows its own shape; a report is cheaper than an interposition mechanism | abi/os64/heap.h, PROC.md |
| Eager full direct map (Linux) | Lazy HHDM: mapped exactly while allocated; freed memory FAULTS on touch | A designed use-after-free tripwire | CLAUDE.md § HHDM |
| KPTI (unshared kernel half) | Shared U/S-protected kernel upper half | Deliberate for os64's threat model: we run our own binaries | DEBTS not-debts |
| `stty raw` / `cbreak` / termios (a dozen bits, an ioctl, and `stty sane` for the day a program dies with them flipped) | ONE bit per terminal — Ctrl+C and Ctrl+D are bytes, or they are SIGINT and EOF — set by writing `raw`/`cooked` to `/proc/self/tty` (foreground task only) and cleared by the kernel when that task exits | The console never had line buffering or echo to switch off, so those two interpretations were the whole discipline; a file because that is how a program already asks "what is my terminal"; kernel reset because a deaf seat is the one failure `stty sane` exists for | SIGINT.md § Raw mode |
| Log rings drop-and-count | NEVER drop a byte — buffers grow (16MB/core), the drainer hands off to a ring-3 daemon rather than paying 115200 baud, and panics write serial direct + emergency flush. **REFINED, not reversed, 2026-08-18:** at the WALL — ring full, nothing draining, growth impossible — the rings now keep the NEWEST entry, overwrite the oldest, and COUNT it (`buffer->lost`, reported by /sys/log). What that replaced was a PANIC after two billion spins, so the honest framing is Chris's own: *"never drop a byte is aspirational."* The choice at that moment is not whether to lose lines but which, and a panic loses all of them plus the machine. Drop-and-count remains rejected as an operating MODE; this is the behavior at the end of the road, and it is loud | Chris's motto, load-bearing — and the corollary decides the tie: the byte that matters most is the last one | SUCCESSION #4; log.c `LOG_FULL_PATIENCE_SPINS` |

---

## If a Linux-compat layer ever happens (the shim's shopping list)

- **Syscall personality**: Linux numbers/semantics → os64 table at the
  boundary (the FreeBSD Linuxulator / WSL1 shape). Biggest fights: errno
  synthesis from the RAX:RDX pair, `struct stat`/`dirent` translation,
  brk emulation over map() (a fake heap region), kill → ctl writes.
- **Name-shim library** for source/link-level ports: the strcpyXYZ family →
  `os64_strcopy` et al. (glibc itself finally adopted strlcpy in 2.38/2023 —
  the direction of travel is ours.)
- **The rows above are the spec.** Anything in "Kept on merit" is free;
  everything else is a translation entry.

## SSH access

SSH public keys authorize access to the machine, not to a per-user account.
os64 records the username from an accepted SSH login but has no user database
or per-user permissions to apply. The v1 server supports ECDSA P-256 keys,
non-PTY exec, and a STREAM-PTY shell, with one session channel per connection,
and local forwarding (`ssh -L`) to this machine's loopback only.
Unsupported authentication and channel features are refused on the wire;
see SSHD.md for the bounds and supported OpenSSH client.

## The screen as a device (`/dev/glass`, 2026-09-23)

Any process may watch the screen through `/dev/glass`, and with mode `"u"`
type and point on it, because os64 has no users to refuse: the same machine
lets any process read `/proc/<pid>/mem`. X11 and Wayland gate the
equivalent on a display connection's authority. Here the gate is who can
reach the machine at all, and for remote viewers that is sshd's key check
(REMOTE.md: vncd listens on loopback only). The device is also shaped
differently from `/dev/fb0`'s memory map: a read returns a CHANGED
rectangle and blocks until there is one, which is what a remote viewer
needs, where a flat framebuffer file would make every reader diff frames
itself.

## The browser's script binding (libdom)

Parts from the DOM Standard rather than from Unix, recorded here because a
page's script can see them.

- **Iframe retirement is bounded retention.** The F.3 foundation keeps
  departed and failed contexts/native shells until root teardown. All consume
  the cumulative 65-slot limit and aggregate byte caps. Admission uses an
  8 MiB engine allowance for full DOM setup and sibling work. Ordinary
  departure stops document-owned activity while retained objects and direct
  function calls remain usable under the live caller's budget. F.15 tracks
  independent reclamation; F.11 requires that proof or accepted session-churn
  measurements. `IFRAME_F3_RETIREMENT.md`; libdom `LIBDOM.md`.
- **Child overrun recovery is explicit and limited.** F.16 can contain a
  completely attributed plain child EXECUTION episode after engine/native
  unwind and preserve independent sibling work in an opted-in DOM cluster.
  Checked settings, Streams use, job-cap exhaustion, pending engine work and
  other unsupported scopes retain global fallback, as do memory, clock,
  cancellation and host failure. Yonder's primary-only policy remains terminal.
  F.11 must evaluate the supported subset for its actual host or explicitly
  accept fallback; it cannot infer checked-settings recovery from F.16's
  completion. `IFRAME_F16_HOST_ACCEPTANCE.md` records the proof and exclusions.
  These foundations do not enable frame browsing or reclaim realm slots.
- **A frame can be refused a window.** In HTML every connected iframe has
  a navigable; here a frame's window is made when script first reads it,
  and a page has room for 64 frame windows (the 65-context cap above,
  which departed frames keep using) and a host may make none. A frame
  refused one is still counted by `window.length`, but its
  `contentWindow` and `contentDocument` read null, its index reads as no
  property (`frames[i]` is undefined, `i in frames` false), and its name
  names nothing; it is not asked for again until its iframe is moved, or
  leaves the document and comes back (libdom `frames.h` § THE HOST'S HOOK,
  IFRAME.md F.7.16 as built). yonder refuses one when the page has made its
  64 frame windows, departed ones counted, and when the page's script
  memory has too little room left for another (departed ones keep theirs),
  and says which in one FAILED line on the page's record (`frame: not
  admitted: ...`; yonder.c § Frames, IFRAME.md F.7.4 as built). Other
  browsers keep making frames past any such count.
- **A cross-origin frame is found by the name its iframe gives it.** HTML's
  set of names a window answers for its frames holds the children whose
  document is same-origin with the window's own, so by the standard
  `window["name"]` misses a cross-origin child and `parent["name"]` throws.
  Chrome 159 and Firefox 161 both give the child, to the window itself and
  to a frame of any origin asking its parent, and neither passes WPT's
  `cross-origin-named-access.sub.html` (at a699fb16, served to each: Chrome
  fails its first two tests and passes the third; Firefox fails all three).
  libdom gives it as Chrome does: a child is given by its name when it is
  same-origin with its parent, or while the name it is called is the one its
  iframe's `name` attribute reads. The two browsers part after a rename: a
  name a cross-origin child gave itself is given by Firefox to a
  cross-origin asker and by Chrome to nobody, and a same-origin child whose
  attribute changed keeps its old name in Chrome and takes the new one in
  Firefox. Of two children called one name the first decides, given or not.
  It lets nobody reach a window they could not, since the same child is
  `parent[0]`. A name a cross-origin child chose for itself is given to
  nobody, but its parent can learn one it guesses, by writing the guess on
  the iframe and looking it up; so it can in Chrome and Firefox. The
  frames-f3 kit's `sibname/` holds the captures (window_proxy.inc
  `window_child_given`; IFRAME_F4_WINDOW_PROXY.md).
- **`"name" in parent` answers across origins.** For a parent of another
  origin, the has-check answers true for a name that gives a frame (the entry
  above), as Firefox 161 does and as HTML's algorithm reads for a name in its
  set (its own-property step finds the frame); Chrome 159 throws
  SecurityError there. For a name that gives none all of them throw.
- **A frame runs its timers, messages, animation frames and animations'
  update step, and nothing else of its loop.** With `frames = on` a
  frame's window takes turns with the page's in yonder's loop, one task a
  pass across the page and its frames in tree order (IFRAME.md F.7.5 as
  built), so a frame's due timer can wait a pass for each realm with work
  ahead of it. What a frame's script does not get: its
  `requestIdleCallback` is never called; its `ResizeObserver` and
  `IntersectionObserver` callbacks are never called; its window hears no `resize`,
  `scroll`, media list change or `popstate`. Each is a DEBTS.md row; other
  browsers deliver all of them.
- **What a deferred script queues runs after `DOMContentLoaded`.** HTML's
  text runs the tasks a document's last deferred script queued before
  `DOMContentLoaded`, which it queues behind them, and the web platform test
  `html/syntax/parsing/DOMContentLoaded-defer.html` asks for that order. Chrome
  159 and Firefox 161 both fail it: they fire the event in the task of the
  last deferred script. yonder does as they do, so it fails the test with
  them; this is a difference from the text and from no other browser
  (LOAD_ORDER.md § 7).
- **A frame sent straight to a sound does not play it.** Whatever the
  scripts setting, the frame shows an empty document of the sound's final
  address's origin and the page's record has a MISSING line, where other
  browsers play it. A picture is shown, in the document a page shows one
  in (yonder.c § A frame's load).
- **A file sent to a frame is asked about, never saved unasked.** Chrome
  159 saves a file a frame is sent to, a page's own `src` included, without
  a word (IFRAME.md § A file aimed at a frame). yonder asks first, with
  the question a page's own file is asked with, and nothing reaches the
  disk without a Yes. A file a page only embeds, which nobody pressed for,
  raises no question: the frame's box names it and has a Save button
  (IFRAME.md § A file nobody pressed for). A `data:` file (DEBTS.md) and a
  file that answers a POST, both of which Chrome saves, are not saved here,
  in a frame or in a page.
- **A frame's navigation aborts its document at the frames' turn, not
  inside the act that asked.** Chrome 159 aborts the document a frame
  shows as the navigation starts, as HTML's navigate does (the frames-f3
  kit's `chrome_f315.txt`), and so does yonder (yonder.c `frame_abort`,
  IFRAME.md § A frame's navigation aborts its document): its parse stops
  where it is and the rest is thrown away, what it had parsed is styled
  and its frames and pictures load; the script its parser waited for, its
  `defer` scripts and its deferred modules never run; its async scripts
  and modules, the scripts a script inserts, its timers, messages and
  fetches run on; its `readyState` turns "complete", its timing has
  `domComplete` and no load, and its `DOMContentLoaded`, its `load` and
  its iframe's `load` never come. Where they part: Chrome's readiness is
  "complete" before the asking act's next statement, yonder's at the
  frames' turn that starts the navigation, so until then the document is
  as it was and its parse may go on (an ask made by a script the parser
  ran lets the parse's next stops run in the same pass). Chrome fires the
  abort's `readystatechange` inside the act; yonder at the frame's next
  turn, and not at all when the new document commits first (`ab`, `y`)
  or the frame is removed, whose held document reads "complete" all the
  same (`i2`). A frame of the aborted document is not aborted in
  either, and loads on, but Chrome fires no `load` in it (`gk`, one
  capture, its cause unknown) and yonder does. A navigation answered 204
  or 205 commits nothing and the frame keeps the aborted document
  (IFRAME.md § No content); its parent's `load` waits in both for that
  document's frames still loading and, when a navigation parsed it, its
  sheets (`a`, `gk`, `wa`), and in Chrome for such a document's pictures
  and `async` scripts as well, which hold no frame's `load` in yonder
  (DOM_D7.md § Booked; DEBTS.md).
- **A frame's navigation refused before it starts replaces its document
  with an empty one.** yonder judges some navigations before they start
  and refuses them with an empty document, an opaque origin's or, past
  the nesting bounds, its parent's (yonder.c `frame_fails`), so the
  document the frame showed goes at once. Chrome 159 leaves that document as it was for a `file:` address
  asked from an http page, which runs on and loads (the frames-f3 kit's
  `chrome_f315.txt`, `fi`), and for an address of a scheme it does not
  know aborts it and keeps it, as after a 204 (`ex`). yonder's other
  refusals before the start were not captured.
- **A `Content-Security-Policy` line too long to read sandboxes with no
  allowances.** libfetch reads a header line of `HTTP_LINE_MAX` (8256
  bytes) at most and offers a longer one by name with no value; yonder
  cannot tell what such a line allows, so a document whose response
  carries one is sandboxed with every flag (`way_csp_sandbox_hear`,
  IFRAME.md § Sandbox, as built in F3.19). Chrome 159 reads the line and
  honours its allowances at 12 KB and at 68 KB (the frames-f3 kit's f319
  captures; about 290 KB is a network error there), so a page sent a
  sandbox line between the two sizes runs its scripts, or keeps its
  origin, in Chrome and not in yonder. Failing closed was chosen over
  raising the line limit for one header: a refusal a page did not ask for
  breaks the page, while an allowance it did not ask for would be the
  escape the sandbox exists to stop.
- **The parser's iframe with no `src`, or `about:blank`, hears its `load`
  where the parse stops, not where the iframe is.** Other browsers fire
  that `load` at the insertion: inside the call for a script's, and, for
  the parser's, by stopping the parse at the iframe (Chrome 159, the kit's
  `chrome_f35.txt`, K20). yonder fires a script's inside the call too,
  but the parser's at the parser's next stop, before any script of the
  window runs (libdom `frames.h` § THE BORN BLANK'S LOAD, IFRAME.md § The
  born blank's load), so a listener of it may find later siblings the
  same parse slice inserted, which in other browsers are not there yet.
  Stopping the parse at every iframe would cost every page with frames a
  parser stop each.
- **A page's `load` waits for its frames 10 seconds at most.** A
  document's `load` waits for every frame it holds that is loading, as
  HTML has it, but only `FRAMES_WAIT_MS` (10 s) from the moment the
  document's own conditions are met (a page shown, a frame's parse over);
  then it fires, the page's record says which frames held it, and a frame
  that finishes later still fires its own `load` and its iframe's (yonder.c
  `frames_wait_begin`, IFRAME.md F.7.8 as built). Other browsers wait
  without bound, so one stuck frame holds the page's `load`, and every
  script that waits on it, for as long as it is stuck; a frame can be
  stuck in yonder for yonder's own reasons, a feature it lacks or the
  loads' queue.
- **A frame's navigations add no history, so `replace()` and `assign()`
  are the same in a frame.** In other browsers a frame's navigation adds an
  entry to the page's joint session history, Back undoes it, and
  `location.replace()` is the way to spare one. yonder's frames have no
  entries: a frame navigated by any member of `location` loads its address
  and adds nothing, Back leaves the page, and `replace()` has nothing to
  spare (yonder.c `page_navigate`, IFRAME.md F.7.22 as built; DEBTS.md,
  "Back does not step a frame's navigation"). At the top page the two
  stay apart.
- **A frame's own fragment navigation moves after its task.** A frame's
  script that writes `location.hash` reads the old fragment back until the
  frames' turn performs the ask, after the task; HTML moves it inside the
  setter, as yonder does at the top page (DEBTS.md, "A frame's own
  `location.hash = x` is seen by its script only after its task"; tracker
  row F.7.23).
- **A navigated-away window's member, called on its frame's window proxy,
  answers for the old window.** Code that kept one of the old window's
  own members (`const get = Object.getOwnPropertyDescriptor(window,
  'document').get`) and calls it on the proxy after the frame has moved
  on (`get.call(frames[0])`) is answered about the old window, its old
  document; Chrome 159 answers about the window the proxy shows now. The
  old code's bare names (`document`, `setTimeout`) reach libdom with the
  same receiver as that call, and Chrome answers those about the old
  window, so libdom takes its frame's proxy as the old window for both
  (libdom `core.c` `d_member_callback`, IFRAME.md § A retired realm). A read
  through the proxy (`frames[0].document`) finds the new window's member
  and answers as Chrome does, and so do the members answered from the
  frame's browsing context (`name`, `length`, `parent`, `top`,
  `frameElement`, `closed`, `opener`, `close`, `location`), kept or bare:
  they answer for the window shown now and hold their caller to it
  (`core.c` `d_context_window`; kit `chrome_f36x.txt`). A Location
  OBJECT kept from the old window follows the frame's document shown now, its entry held to that document's origin
  (`window.c` `location_member`, IFRAME_F4_LOCATION_CONTEXT.md), so the
  page reads the new address through it and its setters navigate the
  frame, where Chrome reads the old document's address and navigates
  nothing (`kept Location href`, `kept Location hash set`).

- **A removed frame's window keeps every interface object**, as Firefox's
  does: `frames[0].XMLHttpRequest`, read after the frame was removed, is
  the constructor it was. Chrome 159 answers `undefined` for an interface
  object the page never read while the frame lived and the constructor for
  one it did (Blink installs them on first read, frames-f3 kit
  `chrome_f36b.txt`'s U rows), which is when the read happened, not
  anything a page can rely on. What the kept constructor makes then
  answers as Chrome's own kept constructors do, with the retired window's
  inert rows (libdom `inert_rows.txt`, internal.h § the owner's door).
- **A history state is at most 2 MiB of JSON** (`OS64_DOM_STATE_MAX`): a
  `pushState` or `replaceState` with more is a QuotaExceededError. The
  standard sets no number and other browsers allow more (Firefox 16 MiB).
  Two is sixteen times the largest a page has been seen to keep (a photo
  site's list of what it has loaded, about 125 KiB), and what a session's
  sixty-four entries can then hold is bounded at 128 MiB. It was 64 KiB
  until 2026-11-11, which that site passed. `dom.h` § HISTORY.
- **A Node member called on an Attr through `Node.prototype` itself**
  (`Node.prototype.appendChild.call(attr, x)`) is a TypeError, "an Attr is
  a Node with no place in the tree", where the standard would answer as
  the member does for any node with no children. Every `attr.x` is
  answered by `Attr.prototype`, which shadows each of Node's members with
  the standard's answer (LIBDOM.md § Attributes as nodes); the shared
  member takes a tree node, which an Attr is not. The comparisons
  (`isSameNode`, `isEqualNode`, `compareDocumentPosition`) are the
  exception: Node's and Attr's are one function, which takes either.
- **`window.close()` never closes the window.** HTML lets a script close a
  top-level window whose session history holds a single entry (a page
  opened in a new window, or the first page of one). In yonder the window
  is the person's: no page closes it, and `closed` stays false
  (`browsing.c`; LIBDOM.md § P1-W's rows).
- **`crypto.subtle` does its work on the call, not in parallel.** Web
  Cryptography computes "in parallel" and settles from a queued task;
  yonder computes before the method returns and settles from a task of
  no delay, one task for every answer waiting, in call order, so the page
  sees the answer when another browser's page would, its reactions in a
  task of their own (a page whose own timers hold its whole timer quota
  has its promise settled on the call instead). What a page can
  tell: the call holds it for as long as the work takes, which is long
  only for an input the size of its heap or a PBKDF2 iteration count in
  the millions. Its consequence, which no page can tell: a BufferSource
  argument is read where it lies rather than copied, read after the last
  algorithm is normalized as the spec copies it, since no page code runs
  between the read and the answer (`subtle.c`; WEB_CRYPTO.md § 5).
- **An HMAC key whose length is not whole bytes is cloned whole.** Import
  takes a length in bits, so a key of 1, 9 or 255 bits exists. In Chrome
  159 a message that holds one is lost: `structuredClone` answers `null`
  for the whole value and a worker receives nothing, at each of 1, 7, 9,
  15, 255, 257 and 513 bits, where 8, 16, 256 and 512 cross (frames-f3 kit
  `cryptokey/chrome_ck_bits.txt`). Firefox rounds the length up at import
  and clones what it has. Here the key crosses with its length and works
  as its original does; we do not build a `null` on purpose.
- **An offset inside a character above U+FFFF means the character's
  start.** CharacterData offsets count UTF-16 code units and such a
  character is two of them; the tree holds UTF-8, which cannot hold half of
  one. Where the standard would split the pair into two lone surrogates —
  `splitText`, `insertData`, `deleteData`, `replaceData`, `substringData`,
  and a live range's boundary — the offset, and the end a count reaches,
  snap down to the pair's first unit: `splitText` puts the whole character
  on the second side, and a deletion ending inside it leaves it whole
  (RANGE.md § 4, `h_utf16_byte`).
- **A frame's requests that its first document leaves behind fail a task
  later.** When a frame's born about:blank keeps its window for the
  frame's first same-origin document (libdom `frames.h` § A FRAME'S FIRST
  DOCUMENT), each request the about:blank still has out is cancelled, and
  its failure comes as a task of its own on the window's queue after the
  new document has taken the window, in the order the requests were made:
  a fetch rejects with TypeError, an XMLHttpRequest takes its abort steps
  (`readystatechange` at DONE with status 0, `abort`, `loadend`). Other
  browsers fire the same events inside the commit, before the new
  document's first script; here the commit runs no script, so the new
  document's first script can run before them (libdom `window_keep.inc`,
  fetch.c `d_requests_cut`).
- **A frame's first document keeps the frame's window only when the
  iframe was inserted with a `srcdoc` or an address.** HTML reuses the
  Window of a frame's initial about:blank for its first same-origin
  document however the address arrived. yonder does what Chrome 159 was
  measured doing (docs/design/pending/WINDOW_KEPT.md § What was measured
  and rule 1): an iframe inserted with no `srcdoc` and no `src`, an empty
  one or about:blank, and given one later, gets a new realm, as does any frame after a navigation
  to about:blank. The pinned WPT
  `html/browsers/the-window-object/window-reuse-in-nested-browsing-contexts.tentative.html`
  expects the window reused in five of its seven cases, and by this rule
  yonder reuses it in one, "iframe with initial src == same-origin
  resource.", as Chrome does; it gives a new window in the two that
  expect one. The page says it is outdated (whatwg/html#3267, the initial
  about:blank's issue).
- **A navigation to about:blank before a frame's first document commits
  keeps the born document.** In Chrome 159, setting such an iframe's
  `src` to about:blank before its first answer commits a new about:blank
  document on the same window, which fires the window's
  `DOMContentLoaded` and `load` again. yonder keeps the born about:blank
  for that navigation, as it does for every `src` of about:blank a frame
  that never navigated is given, and fires nothing at that window (the
  iframe has its `load`), unless the frame's sandbox has changed since its
  birth: then a new about:blank with the new sandbox is committed, in a
  new window. An about:blank with a fragment keeps the document whatever
  the sandbox, as Chrome keeps one no script wrote. The frame's next
  document gets a new realm in both (yonder.c `frame_navigate_to`); what a
  script put in the born document stays here and goes there (DEBTS.md, "A
  frame that never navigated keeps its document").
  An about:blank a script asks for by the frame's `location` is a new
  document in a new window, as in Chrome: of the asker's origin, except
  that one a local file's document asks for is a new opaque origin the
  asker cannot reach, as in Chrome. A `src` a local file's script sets to
  about:blank stays its parent's, reachable, where Chrome makes it a new
  opaque origin too (yonder.c `frame_blank`; frames-f3 kit
  `chrome_f32_file.txt`).
- **A frame keeps its window for its first document only while the window
  is at rest.** A fullscreen element or request, a Web Animation the
  window holds, or a CSS animation still running in the about:blank make
  libdom refuse the keep (`os64_dom_context_keep_prepare` answers BUSY),
  and the document takes a new window, where HTML would keep it
  (docs/design/pending/WINDOW_KEPT.md § Who does what).
- **A Selection taken from a kept window before its first document
  arrived throws from then on.** The keep gives the window a new
  Selection for the new document, and a script still holding the old
  one gets TypeError from every member it calls on it ("Expected a
  Selection": libdom `range.c` asks that the receiver is the window's
  Selection now), where other browsers answer it as an empty selection.
- **A navigation timing entry taken from a kept window before its first
  document arrived reads the new document's times.** Every getter of a
  PerformanceNavigationTiming reads the window's timing as it stands
  (libdom `performance.c`), so the about:blank's entry, held by a script
  across the keep, answers with the arriving document's milestones,
  where other browsers' old entry keeps its own values.
- **`HTMLLinkElement.as` answers for six destinations.** It reflects `fetch`,
  `font`, `image`, `script`, `style` and `track`, their case folded, and
  reads `""` for anything else, as Chrome 159 does
  (`tools/members/chrome159_link_as.txt`), because a page reads it back to
  learn what a preload may be for. WPT's `preload/reflected-as-value.html`
  asks for `audio`, `video`, `json` and `text` too, and Firefox 161
  answers them (`firefox161_link_as.txt`); its
  `html/dom/reflection-metadata.html` asks for HTML's whole list, `worker`
  and `sharedworker` among it. The attribute keeps what was
  written, and it is the attribute the loaders read.
- **`navigator.gpu.wgslLanguageFeatures` names thirteen features no shader
  here uses.** The WebGPU standard has the set say what the browser's WGSL
  compiler takes, and yonder has none, so the strict answer is an empty set.
  An empty set is no Chrome's answer, and no page can lean on a feature
  here, because there is no adapter, so no device and no shader module can
  ever exist: the set is safely ignored. It is Chrome 159's thirteen, in the
  order its window gave them in our capture
  (`tools/gpu_captures/chrome159_webgpu.txt`), in every realm; Chrome's own
  order differs from realm to realm. (`webgpu.c`, WEBGPU.md.)
- **`createImageBitmap` draws an SVG that has no size of its own** once both
  resize sides are asked for: the size asked becomes the picture's, and a
  rectangle is cut from the picture at that size. The standard says so and
  Firefox 161 does so. Chrome 159 resolves with a clear bitmap of that size
  (`tools/bitmap_captures/chrome159_pictures.txt`), which a page can only
  take for an empty picture. (`image_bitmap.c` `from_image`,
  IMAGE_BITMAP.md.)
- **A frame's `createImageBitmap` called with no receiver acts for the
  frame**, as WebIDL has a window's functions do and as every other of
  yonder's does; Chrome 159 rejects that one call with "Illegal invocation"
  (`tools/bitmap_captures/chrome159_bitmap_detached.txt`).

## The console's text (libjs, CHROME_LIKE.md CL.37)

A console call runs the page code Chrome 159 runs for it with nothing
attached, and no other; the line it writes is yonder's own, because Chrome
with nothing attached writes nothing anyone reads (`runtime/console.inc`).

- **The Formatter's directives are replaced in the line.** Chrome hands the
  Formatter's results to its inspector, which shows them; yonder's line is
  text, so `%s`, `%d`, `%i` and `%f` print their conversion's text, `%o`
  and `%O` the argument's text by the console's rules, `%c` and `%_` and
  their argument print nothing (that argument is still described, as Chrome
  describes it), `%%` prints `%`, and a directive left without an argument
  prints as written.
- **An argument prints as its text**, where an inspector shows a preview:
  a plain object is `[object Object]`, an element `[object
  HTMLBodyElement]`, an array its elements joined with commas, an Error its
  own `stack` when it holds one as a data string, else its ToString. The
  text is what Chrome's own describer makes of the value
  (V8ValueStringBuilder), so making it runs nothing Chrome does not run.
- **An argument whose text failed prints nothing**, its neighbours and
  their separators printing as usual; Chrome's inspector shows what it can
  of such a value. A line with nothing past its indent (`console.log('')`,
  `console.log()`) is not written, as Chrome's own log of the console
  writes no line for empty text (frames-f3 kit `chrome_f317r.txt`).
- **A line is at most 16,384 bytes of text**, then ` ... (N more bytes)`,
  cut at a character's boundary. The steps that make it still run to the
  end, so a page counts the same hooks run. Chrome keeps every byte.
