#!/usr/bin/env python3
"""The ceilings tools/mutants_parallel.py puts on what it runs: a mutant that
prints without end is stopped at the file ceiling, one that allocates without
end at the memory ceiling, one that leaves a process behind has it ended
with its harness call (while a process of the same name outside the run is
left alone), and a mutant beside them is judged as usual. And a run stopped
in the middle of a harness call, by a SIGTERM to the runner alone or by
Ctrl-C or Ctrl-backslash at its terminal, ends that call with the runner;
a Ctrl-C says so and exits 130.

    python3 tools/test_mutants_parallel_caps.py

The runner itself is run, with small ceilings, on a tree this test makes with
mkdtemp and removes at the end: a harness of a mutant of each kind and the
one suite it names. Whether there is a memory ceiling is the runner's to say, in its
first lines, and the test believes that and nothing of its own: where there
is none, the mutant that allocates has nothing to be stopped by but the
address-space limit it gives itself, which is there so that this test cannot
be what takes a machine down, and the case is said to be skipped.
"""
import os
import pathlib
import pty
import select
import shutil
import signal
import subprocess
import sys
import tempfile
import time

RUNNER = pathlib.Path(__file__).resolve().parent / 'mutants_parallel.py'
FILE_MIB = 2
MEMORY_GIB = 1

HARNESS = r'''#!/usr/bin/env python3
import argparse, pathlib, subprocess, sys
parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path)
parser.add_argument('--only')
args = parser.parse_args()
SUITE = 'tools/fake_suite.sh'
# What each mutant makes the suite do.
mutants = [
    ('prints-without-end', 'yes a line of failure output'),
    # Under a limit of its own, four times the test's ceiling, and saying so
    # when it has passed twice the ceiling: a run with a memory ceiling ends
    # it before it can.
    ('allocates-without-end', "ulimit -v 4194304; python3 -c '\nx = []\nfor i in range(1 << 20):\n"
     "    x.append(bytes([1]) * (64 << 20))\n    if i == 32: print(\"PAST THE CEILING\", flush=True)\n'"),
    ('fails-quietly', 'false'),
    # Leaves a spinner behind it, named by the test's tag, says it has
    # started where the test says, and fails. (Its pid would be no help:
    # $! is its number inside the call's namespace.)
    ('leaves-a-child', "(exec -a \"caps-leftover-$CAPS_TAG\" bash -c 'while :; do :; done') &\n"
     'echo started > "$CAPS_LEFTOVER"; exit 1'),
    # Spins until something ends it, named and said as above: the run is
    # stopped in the middle of it.
    ('spins-until-stopped', "(exec -a \"caps-leftover-$CAPS_TAG\" bash -c 'while :; do :; done') &\n"
     'echo started > "$CAPS_LEFTOVER"; wait'),
    ('passes', 'true'),
]
for name, command in mutants:
    if args.only and args.only not in name:
        continue
    log = args.logs / f'{name}.log'
    with log.open('w') as out:
        code = subprocess.run(['bash', SUITE, command], stdout=out, stderr=out, timeout=120).returncode
    body = log.read_text(errors='replace')
    print(f'{name}: {"caught" if code != 0 else "MISSED"}', flush=True)
'''
SUITE = '#!/bin/bash\n# With no argument, the unmutated suite: it passes.\n[ $# -eq 0 ] && exit 0\neval "$1"\n'


def leftover(tag):
    """The pids of the spinners a mutant run with `tag` started that are
    still running: named by that tag alone, and not zombies waiting for
    whoever inherited them."""
    name = f'caps-leftover-{tag}\0'.encode()
    pids = []
    for proc in pathlib.Path('/proc').iterdir():
        if not proc.name.isdigit():
            continue
        try:
            stat = (proc / 'stat').read_text()
            cmdline = (proc / 'cmdline').read_bytes()
        except OSError:
            continue
        if cmdline.startswith(name) and stat.rpartition(')')[2].split()[0] != 'Z':
            pids.append(int(proc.name))
    return pids


def stop_case(base, tree, how, check):
    """Run the runner on the mutant that spins until stopped, stop it `how`
    once the spinner is up, and check that the runner and the spinner are
    both gone within ten seconds. The spinner's tag, for the cleanup."""
    stopfile, said_to = base / f'stopped-{how}.pid', base / f'stopped-{how}.out'
    command = [sys.executable, str(RUNNER), 'fake_mutants.py:1', '--src', str(tree),
               '--out', str(base / f'out-{how}'), '--file-mib', str(FILE_MIB),
               '--memory-gib', str(MEMORY_GIB), '--only', 'spins-until-stopped']
    tag = f'{os.getpid()}-{how}'
    env = dict(os.environ, CAPS_LEFTOVER=str(stopfile), CAPS_TAG=tag)
    if how == 'SIGTERM':
        with said_to.open('w') as o:
            runner = subprocess.Popen(command, stdout=o, stderr=subprocess.STDOUT, env=env)
        pid, master = runner.pid, None
    else:
        # A terminal of its own, with the runner its session leader and so
        # in its foreground group: what a key there sends reaches the group.
        pid, master = pty.fork()
        if pid == 0:
            os.execve(command[0], command, env)
    told = bytearray()

    def drain():
        while master is not None and select.select([master], [], [], 0)[0]:
            try:
                chunk = os.read(master, 65536)
            except OSError:
                return
            if not chunk:
                return
            told.extend(chunk)

    def ended():
        drain()
        got, status = os.waitpid(pid, os.WNOHANG)
        return status if got == pid else None

    status = None
    try:
        until = time.monotonic() + 120
        while not (stopfile.is_file() and stopfile.read_text().strip()) and time.monotonic() < until:
            status = ended()
            if status is not None:
                break
            time.sleep(0.1)
        check(bool(leftover(tag)), f'{how}: the mutant was spinning when the run was stopped')
        if status is None:
            if how == 'SIGTERM':
                os.kill(pid, signal.SIGTERM)
            else:
                os.write(master, b'\x03' if how == 'Ctrl-C' else b'\x1c')
            sent = time.monotonic()
            while status is None and time.monotonic() < sent + 10:
                status = ended()
                time.sleep(0.05)
        drain()
        if master is None:
            told = bytearray(said_to.read_bytes())
        check(not leftover(tag), f'{how}: and its spinner is gone with the runner')
        if how == 'Ctrl-C':
            check(status is not None and os.WIFEXITED(status) and os.WEXITSTATUS(status) == 130
                  and b'STOPPED by Ctrl-C' in told,
                  f'{how}: and the runner said it was stopped and exited 130 within ten seconds')
        else:
            want = signal.SIGTERM if how == 'SIGTERM' else signal.SIGQUIT
            check(status is not None and os.WIFSIGNALED(status) and os.WTERMSIG(status) == want,
                  f'{how}: and the runner died of it within ten seconds')
        return tag
    finally:
        if status is None:
            try:
                os.kill(pid, signal.SIGKILL)
                os.waitpid(pid, 0)
            except (ProcessLookupError, ChildProcessError):
                pass
        if master is not None:
            os.close(master)


