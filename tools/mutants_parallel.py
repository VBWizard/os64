#!/usr/bin/env python3
"""Run mutant harnesses across many workers, each in its own new copy of the
tree, and say which mutants were caught.

    tools/mutants_parallel.py test_motion_mutants.py:7 test_fonts_mutants.py:4
    tools/mutants_parallel.py test_motion_mutants.py:2 --only name-one,name-two

Before a push that changes code a mutant breaks, run `tools/mutant_anchors.py
<base>`: it names the mutants the change left with nothing to replace.

A harness edits its sources in place, so two of them must never share a tree.
Each worker gets a copy of the directories the suites build from, made a git
tree of its own (the harnesses find their root with `git rev-parse`), and
runs its share of one harness's mutants there one at a time.

BEFORE ITS FIRST MUTANT, EVERY WORKER RUNS ITS HARNESS'S SUITES UNMUTATED,
and a worker whose suites fail runs no mutants at all. A harness calls any
failure of its cases a catch unless it sees a compiler's error, so a copy
missing something the build reads fails every mutant for a reason that has
nothing to do with it, and every one of them reads as caught. That happened:
copies without shared/, which the userland makefile reads, turned hundreds of
mutants whose cases build the JS runtime into catches that ran no check. The
suites are what the harness names: `bash tools/<suite>.sh` or `python3
tools/<suite>.py` with any --flags, or a bare quoted 'tools/<suite>.sh' or
'.py' it runs by path; a harness that names none is refused. A worker's
suites run in turn against ONE deadline, by default the shortest timeout the harness
gives its own case runs, because a harness may run several of them under one
case timeout. A `timeout=` names a number or a variable; for a variable, the
numbers assigned to it count. A harness whose timeout cannot be read that way
is refused, and one that sets none gets BASELINE_SECONDS. A baseline that fails or runs past it fails the worker, its process
group is killed, and its mutants are summarized as "baseline failed": a
baseline more patient than the harness would pass suites whose cases the
harness then times out and counts as caught.

--baseline-deadline SECONDS gives the baseline a deadline of its own instead.
A full run's baseline runs every suite the harness names, while a case runs
only the suites its mutant names, so a harness whose suites together outgrew
its case timeout fails every baseline though each case fits. The case
timeout stays the harness's: raising it to fit the baseline would let a case
that stalls run longer before a harness counts its timeout as caught.

A harness's mutants are its `mutants = [` list, split into as many balanced
shares as there are workers, and each is run with `--only <name>`. The
harnesses match --only as a substring, so a name inside another runs both;
a worker reports verdicts for its own share only, so a mutant another
worker ran by accident never stands in for one its own worker did not.

--only takes exact mutant names, from any of the harnesses named, and runs
those alone: a review round's few through the same copies and cleanup as a
full run. A worker's baseline is then the suites its own mutants' entries
name, spelled in the entry or in what a name in it is bound to, followed
through names to any depth (entry_suites), so a few mutants of a harness
with a long suite do not wait on it; a worker holding a mutant whose entry
names no suite that way, or has a part that cannot be followed, runs every
suite the harness names (tools/test_mutants_parallel_baseline.py holds
those rules). A name no harness has stops the run before it starts.

A RUN CLEANS UP AFTER ITSELF. A suite keeps its work directory when it fails,
so a person can look at the failure, and under a harness every caught mutant
is a failure: a day of runs once left tens of gigabytes in /tmp. So each
worker's TMPDIR is a directory inside its own copy (the suites make theirs
with `mktemp`, which honours it), and when a worker is done its logs move to
`<out>/logs/` and the copy goes, TMPDIR and all. The copy is removed only through discard(), which
refuses any path that is not directly inside the run's directory or does not
carry the mark the worker wrote when it made the copy. A worker whose
baseline failed keeps its copy, said with its path, because that failure is
the one someone has to look at.

HOST_BUILD_JOBS (tools/host_build.sh) is set to --jobs in every worker, so
twenty workers compiling at once do not ask for twenty machines.

A MUTANT CANNOT TAKE THE MACHINE WITH IT. Everything a worker runs, baseline
and mutants alike, runs with a ceiling on any one file it writes (--file-mib)
and, where `systemd-run --user --scope` works, in a control group with a
ceiling on memory and no swap (--memory-gib, for each worker). A mutant whose
broken loop prints without end is ended when its log reaches the first, and
one that allocates without end, or a harness reading back a log, is ended at
the second; either reads as a failed case or as "no verdict", and the run
goes on. The first line of a run says which ceilings it has.

A HARNESS THAT FAILS IS NOT A QUIET RUN. A mutant's call that ends with an
exit status other than 0 or 1 and no verdict line (a harness whose own build
failed, or one ended by a signal) is reported as no verdict with that status,
and the summary prints the last lines it wrote, so a harness broken for every
mutant shows why, under every name.

NOTHING A CALL STARTS OUTLIVES IT. Each baseline suite and each mutant's
harness call runs in a process-ID namespace of its own (CONTAIN), as the
child of a shell that is the namespace's first process; when the call ends
the shell exits, and the kernel kills everything left in the namespace,
whatever group or session it put itself in. So a harness kills nothing by
name, which would reach every worker's processes and any other session's,
and turn a timeout in one worker into a catch in another.

STOPPING THE RUN STOPS ITS CALLS, with no handler of the runner's. A call
stays in the runner's session and process group, so Ctrl-C, Ctrl-backslash
and Ctrl-Z at the terminal reach it as they reach the runner; and each call's
namespace is killed when the runner dies of anything (a parent-death
signal), so a SIGTERM or SIGHUP to the runner alone ends its calls with
it. A Ctrl-C says where the copies and logs are and exits 130; no stop
writes a summary. A Ctrl-Z stops a call with
the runner, but a baseline's deadline is the clock's: one stopped past it
times out when it is resumed. tools/test_mutants_parallel_caps.py runs a
mutant of each kind, and stops a run in the middle of one each way.

Each mutant's harness call is timed, and summary.txt gives the seconds
beside its verdict. A mutant that took more than SLOW_TIMES its harness's
median, and more than SLOW_SECONDS, is named at the end as SLOW: a stall
or a test that grew is said the run it happens, not found later in the
tail. The time is the whole `--only` call, so a name that is inside
another's counts both.
"""
import argparse
import ast
import concurrent.futures
import os
import pathlib
import re
import shutil
import subprocess
import time
import sys
import tempfile

