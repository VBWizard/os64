#!/usr/bin/env python3
"""The DOM host suite's whole run, in parts, across cores.

    tools/test_dom_host_parallel.py                 16 parts at a time
    tools/test_dom_host_parallel.py --jobs 8 --deadline 1800
    tools/test_dom_host_parallel.py --against serial.log
    tools/test_dom_host_parallel.py --only events,ranges   some parts, no proof

tools/test_dom_host.sh runs the whole run as one process per profile, one
case family after another, on one core: the gate for libdom, libjs and
libhtml takes most of two hours. This runs the same cases, built the same
way, as many processes at once.

HOW. The serial script builds both probes (DOM_HOST_BUILD_ONLY, into this
run's directory, its compiles DOM_HOST_BUILD_JOBS at a time), with its own
flags, its own gates and DOM_GC_STRESS read the same way. The probe's whole
run is written as PARTS (main() in tools/test_dom_host.c): `--parts` lists
them and `--part NAME` runs one. Each part of each profile is one process
here, with the environment this script was given (ASAN_OPTIONS and
UBSAN_OPTIONS included), its own log and a deadline, killed by its process
group at the deadline, and by a watchdog if this script is killed first
(THE WATCHDOG, below). Each part's time is kept in userland/obj/ and read
back by the next run, which starts the longest parts first (a part with no
time yet before every timed one) and gives every part one deadline: the
longest recorded time several times over (DEADLINE_FACTOR, within
DEADLINE_FLOOR and DEADLINE_CAP), unless --deadline names one. Not each
part's own time, because a part's name outlives what is in it: a family
added to a part, or a branch whose part of that name holds more, would
meet a deadline made from the smaller part's time.

Every part runs alone, and must come to the same counts alone as after any
other family: a family that measures a process's state (dom_warm_process
in tools/test_dom_host.c) makes that state first.

THE PROOF that this is the whole run, each check once: every part prints
the whole run's summary line, and the sums of its counts, for each profile,
are what one serial run prints. tools/test_dom_host_families.py holds that
every case family of the whole run is in exactly one part; this script
holds that each part it was told of ran once per profile and printed one
summary. --against reads a serial run's output and fails when a profile's
sums are not what that profile printed there. (The profiles do not count
alike: the sanitized engine's own allocations are refused in turn too.)

A part that fails, crashes (an ASan report is in its log), prints no
summary or passes its deadline fails the run, named with its log's path,
and the run's directory under TMPDIR is kept, until a later run finds it
stale (tools/host_tmp_sweep.sh). A run that passes removes it unless
DOM_HOST_KEEP=1.
"""
import argparse
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PROFILES = ("target-core-probe", "sanitized-core-probe")
SUMMARY = re.compile(r"^DOM host: (\d+) checks, (\d+) failed; binding allocation sweeps=(\d+)$", re.M)
TIMES = ROOT / "userland" / "obj" / "dom-host-parallel-times.json"
# A deadline catches a part that hangs, not one slowed by a busy machine: it
# is the longest part's recorded time several times over, never under ten
# minutes.
DEADLINE_FACTOR, DEADLINE_FLOOR, DEADLINE_CAP = 4, 600, 5400

live = {}               # pid -> (profile, part), the parts running now
live_lock = threading.Lock()
stopping = False        # set under live_lock when the run is stopped
child_env = None        # the environment of every process the run starts (main)