def main():
    base = pathlib.Path(tempfile.mkdtemp(prefix='caps-test.'))
    failed = 0

    def check(ok, what):
        nonlocal failed
        print(('ok   ' if ok else 'FAIL ') + what)
        failed += not ok

    # A spinner named as a mutant's is but for the tag, which a kill by name
    # would reach and which is no process of the run's: the run must not
    # end it.
    beside = subprocess.Popen(['caps-leftover', '-c', 'while :; do :; done'], executable='/bin/bash')
    pidfile = base / 'leftover.pid'
    left = f'{os.getpid()}-leaves'
    spun = []
    try:
        tree, out = base / 'tree', base / 'out'
        for d in ('userland', 'tools', 'abi', 'shared'):
            (tree / d).mkdir(parents=True)
        (tree / 'tools' / 'fake_mutants.py').write_text(HARNESS)
        (tree / 'tools' / 'fake_suite.sh').write_text(SUITE)
        names = ['prints-without-end', 'allocates-without-end', 'fails-quietly', 'leaves-a-child', 'passes']
        run = subprocess.run([sys.executable, str(RUNNER), 'fake_mutants.py:2', '--src', str(tree), '--out', str(out),
                              '--file-mib', str(FILE_MIB), '--memory-gib', str(MEMORY_GIB), '--only', ','.join(names)],
                             capture_output=True, text=True, timeout=600, env=dict(os.environ, CAPS_LEFTOVER=str(pidfile), CAPS_TAG=left))
        said = run.stdout
        check(pidfile.is_file() and 'fake_mutants leaves-a-child:' not in said,
              'the mutant that leaves a spinner behind ran, and is caught')
        check(pidfile.is_file() and not leftover(left), 'and its spinner is gone when its harness call is over')
        check(beside.poll() is None, 'while a process of the same name outside the run is untouched')
        check(f'no file past {FILE_MIB} MiB' in said, 'the run says its file ceiling')
        scope = f'no worker past {MEMORY_GIB} GiB of memory' in said
        check(scope != ('NO MEMORY CEILING' in said), 'the run says whether it has a memory ceiling')
        logs = list(out.glob('logs/*/prints-without-end.log'))
        check(len(logs) == 1 and 0 < logs[0].stat().st_size <= FILE_MIB << 20,
              'the mutant that prints without end wrote a log, and no more than the ceiling')
        check('fake_mutants prints-without-end: MISSED' not in said and 'prints-without-end: no verdict' not in said,
              'and is counted as caught')
        check('fake_mutants fails-quietly:' not in said, 'a mutant that fails is caught beside it')
        check('fake_mutants passes: MISSED' in said, 'a mutant that passes is missed, as ever')
        check('fake_mutants allocates-without-end: MISSED' not in said,
              'the mutant that allocates without end was ended, not passed')
        if scope:
            grew = list(out.glob('logs/*/allocates-without-end.log'))
            check(len(grew) == 1 and 'PAST THE CEILING' not in grew[0].read_text(errors='replace'),
                  'and by the memory ceiling, before it held twice that')
            check('\ncaught ' in said and ' of 5\n' in said, 'and the run reached its summary after it')
        else:
            print('skip the memory ceiling: the runner says it has none here')
        biggest = max((f.stat().st_size for f in out.rglob('*') if f.is_file()), default=0)
        check(biggest <= FILE_MIB << 20, 'nothing the run left is larger than the ceiling')

        # A run stopped in the middle of a mutant whose harness call would
        # otherwise spin for as long as its case timeout: by a SIGTERM to the
        # runner alone, and by Ctrl-C and Ctrl-backslash at a terminal the
        # runner is in the foreground of. Each wait has its own bound, so a
        # broken run fails the case and cannot hang the test.
        for how in ('SIGTERM', 'Ctrl-C', 'Ctrl-backslash'):
            spun.append(stop_case(base, tree, how, check))
        check(beside.poll() is None, 'while a process of the same name outside the run is untouched')
    finally:
        # Each process stopped by its own pid: the spinner beside the runs,
        # and any mutant's should a run have left it. A runner a broken stop
        # left running is stop_case's.
        beside.kill()
        beside.wait()
        for tag in [left] + spun:
            for pid in leftover(tag):
                os.kill(pid, signal.SIGKILL)
        shutil.rmtree(base)
    print(f'mutants_parallel caps: {"all cases held" if not failed else f"{failed} cases FAILED"}')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