# What a suite builds from. The userland makefile reads ../abi and ../shared.
TREE_DIRS = ('userland', 'tools', 'abi', 'shared')
# The longest an unmutated suite may run when its harness sets no case limit.
BASELINE_SECONDS = 1800
# What one file may grow to, and what one worker's processes may hold in
# memory together, unless the command line says otherwise. A mutant is a
# program with a rule broken, and a broken loop can print or allocate without
# end: its log filled a disk, and the harness reading that log back filled
# memory, before either had a ceiling. No build here writes a file a sixth
# this size.
FILE_MIB = 256
MEMORY_GIB = 8
# A mutant is SLOW past this many times its harness's median, and past this
# many seconds (a fast harness's small jitter is not news).
SLOW_TIMES = 5
SLOW_SECONDS = 60

parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
parser.add_argument('harnesses', nargs='+', help='HARNESS.py[:WORKERS], from tools/')
parser.add_argument('--src', type=pathlib.Path, help='the tree to copy (default: this one)')
parser.add_argument('--out', type=pathlib.Path, help='where the copies and logs go (default: a new temp directory)')
parser.add_argument('--with', dest='extra', action='append', default=[],
                    help='another top-level directory, or a top-level file, to copy')
parser.add_argument('--jobs', type=int, default=2, help='compiles at once in each worker (HOST_BUILD_JOBS)')
parser.add_argument('--only', help='exact mutant names, comma-separated: run these alone')
parser.add_argument('--file-mib', type=int, default=FILE_MIB,
                    help='the largest file a suite or a mutant may write (default %(default)s)')
parser.add_argument('--memory-gib', type=int, default=MEMORY_GIB,
                    help="the most memory one worker's processes may hold (default %(default)s)")
parser.add_argument('--baseline-deadline', type=int, metavar='SECONDS',
                    help="how long a worker's baseline may run (default: the harness's shortest case "
                         "timeout); a baseline runs every suite the harness names, a case only its own")
args = parser.parse_args()
only = set(filter(None, (args.only or '').split(','))) or None