# THE WATCHDOG. A part runs in a session of its own, so its process group
# can be killed at its deadline; a runner killed by SIGTERM kills them in
# its `finally`, but a runner killed by SIGKILL runs nothing, and its parts
# would outlive it with nothing left to end them. So every process the run
# starts carries MARK=<this run's directory> in its environment, and a
# watchdog in a session of its own holds the read end of a pipe whose write
# end only the runner holds. The runner's death by any means closes it; the
# watchdog then kills every process carrying the mark, with its process
# group, until two passes find none (a part being started as the runner died
# may not carry its environment yet on the first).
MARK = "DOM_HOST_PARALLEL_RUN"
WATCHDOG = r"""
import os, signal, sys, time
fd, mark = int(sys.argv[1]), sys.argv[2].encode()
while os.read(fd, 4096):
    pass
mine = os.getpgid(0)
quiet = 0
while quiet < 2:
    found = False
    for name in os.listdir("/proc"):
        if not name.isdigit():
            continue
        try:
            with open(f"/proc/{name}/environ", "rb") as environ:
                marked = mark in environ.read().split(b"\0")
            group = os.getpgid(int(name))
        except OSError:
            continue
        if marked:
            found = True
            for kill, target in ((os.killpg, group), (os.kill, int(name))):
                if kill is os.killpg and target == mine:
                    continue
                try:
                    kill(target, signal.SIGKILL)
                except OSError:
                    pass
    quiet = 0 if found else quiet + 1
    time.sleep(0.2)
"""


def start_watchdog(token):
    """The watchdog for this run, and the environment its processes carry."""
    read_end, write_end = os.pipe()     # neither inherited by default
    subprocess.Popen([sys.executable, "-I", "-c", WATCHDOG, str(read_end), f"{MARK}={token}"],
                     pass_fds=(read_end,), stdin=subprocess.DEVNULL, start_new_session=True)
    os.close(read_end)
    # write_end stays open, unwritten, for the life of this process.
    return dict(os.environ, **{MARK: token})