src = args.src or pathlib.Path(subprocess.check_output(['git', 'rev-parse', '--show-toplevel'],
                                                       text=True).strip())
# Absolute, because every worker runs from inside its own copy.
out = (args.out or pathlib.Path(tempfile.mkdtemp(prefix='mutants.'))).resolve()
out.mkdir(parents=True, exist_ok=True)
files = tuple(e for e in args.extra if (src / e).is_file())
dirs = TREE_DIRS + tuple(e for e in args.extra if e not in files)
for d in dirs:
    if not (src / d).is_dir():
        sys.exit(f'mutants_parallel: {src / d} is not a directory')

NAME = re.compile(r"^\s{4}\('([^']+)',", re.M)
# A harness is not a suite, so a name ending _mutants.py is never one. A
# quoted spelling's flag may carry a value (`--part events,focus`).
SUITE = re.compile(r"\b((?:bash|python3) tools/(?!\w*_mutants\.py)\w+\.(?:sh|py)(?: --[\w-]+)*)")
BARE = re.compile(r"""['"](tools/(?!\w*_mutants\.py)\w+\.(sh|py)(?: --[\w-]+(?: [^\s'"-][^\s'"]*)?)*)['"]""")
VERDICT = re.compile(r'^([a-z0-9][a-z0-9-]*): (caught|MISSED|did not build)$', re.M)
TIMEOUT = re.compile(r'\btimeout=(\w+)')


def case_limit(harness, text):
    """The shortest timeout the harness gives a case run, or BASELINE_SECONDS."""
    limits = []
    for t in TIMEOUT.findall(text):
        if t.isdigit():
            limits.append(int(t))
            continue
        assigned = [int(n) for line in re.findall(rf'^\s*{t}\s*=\s*(.*)$', text, re.M)
                    for n in re.findall(r'\b\d+\b', line)]
        if not assigned:
            sys.exit(f'mutants_parallel: cannot read {harness}\'s case timeout `timeout={t}`')
        limits.extend(assigned)
    return min(limits, default=BASELINE_SECONDS)


def suites_in(text):
    """The suites spelled in `text`, as the shell lines that run them."""
    found = set(SUITE.findall(text))
    found |= {('bash ' if kind == 'sh' else 'python3 ') + path for path, kind in BARE.findall(text)}
    return found


def entry_suites(text, harness):
    """For each mutant the harness's `mutants` list holds as a tuple led by
    its name, the suites its own entry names, read from the harness's syntax
    tree (the harness never runs here). A string in the entry names the
    suites spelled in it; a name, those of what it is bound to, followed
    through names bound to names to any depth; a tuple, list or set, those
    of its parts. A part that cannot be followed makes the mutant's answer
    None, so its worker keeps every suite the harness names: a name bound
    nowhere, or more than once anywhere in the harness, or by anything but a
    plain assignment, and a value that is computed (a call, a format, a sum
    that is not of strings)."""
    tree = ast.parse(text, harness)
    bound, rebound = {}, set()
    for node in ast.walk(tree):
        if isinstance(node, ast.Assign):
            targets, value = node.targets, node.value
        elif isinstance(node, (ast.AnnAssign, ast.AugAssign, ast.For, ast.AsyncFor, ast.comprehension,
                               ast.NamedExpr)):
            targets, value = [node.target], None
        else:
            continue
        for target in targets:
            for name in (n.id for n in ast.walk(target) if isinstance(n, ast.Name)):
                if name in bound or value is None or not isinstance(target, ast.Name):
                    rebound.add(name)
                bound[name] = value

    def string(node, seen):
        """The string `node` always is, or None."""
        if isinstance(node, ast.Constant):
            return node.value if isinstance(node.value, str) else None
        if isinstance(node, ast.Name):
            if node.id in seen or node.id in rebound or bound.get(node.id) is None:
                return None
            return string(bound[node.id], seen | {node.id})
        if isinstance(node, ast.BinOp) and isinstance(node.op, ast.Add):
            left, right = string(node.left, seen), string(node.right, seen)
            return left + right if left is not None and right is not None else None
        return None

    def suites(node, seen):
        """The suites `node` names, or None when a part cannot be followed."""
        s = string(node, seen)
        if s is not None:
            return suites_in(f"'{s}'")
        if isinstance(node, ast.Constant):
            return set()
        if isinstance(node, ast.Name):
            if node.id in seen or node.id in rebound or bound.get(node.id) is None:
                return None
            return suites(bound[node.id], seen | {node.id})
        if isinstance(node, (ast.Tuple, ast.List, ast.Set)):
            found = set()
            for part in node.elts:
                more = suites(part, seen)
                if more is None:
                    return None
                found |= more
            return found
        return None

    named = {}
    for node in tree.body:
        targets = node.targets if isinstance(node, ast.Assign) else [node.target] \
            if isinstance(node, ast.AugAssign) else []
        if not any(isinstance(t, ast.Name) and t.id == 'mutants' for t in targets) or \
                not isinstance(node.value, ast.List):
            continue
        for entry in node.value.elts:
            if isinstance(entry, ast.Tuple) and entry.elts and isinstance(entry.elts[0], ast.Constant) and \
                    isinstance(entry.elts[0].value, str):
                name, found = entry.elts[0].value, suites(entry, frozenset())
                # A name entered twice keeps both entries' suites, or None.
                if name in named:
                    found = None if found is None or named[name] is None else found | named[name]
                named[name] = found
    return named


def plan(spec):
    harness, _, n = spec.partition(':')
    text = (src / 'tools' / harness).read_text()
    at = text.find('mutants = [')
    if at < 0:
        sys.exit(f'mutants_parallel: {harness} has no `mutants = [` list')
    names = NAME.findall(text[at:])
    if only is not None:
        names = [n for n in names if n in only]
        if not names:
            return []
    suites = sorted(suites_in(text))
    if not names or not suites:
        sys.exit(f'mutants_parallel: {harness} names no mutants or no suites to check first')
    named = entry_suites(text, harness) if only is not None else {}
    limit = args.baseline_deadline or case_limit(harness, text)
    workers = max(1, min(int(n or 1), len(names)))
    share, extra = divmod(len(names), workers)
    jobs, at = [], 0
    for k in range(workers):
        size = share + (k < extra)
        mine = names[at:at + size]
        # Under --only a worker's baseline is the suites its own mutants
        # name; a mutant whose entry names none, or has a part
        # entry_suites cannot follow, keeps the whole set, which is never
        # less than it runs.
        own = set().union(*(named.get(name) or set() for name in mine))
        baseline = sorted(own) if only is not None and all(named.get(name) for name in mine) else suites
        jobs.append((harness, k, mine, baseline, limit))
        at += size
    return jobs


# Put before a command, this runs it with a ceiling on each file it or its
# children write (the writer is ended by SIGXFSZ at the ceiling) and with no
# core dumps. A program of its own and not a preexec_fn, which may not be
# used from the threads the workers are.
FILE_CAP = [sys.executable, '-c',
            'import os, resource, sys\n'
            'n = int(sys.argv[1])\n'
            'resource.setrlimit(resource.RLIMIT_FSIZE, (n, n))\n'
            'resource.setrlimit(resource.RLIMIT_CORE, (0, 0))\n'
            'os.execvp(sys.argv[2], sys.argv[2:])',
            str(args.file_mib << 20)]
# Put before that, this runs the command in a control group of its own that
# may hold so much memory and no swap; past it the kernel ends a process
# inside the group and nothing outside it. An address-space limit would do
# for less, but the sanitizers reserve terabytes of address space they never
# touch, and every suite here is built with one.
MEMORY_CAP = ['systemd-run', '--user', '--scope', '--quiet', '--collect',
              '-p', f'MemoryMax={args.memory_gib}G', '-p', 'MemorySwapMax=0', '--']


# Run under MEMORY_CAP, this prints the memory ceiling of the control group
# it finds itself in, as the kernel has it.
OWN_CEILING = ('import pathlib\n'
               'group = pathlib.Path("/proc/self/cgroup").read_text().strip().rpartition("::")[2]\n'
               'print(pathlib.Path("/sys/fs/cgroup" + group, "memory.max").read_text().strip())')


def memory_cap_works():
    """Whether a command behind MEMORY_CAP is held to the ceiling asked for:
    not whether systemd-run starts, which it also does where the property is
    accepted and nothing enforces it."""
    try:
        said = subprocess.run(MEMORY_CAP + [sys.executable, '-c', OWN_CEILING], stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL, text=True, timeout=30)
    except (OSError, subprocess.TimeoutExpired):
        return False
    return said.returncode == 0 and said.stdout.strip() == str(args.memory_gib << 30)