def kill_live():
    with live_lock:
        for pid in list(live):
            try:
                os.killpg(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass


def rss_kib(pid):
    """A running process's resident set, from /proc."""
    try:
        with open(f"/proc/{pid}/status", encoding="ascii") as status:
            for line in status:
                if line.startswith("VmRSS:"):
                    return int(line.split()[1])
    except (OSError, ValueError):
        pass
    return 0


def sample_memory(stop, peak):
    """The most the running parts held at once, sampled each second."""
    while not stop.wait(1.0):
        with live_lock:
            pids = list(live)
        peak[0] = max(peak[0], sum(rss_kib(pid) for pid in pids))


def run_part(probe, profile, part, logs, deadline):
    """(profile, part, verdict, seconds, peak KiB, counts or None, log)."""
    log = logs / f"{profile}.{part}.log"
    start = time.monotonic()
    with open(log, "wb") as out:
        proc = subprocess.Popen([str(probe), "--part", part], cwd=ROOT, env=child_env, stdout=out,
                                stderr=subprocess.STDOUT, start_new_session=True)
        with live_lock:
            live[proc.pid] = (profile, part)
            if stopping:
                os.killpg(proc.pid, signal.SIGKILL)
        expired = threading.Event()

        def expire():
            expired.set()
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        timer = threading.Timer(deadline, expire)
        timer.start()
        _, status, usage = os.wait4(proc.pid, 0)
        timer.cancel()
        proc.returncode = os.waitstatus_to_exitcode(status)
        with live_lock:
            del live[proc.pid]
    seconds = time.monotonic() - start
    text = log.read_text(encoding="utf-8", errors="replace")
    found = SUMMARY.findall(text)
    counts = tuple(int(n) for n in found[0]) if len(found) == 1 else None
    if expired.is_set():
        verdict = f"TIMEOUT, killed at its deadline of {deadline}s"
    elif proc.returncode != 0:
        verdict = f"FAIL exit {proc.returncode}"
    elif counts is None:
        verdict = f"FAIL {len(found)} summary lines"
    elif counts[1] != 0:
        verdict = f"FAIL {counts[1]} checks failed"
    else:
        verdict = "PASS"
    return profile, part, verdict, seconds, usage.ru_maxrss, counts, log


def list_parts(probe):
    out = subprocess.run([str(probe), "--parts"], cwd=ROOT, env=child_env, capture_output=True, text=True,
                         timeout=120)
    parts = out.stdout.split()
    if out.returncode != 0 or not parts:
        raise SystemExit(f"{probe} --parts: exit {out.returncode}, {len(parts)} parts\n{out.stderr}")
    twice = sorted({p for p in parts if parts.count(p) > 1})
    if twice:
        raise SystemExit(f"{probe} --parts names a part twice: {', '.join(twice)}")
    return parts


def serial_counts(text):
    """{profile: (checks, failed, sweeps)} from a serial run's output, each
    profile's the summary line after its `DOM profile:` line."""
    counts = {}
    for profile, summary in re.findall(r"DOM profile: (\S+)\n(?:.*\n)*?.*?(DOM host: .*)", text):
        found = SUMMARY.search(summary)
        if found:
            counts[profile] = tuple(int(n) for n in found.groups())
    return counts


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jobs", type=int, default=16, help="parts at once, and compiles at once (default 16)")
    ap.add_argument("--deadline", type=int, help="seconds any part may take (default: the longest "
                    f"recorded part time times {DEADLINE_FACTOR}, at least {DEADLINE_FLOOR}, at most "
                    f"{DEADLINE_CAP}; {DEADLINE_CAP} with no times recorded)")
    ap.add_argument("--only", help="comma-separated parts to run, of both profiles; the sums then prove "
                    "nothing and --against is refused")
    ap.add_argument("--against", help="the output of tools/test_dom_host.sh on this tree; each profile's "
                    "sums must be what it printed")
    args = ap.parse_args()
    expect = None
    if args.only and args.against:
        ap.error("--only runs some parts, and a serial run's sums are the whole run's")
    if args.against:
        expect = serial_counts(Path(args.against).read_text(errors="replace"))
        if sorted(expect) != sorted(PROFILES):
            ap.error(f"{args.against}: no summary for {', '.join(p for p in PROFILES if p not in expect)}")

    global child_env
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    # A failed run keeps its folder to be looked at, so each run first clears
    # this test's old ones (tools/host_tmp_sweep.sh says which and when).
    subprocess.run(["bash", "tools/host_tmp_sweep.sh", "os64-dom-host-parallel"], cwd=ROOT, check=True)
    work = Path(tempfile.mkdtemp(prefix="os64-dom-host-parallel."))
    child_env = start_watchdog(str(work))
    keep = os.environ.get("DOM_HOST_KEEP", "0") != "0"
    ok = False
    try:
        ok = run(args, expect, work)
    finally:
        kill_live()
        if ok and not keep:
            # Removed by the name mkdtemp gave it, never by the variable alone.
            if re.fullmatch(r"os64-dom-host-parallel\.[A-Za-z0-9_]{8}", work.name):
                shutil.rmtree(work)
        else:
            print(f"DOM host artifacts: {work} (swept once stale: tools/host_tmp_sweep.sh)", file=sys.stderr)
    return 0 if ok else 1


def run(args, expect, work):
    global stopping
    build = work / "build"
    logs = work / "logs"
    logs.mkdir()
    began = time.monotonic()
    env = dict(child_env, DOM_HOST_WORK=str(build), DOM_HOST_BUILD_ONLY="1",
               DOM_HOST_BUILD_JOBS=str(args.jobs))
    with open(work / "build.log", "wb") as out:
        built = subprocess.Popen(["bash", "tools/test_dom_host.sh"], cwd=ROOT, env=env, stdout=out,
                                 stderr=subprocess.STDOUT, start_new_session=True)
        try:
            built.wait()
        except BaseException:
            os.killpg(built.pid, signal.SIGKILL)
            built.wait()
            raise
    build_seconds = time.monotonic() - began
    if built.returncode != 0:
        print((work / "build.log").read_text(errors="replace"), end="")
        print(f"DOM host parallel: the build failed (exit {built.returncode}); log {work / 'build.log'}")
        return False
    print(f"DOM host parallel: built in {build_seconds:.0f}s", flush=True)

    parts = list_parts(build / PROFILES[0])
    if list_parts(build / PROFILES[1]) != parts:
        print("DOM host parallel: the two profiles list different parts")
        return False
    if args.only:
        only = args.only.split(",")
        unknown = [p for p in only if p not in parts]
        if unknown:
            print(f"DOM host parallel: no part is named {', '.join(unknown)} (the probe's --parts lists them)")
            return False
        parts = [p for p in parts if p in only]
    try:
        times = json.loads(TIMES.read_text())
    except (OSError, ValueError):
        times = {}
    # Longest first; a part with no time yet is taken as the longest.
    jobs = sorted(((profile, part) for profile in PROFILES for part in parts),
                  key=lambda job: -times.get(f"{job[0]} {job[1]}", float("inf")))
    if args.deadline:
        deadline = args.deadline
    elif times:
        deadline = int(min(DEADLINE_CAP, max(DEADLINE_FLOOR, DEADLINE_FACTOR * max(times.values()))))
    else:
        deadline = DEADLINE_CAP
    print(f"DOM host parallel: {len(parts)} parts x {len(PROFILES)} profiles, {args.jobs} at a time, "
          f"a deadline of {deadline}s each, logs in {logs}", flush=True)

    stop, peak = threading.Event(), [0]
    sampler = threading.Thread(target=sample_memory, args=(stop, peak), daemon=True)
    sampler.start()
    ran = time.monotonic()
    results = []
    pool = ThreadPoolExecutor(max_workers=args.jobs)
    try:
        futures = [pool.submit(run_part, build / profile, profile, part, logs, deadline)
                   for profile, part in jobs]
        for future in futures:
            results.append(future.result())
    except BaseException:
        # Stopped (a signal, ^C): no part starts after this and every
        # running one is killed, rather than waiting for the queue to drain.
        with live_lock:
            stopping = True
        pool.shutdown(wait=False, cancel_futures=True)
        kill_live()
        raise
    pool.shutdown()
    run_seconds = time.monotonic() - ran
    stop.set()

    ok = True
    for profile, part, verdict, seconds, _, _, log in results:
        if verdict != "PASS":
            print(f"FAILED {profile} {part}: {verdict}; log {log}")
            ok = False
    sums = {}
    for profile in PROFILES:
        mine = [r for r in results if r[0] == profile]
        ran_parts = sorted(r[1] for r in mine)
        if ran_parts != sorted(parts):
            print(f"DOM host parallel: {profile} ran {len(ran_parts)} parts of {len(parts)}")
            ok = False
        counted = [r[5] for r in mine if r[5] is not None]
        sums[profile] = (sum(c[0] for c in counted), sum(c[1] for c in counted), sum(c[2] for c in counted))
        busy = sum(r[3] for r in mine)
        print(f"DOM profile {profile}: {sums[profile][0]} checks, {sums[profile][1]} failed; binding "
              f"allocation sweeps={sums[profile][2]} ({len(counted)} parts, {busy:.0f}s of work)")
    if expect is not None:
        for profile in PROFILES:
            if sums[profile] != expect[profile]:
                print(f"DOM host parallel: {profile} counted {sums[profile][0]} checks, {sums[profile][1]} "
                      f"failed and {sums[profile][2]} sweeps; the serial run's were {expect[profile][0]}, "
                      f"{expect[profile][1]} and {expect[profile][2]}")
                ok = False
            else:
                print(f"DOM host parallel: {profile} counted what the serial run did")

    print("DOM host parallel: longest parts")
    for profile, part, verdict, seconds, maxrss, _, _ in sorted(results, key=lambda r: -r[3])[:12]:
        print(f"  {seconds:7.1f}s {maxrss // 1024:6d} MiB  {profile} {part}  {verdict}")
    print(f"DOM host parallel: build {build_seconds:.0f}s, parts {run_seconds:.0f}s, total "
          f"{time.monotonic() - began:.0f}s; most resident at once {peak[0] // 1024} MiB; largest part "
          f"{max(r[4] for r in results) // 1024} MiB")
    # A part killed at its deadline took that long at least, which the next
    # run's deadline and order take from here; a part that failed early says
    # nothing about how long it takes.
    times.update({f"{r[0]} {r[1]}": round(r[3], 1) for r in results
                  if r[2] == "PASS" or r[2].startswith("TIMEOUT")})
    try:
        TIMES.write_text(json.dumps(times, indent=0, sort_keys=True) + "\n")
    except OSError as error:
        print(f"DOM host parallel: part times not kept ({error})")
    print("DOM host parallel: PASS" if ok else "DOM host parallel: FAIL")
    return ok


if __name__ == "__main__":
    sys.exit(main())