# Put after the ceilings, this runs a command as the child of a shell that
# is the first process of a process-ID namespace of its own (and of the user
# namespace that lets an unprivileged runner make one, mapping its own user
# to itself, so what a call writes is owned as before). The shell runs the
# command and exits with its code, and at that exit the kernel kills
# whatever else is in the namespace. The command is not the first process
# itself because the first process of a namespace ignores, from outside,
# every signal it has no handler for, Ctrl-C and Ctrl-Z among them. unshare
# kills the shell if it dies itself (--kill-child), and setpriv has unshare
# killed when the runner's thread that started it ends (--pdeathsig, kept
# across the execs before it and after), which the runner's death ends: a
# kill of the runner, or of one call past its deadline, is the end of
# everything that call started. The ceilings go outside it:
# systemd-run cannot reach the user's manager from inside the namespace.
CONTAIN = ['setpriv', '--pdeathsig', 'KILL',
           'unshare', '--user', '--map-current-user', '--pid', '--fork', '--kill-child', '--mount-proc',
           'sh', '-c', '"$@"; exit $?', 'sh']


def contain_works():
    """Whether CONTAIN runs a command here; the run stops if it does not."""
    try:
        return subprocess.run(CONTAIN + ['true'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                              timeout=30).returncode == 0
    except (OSError, subprocess.TimeoutExpired):
        return False


def capped(command):
    return (MEMORY_CAP if MEMORY_CAPPED else []) + FILE_CAP + CONTAIN + command


def bounded(command, cwd, env, log, seconds=None):
    """Run `command` (an argument list) under the ceilings and CONTAIN; past
    `seconds` (None: no deadline), kill it, and its namespace with it. Its
    exit code, or 'timeout'.

    A harness that times out one of its cases kills the process it started
    and leaves that process's children running; they end with the call, and
    nothing outside its namespace is touched."""
    p = subprocess.Popen(capped(command), cwd=cwd, env=env, stdout=log, stderr=log)
    try:
        return p.wait(timeout=None if seconds is None else max(seconds, 0))
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait()
        return 'timeout'


# The mark a worker writes in the copy it makes: this run's own words, so
# discard() deletes nothing it did not make.
MARK = '.mutants_parallel_copy'
RUN = f'mutants_parallel {os.getpid()} {time.time_ns()} {out}\n'


def discard(root):
    """Delete a worker's copy: a real directory directly inside `out` that
    carries this run's mark, and nothing else."""
    mark = root / MARK
    if (root.parent != out or root.is_symlink() or not root.is_dir() or mark.is_symlink()
            or not mark.is_file() or mark.read_text() != RUN):
        print(f'mutants_parallel: not deleting {root}: not a copy this run made', flush=True)
        return
    shutil.rmtree(root)


def work(job):
    harness, k, names, suites, limit = job
    root = out / f'{harness[:-3]}-{k}'
    root.mkdir()
    (root / MARK).write_text(RUN)
    for d in dirs:
        shutil.copytree(src / d, root / d, symlinks=True)
    for f in files:
        shutil.copy2(src / f, root / f)
    subprocess.run(['git', 'init', '-q', '.'], cwd=root, check=True)
    tmp = root / 'tmp'
    tmp.mkdir()
    env = dict(os.environ, HOST_BUILD_JOBS=str(args.jobs), TMPDIR=str(tmp))
    logs = root / 'logs'
    logs.mkdir()
    with (root / 'out.txt').open('w') as o:
        deadline = time.monotonic() + limit
        for suite in suites:
            with (logs / 'baseline.log').open('a') as b:
                b.write(f'$ {suite}\n')
                b.flush()
                code = bounded(['bash', '-c', suite], root, env, b, deadline - time.monotonic())
                if code != 0:
                    o.write(f'BASELINE FAILED ({code}): {suite} (see {logs / "baseline.log"}; '
                            f'the copy is kept)\n')
                    return harness, k, names, None, {}, {}
        seconds, failed = {}, {}
        for name in names:
            o.flush()
            began = time.monotonic()
            at = o.tell()
            code = bounded([sys.executable, f'tools/{harness}', '--only', name, '--logs', str(logs)], root, env, o)
            seconds[name] = time.monotonic() - began
            o.flush()
            if isinstance(code, int) and code not in (0, 1):
                with (root / 'out.txt').open() as r:
                    r.seek(at)
                    failed[name] = (code, r.read().splitlines()[-12:])
    text = (root / 'out.txt').read_text()
    kept = out / 'logs' / root.name
    kept.parent.mkdir(exist_ok=True)
    shutil.move(str(logs), str(kept))
    shutil.move(str(root / 'out.txt'), str(kept / 'out.txt'))
    discard(root)
    return harness, k, names, text, seconds, failed


jobs = [job for spec in args.harnesses for job in plan(spec)]
if only is not None:
    unknown = only - {n for job in jobs for n in job[2]}
    if unknown:
        sys.exit(f'mutants_parallel: no harness named has {", ".join(sorted(unknown))}')
if not contain_works():
    sys.exit('mutants_parallel: cannot run a call in a namespace of its own here (setpriv --pdeathsig and '
             'unshare --user --pid): without one, what a call leaves behind would outlive it')
MEMORY_CAPPED = memory_cap_works()
print(f'mutants_parallel: {sum(len(j[2]) for j in jobs)} mutants, {len(jobs)} workers, in {out}',
      flush=True)
print(f'mutants_parallel: no file past {args.file_mib} MiB; '
      + (f'no worker past {args.memory_gib} GiB of memory' if MEMORY_CAPPED else
         'NO MEMORY CEILING (systemd-run --user --scope does not work here)'), flush=True)
verdicts, broken, took, broken_harness = {}, [], {}, []
# Not a `with`: leaving one waits for every worker, and a worker whose call a
# Ctrl-C ended would start its next one. os._exit ends the workers instead,
# and with them (CONTAIN's parent-death signal) any call one had started.
pool = concurrent.futures.ThreadPoolExecutor(max_workers=len(jobs))
try:
    for harness, k, names, text, seconds, failed in pool.map(work, jobs):
        for name, t in seconds.items():
            took[harness, name] = t
        if text is None:
            broken.append(f'{harness} worker {k} ({len(names)} mutants not run)')
            for name in names:
                verdicts[harness, name] = 'baseline failed'
            continue
        mine = set(names)
        for name, verdict in VERDICT.findall(text):
            if name in mine:
                verdicts[harness, name] = verdict
        for name in names:
            if (harness, name) not in verdicts and name in failed:
                code, tail = failed[name]
                verdicts[harness, name] = f'no verdict, the harness exited {code}'
                broken_harness.append((f'{harness[:-3]} {name}', code, tail))
            verdicts.setdefault((harness, name), 'no verdict')
except KeyboardInterrupt:
    print(f'\nmutants_parallel: STOPPED by Ctrl-C, with no summary; the copies of the workers it stopped and '
          f'every log are in {out}', flush=True)
    os._exit(130)
pool.shutdown()

def line(key):
    h, n = key
    t = f' ({took[key]:.0f} s)' if key in took else ''
    return f'{h[:-3]} {n}: {verdicts[key]}{t}'


summary = sorted(line(key) for key in verdicts)
(out / 'summary.txt').write_text('\n'.join(summary) + '\n')
caught = sum(v == 'caught' for v in verdicts.values())
print(f'caught {caught} of {len(verdicts)}')
for key in sorted(verdicts):
    if verdicts[key] != 'caught':
        print(line(key))
for harness in sorted({h for h, _ in took}):
    times = sorted(t for (h, _), t in took.items() if h == harness)
    median = times[len(times) // 2]
    for (h, n), t in sorted(took.items()):
        if h == harness and t > SLOW_SECONDS and t > SLOW_TIMES * median:
            print(f'SLOW: {h[:-3]} {n}: {t:.0f} s, {t / median:.0f}x the harness median of {median:.0f} s')
for b in broken:
    print(f'BASELINE FAILED, not run: {b}')
for what, code, tail in broken_harness:
    print(f'NO VERDICT: {what}: the harness exited {code} without one; its last lines:')
    for t in tail:
        print(f'    {t}')
sys.exit(0 if caught == len(verdicts) else 1)
